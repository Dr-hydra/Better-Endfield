"""Build a mirror from a consistent catalog. Never crawl URLs or the upload directory."""
from dataclasses import dataclass
from datetime import datetime, timezone
import json
import os
from pathlib import Path, PurePosixPath
import re
import sqlite3
import tempfile
import zipfile

SHARED = Path(__file__).resolve().parents[1] / "shared"
PUBLIC = "Better Endfield 创意工坊"
PRIVATE = "Better Endfield 系统备份"
RELEASES = "Better Endfield"


def table(name):
    return {v["id"]: v for v in json.loads((SHARED / (name + ".json")).read_text(encoding="utf8"))}


TYPES, TARGETS, GROUPS = (table(name) for name in ("types", "targets", "weapon-groups"))


def safe(value, limit=120):
    """Keep names portable across both drives, including mixed CJK filenames."""
    name = re.sub(r'[\x00-\x1f\x7f\\/:*?"<>|]', "_", value).strip(" .")
    if len(name.encode()) > limit:
        ext = Path(name).suffix
        if len(ext.encode()) > 20:
            ext = ""
        name = name.encode()[:limit - len(ext.encode())].decode(errors="ignore").rstrip(" .") + ext
    return name or "_"


@dataclass(frozen=True)
class Item:
    remote: str
    source: Path
    identity: str
    size: int
    scope: str


def connect(data):
    db = sqlite3.connect((data / "catalog.sqlite").resolve().as_uri() + "?mode=ro", uri=True, timeout=10)
    db.row_factory = sqlite3.Row
    db.execute("PRAGMA query_only=ON")
    return db


def target_folder(kind, target):
    if kind not in ("character", "weapon"):
        return ()
    if target == "universal":
        return ("通用",)
    entry = TARGETS.get(target)
    if not entry:
        return ("未分类",)
    group = (GROUPS[entry["group"]]["name"],) if kind == "weapon" else ()
    return (*group, safe(entry["name"]))


def public_files(data):
    db = connect(data)
    try:
        # Each release of a multi-target work appears under every applicable target.
        rows = db.execute("""
            SELECT r.id,r.name,r.type,t.target_id,u.id AS upload,u.filename,u.size,l.version,l.number
            FROM resources r JOIN releases l ON l.resource_id=r.id
            JOIN uploads u ON u.id=l.file_id AND u.kind='file'
            LEFT JOIN resource_targets t ON t.resource_id=r.id
            WHERE r.author_hidden=0 AND r.admin_hidden=0 ORDER BY r.updated_at DESC,l.number DESC
        """).fetchall()
    finally:
        db.close()
    for row in rows:
        folder = target_folder(row["type"], row["target_id"])
        work = safe(row["name"], 96) + " [" + row["id"][:8] + "]"
        version = str(row["number"]).zfill(2) + (" " + safe(row["version"], 48) if row["version"] else "")
        path = PurePosixPath(PUBLIC, TYPES[row["type"]]["name"].replace(" ", ""), *folder, work, version, safe(row["filename"], 200))
        yield Item(str(path), data / "uploads" / row["upload"], row["upload"], row["size"], "public")


def deleted_release_files(data):
    """Only explicit release deletions authorize removing a public mirror copy."""
    db = connect(data)
    try:
        # The worker may be upgraded before the website creates this table.
        if not db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='deleted_release_files'").fetchone():
            return
        for row in db.execute("SELECT file_id,resource_id,number FROM deleted_release_files"):
            yield row["file_id"], row["resource_id"][:8], str(row["number"]).zfill(2)
    finally:
        db.close()


def is_deleted_release(remote, upload, deleted):
    # Existing ledgers store the upload ID, not the release ID. Work suffix and
    # sequence number are stable across renames, target changes and shared files.
    path = PurePosixPath(remote)
    if len(path.parts) < 5 or path.parts[0] != PUBLIC or ".." in path.parts:
        return False
    work = re.search(r" \[([a-f0-9]{8})\]$", path.parent.parent.name)
    number = path.parent.name.partition(" ")[0]
    return bool(work and (upload, work[1], number) in deleted)


def release_files(outbox):
    # Re-publishing a tag replaces that tag's assets. Expiry of the local
    # handoff does not request deletion of already mirrored release history.
    seen = set()
    for batch in sorted(outbox.glob("v*-*"), reverse=True):
        if not re.fullmatch(r"v\d+\.\d+\.\d+-\d+", batch.name) or not batch.is_dir() or batch.is_symlink():
            continue
        tag = batch.name.split("-")[0]
        if tag in seen:
            continue
        seen.add(tag)
        for path in sorted(batch.iterdir()):
            if path.is_file() and not path.is_symlink() and not path.name.startswith("."):
                remote = str(PurePosixPath(RELEASES, tag.removeprefix("v"), safe(path.name, 200)))
                yield Item(remote, path, batch.name + "/" + path.name, path.stat().st_size, "release")


