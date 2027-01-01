"""Command-line mirror and local backups. Runs separately from the web and signing services."""
import argparse
import concurrent.futures
from contextlib import contextmanager
import json
import os
from pathlib import Path
import sqlite3
import time
import threading
import uuid

from baidu import Baidu, DriveError
from baidu_cookie import BaiduCookie
from catalog import PRIVATE, backup_files, deleted_release_files, is_deleted_release, public_files, release_files, snapshot
from quark import Quark

DATA = Path(os.getenv("WORKSHOP_DATA", "/data"))
STATE = Path(os.getenv("WORKSHOP_STATE", "/state"))
BACKUP = STATE / "backup"
OUTBOX = Path(os.getenv("RELEASE_OUTBOX", "/releases"))
DRIVES = {"quark": Quark, "baidu": Baidu}
OUTPUT = threading.Lock()


def plans():
    result = {}
    for source in (release_files(OUTBOX), public_files(DATA), backup_files(DATA, BACKUP)):
        for item in source:
            # Identical references are harmless. Keep ambiguous destinations
            # in the plan so an omitted item never looks like a withdrawal.
            if result.setdefault(item.remote, item) != item:
                result[item.remote] = None
    return result


def ledger(root):
    db = sqlite3.connect(root / "mirror.sqlite", timeout=10)
    db.row_factory = sqlite3.Row
    db.executescript("""
        CREATE TABLE IF NOT EXISTS connection (id INTEGER PRIMARY KEY, error TEXT, updated INTEGER);
        CREATE TABLE IF NOT EXISTS files (path TEXT PRIMARY KEY, scope TEXT, identity TEXT, size INTEGER, ref TEXT, synced INTEGER);
        CREATE TABLE IF NOT EXISTS pending (path TEXT PRIMARY KEY, scope TEXT, identity TEXT, size INTEGER);
        CREATE TABLE IF NOT EXISTS pending_receipts (path TEXT PRIMARY KEY, ref TEXT NOT NULL);
        CREATE TABLE IF NOT EXISTS failures (path TEXT PRIMARY KEY, error TEXT, attempts INTEGER, retry INTEGER);
    """)
    return db


def diagnostic(error):
    return str(error) if isinstance(error, DriveError) else type(error).__name__


def remove_public_copy(drive, remote, old):
    current = drive.lookup(remote)
    if current is None:
        return
    if current != (old["ref"], old["size"]):
        raise DriveError("Remote file changed before deletion")
    drive.remove(remote)
    if drive.lookup(remote) is not None:
        raise DriveError("Remote deletion not confirmed")


def clear_pending(db, remote):
    db.execute("DELETE FROM pending WHERE path=?", (remote,))
    db.execute("DELETE FROM pending_receipts WHERE path=?", (remote,))


def mirror(db, drive, items, force=False, verify=False, limit=None, deleted=()):
    synced = {row["path"]: row for row in db.execute("SELECT * FROM files")}
    pending = {row["path"]: row for row in db.execute(
        "SELECT pending.*,pending_receipts.ref FROM pending LEFT JOIN pending_receipts USING(path)")}
    errors = {row["path"]: row for row in db.execute("SELECT * FROM failures")}
    count, failed = 0, 0
    # Process unpublishing first, including old paths after reclassification.
    conflicts = {remote for remote, item in items.items() if item is None}
    stale = set()
    if not conflicts:
        for entries in (synced, pending):
            stale.update(path for path, row in entries.items()
                         if row["scope"] == "public" and path not in items)
    # Skip reading the deletion history entirely on ordinary polling cycles.
    if stale:
        deleted = set(deleted)
    if not conflicts:
        for path in errors.keys() - items.keys() - stale:
            db.execute("DELETE FROM failures WHERE path=?", (path,))
    db.commit()
    for remote in [*sorted(stale), *(p for p in items if p not in conflicts), *sorted(conflicts)]:
        item = items.get(remote)
        old = synced.get(remote)
        error = errors.get(remote)
        if error and error["retry"] > time.time() and not force:
            continue
        if item and old and old["identity"] == item.identity and remote not in pending and not verify and not error:
            continue
        if limit is not None and count + failed >= limit:
            break
        try:
            if remote in conflicts:
                raise DriveError("Ambiguous drive destination")
            if remote in pending:
                job = pending[remote]
                found = drive.lookup(remote)
                # An upload attempt and matching length alone do not prove
                # ownership. Require the provider receipt or an older, already
                # verified ledger entry. Old pending rows have no receipt.
                if found:
                    if job["ref"] and found == (job["ref"], job["size"]):
                        old = job
                        db.execute("INSERT OR REPLACE INTO files VALUES (?,?,?,?,?,?)",
                                   (remote, old["scope"], old["identity"], old["size"], old["ref"], int(time.time())))
                    elif not old or found != (old["ref"], old["size"]):
                        raise DriveError("Unconfirmed upload conflicts with a remote file")
                clear_pending(db, remote)
                db.commit()
            if old and (not item or old["identity"] != item.identity):
                if (not item and old["scope"] == "public"
                        and is_deleted_release(remote, old["identity"], deleted)):
                    remove_public_copy(drive, remote, old)
                else:
                    current = drive.lookup(remote)
                    if current is not None:
                        if current != (old["ref"], old["size"]):
                            raise DriveError("Remote file changed before withdrawal")
                        drive.move(remote, old["ref"], f"{PRIVATE}/retired/{uuid.uuid4().hex}")
                db.execute("DELETE FROM files WHERE path=?", (remote,))
                db.commit()
                old = None
            if item:
                if item.source.stat().st_size != item.size or item.source.is_symlink():
                    raise DriveError("Source changed")
                existing = drive.lookup(remote)
                if existing:
                    ref, size = existing
                    if not old or size != item.size or old["ref"] != ref:
                        raise DriveError("Remote name conflict")
                else:
                    db.execute("INSERT OR REPLACE INTO pending VALUES (?,?,?,?)",
                               (remote, item.scope, item.identity, item.size))
                    db.commit()
                    ref = drive.upload(item)
                    if not ref:
                        raise DriveError("Upload has no confirmed remote reference")
                    # Persist acknowledgement before replacing the ledger. A
                    # failed commit can then recover without adopting by size.
                    db.execute("INSERT OR REPLACE INTO pending_receipts VALUES (?,?)", (remote, ref))
                    db.commit()
                    clear_pending(db, remote)
                db.execute("INSERT OR REPLACE INTO files VALUES (?,?,?,?,?,?)",
                           (remote, item.scope, item.identity, item.size, ref, int(time.time())))
            db.execute("DELETE FROM failures WHERE path=?", (remote,))
            db.commit()
            count += 1
        except Exception as exc:
            db.rollback()
            attempts = (error["attempts"] if error else 0) + 1
            wait = min(3600, 60 * 2 ** min(attempts - 1, 6))
            db.execute("INSERT OR REPLACE INTO failures VALUES (?,?,?,?)",
                       (remote, diagnostic(exc), attempts, int(time.time()) + wait))
            db.commit()
            failed += 1
            if failed >= 3 and count == 0 and limit is not None:
                break
    return {"processed": count, "failed": failed}