def backup_files(data, backup):
    db = connect(data)
    try:
        rows = db.execute("""SELECT id,size FROM uploads u WHERE kind='file'
                             AND EXISTS (SELECT 1 FROM releases l WHERE l.file_id=u.id)""").fetchall()
    finally:
        db.close()
    for row in rows:
        key = row["id"]
        yield Item(f"{PRIVATE}/files/{key}", data / "uploads" / key, key, row["size"], "backup")
    for folder in ("images", "database"):
        for path in sorted((backup / folder).glob("*.zip"), reverse=True):
            yield Item(f"{PRIVATE}/{folder}/{path.name}", path, path.name, path.stat().st_size, "backup")


def archive_images(db, data, folder, stamp):
    archived = set()
    for old in folder.glob("*.zip"):
        with zipfile.ZipFile(old) as z:
            archived.update(z.namelist())
    batch, size, number = [], 0, 0

    def flush():
        nonlocal batch, size, number
        if not batch:
            return
        number += 1
        path = folder / f"{stamp}-{number:03}.zip"
        temp = path.with_suffix(".tmp")
        with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
            for source in batch:
                z.write(source, source.name)
        temp.replace(path)
        batch, size = [], 0

    for row in db.execute("""SELECT id,size FROM uploads u WHERE kind='image'
                             AND EXISTS (SELECT 1 FROM resource_images i WHERE i.upload_id=u.id) ORDER BY created_at"""):
        if row["id"] in archived:
            continue
        source = data / "uploads" / row["id"]
        if source.stat().st_size != row["size"]:
            raise ValueError("Image size mismatch")
        batch.append(source)
        size += row["size"]
        if size >= 128 * 1024**2:
            flush()
    flush()


def snapshot(data, backup, manual=False):
    """SQLite online backup, strip live credentials, then publish complete archives atomically."""
    now = datetime.now(timezone.utc)
    stamp = now.strftime("%Y-%m-%dT%H%M%S%fZ")
    folder = backup / "database"
    folder.mkdir(parents=True, exist_ok=True)
    images = backup / "images"
    images.mkdir(exist_ok=True)
    if not manual and any(folder.glob(stamp[:10] + "*.zip")):
        return
    with tempfile.TemporaryDirectory(dir=backup) as tmp:
        dbpath = Path(tmp) / "catalog.sqlite"
        src = connect(data)
        dst = sqlite3.connect(dbpath)
        dst.row_factory = sqlite3.Row
        try:
            src.backup(dst)
            dst.execute("PRAGMA journal_mode=DELETE")
            dst.execute("PRAGMA secure_delete=ON")
            for name in ("oauth_states", "sessions", "email_codes", "upload_sessions"):
                dst.execute("DELETE FROM " + name)
            dst.execute("""DELETE FROM uploads WHERE NOT EXISTS(SELECT 1 FROM releases WHERE file_id=uploads.id)
                           AND NOT EXISTS(SELECT 1 FROM resource_images WHERE upload_id=uploads.id)""")
            dst.commit()
            dst.execute("VACUUM")
            if dst.execute("PRAGMA quick_check").fetchone()[0] != "ok" or dst.execute("PRAGMA foreign_key_check").fetchone():
                raise ValueError("Invalid catalog snapshot")
            archive_images(dst, data, images, stamp)
        finally:
            src.close()
            dst.close()
        temp = Path(tmp) / "snapshot.zip"
        with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(dbpath, dbpath.name)
            for config in SHARED.glob("*.json"):
                z.write(config, "shared/" + config.name)
            # Only include explicitly non-secret server settings.
            z.writestr("settings.json", json.dumps({key: os.environ[key] for key in
                       ("PUBLIC_URL", "FILE_UPLOAD_GITHUB_IDS", "ADMIN_GITHUB_IDS") if key in os.environ}))
        temp.replace(folder / (stamp + ".zip"))
    # Keep recent daily/weekly/monthly restore points locally. Cloud copies are never purged here.
    retained = set()
    for file in sorted(folder.glob("????-??-??T*.zip"), reverse=True):
        day = datetime.strptime(file.name[:10], "%Y-%m-%d").replace(tzinfo=timezone.utc)
        age = (now.date() - day.date()).days
        if age < 7:
            continue
        bucket = day.strftime("week-%G-%V") if age < 35 else day.strftime("month-%Y-%m")
        if bucket in retained or age > 186:
            file.unlink()
        retained.add(bucket)