@contextmanager
def lock(name):
    # Production CLI and daemon can be started concurrently on the ARM host.
    import fcntl
    with (STATE / (name + ".lock")).open("a") as stream:
        fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def dispatch(name, command):
    config = STATE / "config.json"
    cfg = json.loads(config.read_text(encoding="utf8")).get(name, {}) if config.exists() else {}
    if not cfg.get("enabled"):
        return {"status": "disabled"}
    root = STATE / name
    root.mkdir(exist_ok=True)
    db = ledger(root)
    try:
        if command == "status":
            plan = plans()
            saved = {r["path"]: r["identity"] for r in db.execute("SELECT path,identity FROM files")}
            last_error = db.execute("SELECT error,updated FROM connection WHERE id=1").fetchone()
            return {"status": "enabled", "auth": cfg.get("auth", "cookie" if name == "quark" else "oauth"),
                    "connection_error": dict(last_error) if last_error else None,
                    "expected": len(plan),
                    "conflicts": sum(i is None for i in plan.values()),
                    "pending": sum(i is None or saved.get(p) != i.identity for p, i in plan.items()),
                    "withdrawals": None if None in plan.values() else sum(
                        r["path"] not in plan for r in db.execute("SELECT path FROM files WHERE scope='public'")),
                    "failed": db.execute("SELECT COUNT(*) FROM failures").fetchone()[0],
                    "recent": [dict(r) for r in db.execute("SELECT * FROM failures ORDER BY retry DESC LIMIT 10")]}
        with lock(name):
            try:
                driver = DRIVES[name]
                if name == "baidu":
                    if cfg.get("auth", "oauth") not in ("cookie", "oauth"):
                        raise DriveError("Unknown Baidu authorization method")
                    if cfg.get("auth") == "cookie":
                        driver = BaiduCookie
                drive = driver(cfg, root)
            except Exception as exc:
                db.execute("INSERT OR REPLACE INTO connection VALUES (1,?,?)", (diagnostic(exc), int(time.time())))
                db.commit()
                raise
            db.execute("DELETE FROM connection")
            db.commit()
            if command == "reconnect":
                if name == "quark":
                    drive.configure(cfg)
                elif isinstance(drive, BaiduCookie):
                    drive.capacity()
                else:
                    drive.auth.unlink(missing_ok=True)
                    drive.token = {}
                    drive.access()
                return {"status": "connected"}
            if command == "capacity":
                return drive.capacity()
            plan = plans()
            return mirror(db, drive, plan, force=command in ("retry", "full"),
                          verify=command == "full", limit=8 if command == "daemon" else None,
                          deleted=deleted_release_files(DATA))
    finally:
        db.close()


def run(name, command):
    try:
        if name == "backup":
            with lock("backup"):
                snapshot(DATA, BACKUP, manual=command == "backup")
            return True
        result = dispatch(name, command)
        if command != "daemon" or result.get("processed") or result.get("failed"):
            with OUTPUT:
                print(name + " " + json.dumps(result, ensure_ascii=False), flush=True)
        return not result.get("failed")
    except BlockingIOError:
        with OUTPUT:
            print(name, "busy", flush=True)
    except Exception as exc:
        with OUTPUT:
            print(name, diagnostic(exc), flush=True)
    return False


def serve(name):
    while True:
        run(name, "daemon")
        time.sleep(900 if name == "backup" else 45)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=["status", "capacity", "reconnect", "preview", "sync", "retry", "full", "backup", "daemon"])
    parser.add_argument("--drive", choices=DRIVES)
    args = parser.parse_args()
    STATE.mkdir(parents=True, exist_ok=True)
    if args.command == "preview":
        plan = plans()
        if None in plan.values():
            print("conflicts", sum(i is None for i in plan.values()), "withdrawals deferred")
        for scope in ("public", "release", "backup"):
            files = [i for i in plan.values() if i is not None and i.scope == scope]
            print(scope, len(files), sum(i.size for i in files), "bytes")
        return
    names = [args.drive] if args.drive else list(DRIVES)
    if args.command == "backup":
        if not run("backup", "backup"):
            raise SystemExit(1)
        print("Backup complete")
        return
    if args.command == "daemon":
        names.append("backup")
        with concurrent.futures.ThreadPoolExecutor(len(names)) as pool:
            list(pool.map(serve, names))
    else:
        with concurrent.futures.ThreadPoolExecutor(len(names)) as pool:
            results = list(pool.map(lambda name: run(name, args.command), names))
        if not all(results):
            raise SystemExit(1)


if __name__ == "__main__":
    os.umask(0o077)
    main()
