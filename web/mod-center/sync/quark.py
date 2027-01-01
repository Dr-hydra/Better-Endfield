"""Use the Quark driver in a dedicated private OpenList instance, without a public port."""
from http.client import HTTPConnection
import json
from pathlib import PurePosixPath
import secrets
import time
from urllib.parse import quote

from baidu import DriveError


class Quark:
    host = "quark"
    root = PurePosixPath("/quark")

    def __init__(self, config, state):
        self.dirs = set()
        self.token = ""
        self.state = state
        self.login()
        if not (state / "mounted").exists():
            self.configure(config)

    def api(self, route, payload=None, item=None, retry=True):
        headers = {"Authorization": self.token, "Content-Type": "application/json"}
        conn = HTTPConnection(self.host, 5244, timeout=1800 if item else 90)
        try:
            endpoint = "/api/" + route
            if item:
                headers.update({"File-Path": quote(str(self.root / item.remote)), "Content-Length": str(item.size),
                                "As-Task": "false", "Content-Type": "application/octet-stream"})
                with item.source.open("rb") as src:
                    conn.request("PUT", endpoint, src, headers)
            elif payload is not None:
                conn.request("POST", endpoint, json.dumps(payload).encode(), headers)
            else:
                conn.request("GET", endpoint, headers=headers)
            result = json.load(conn.getresponse())
        finally:
            conn.close()
        if result["code"] == 401 and retry and self.token:
            self.login(force=True)
            return self.api(route, payload, item, retry=False)
        if result["code"] != 200:
            raise DriveError(f"OpenList {route} error {result['code']}")
        return result["data"]

    def login(self, force=False):
        password = self.state / "bridge-password"
        cache = self.state / "bridge-token"
        if not force and cache.exists():
            self.token = cache.read_text()
            return
        self.token = ""
        if not password.exists():
            password.write_text(secrets.token_urlsafe(36))
            password.chmod(0o600)
        credentials = {"username": "admin", "password": password.read_text()}
        if not self.api("public/init_status")["initialized"]:
            self.api("public/init/setup", dict(credentials, admin_username="admin", admin_password=credentials["password"]))
        self.token = self.api("auth/login", credentials)["token"]
        cache.write_text(self.token)
        cache.chmod(0o600)

    def configure(self, config):
        cookie = config.get("cookie", "").strip()
        if not cookie:
            raise DriveError("Quark authorization missing")
        mounts = self.api("admin/storage/list").get("content") or []
        current = next((m for m in mounts if m["mount_path"] == str(self.root)), None)
        if current and current["driver"] != "Quark":
            raise DriveError("Different driver already mounted")
        addition = {"cookie": cookie, "root_folder_id": str(config.get("parent_fid", "0")),
                    "only_list_video_file": False, "use_transcoding_address": False}
        params = dict(current or {}, mount_path=str(self.root), driver="Quark", cache_expiration=0,
                      addition=json.dumps(addition))
        self.api("admin/storage/update" if current else "admin/storage/create", params)
        self.api("fs/list", {"path": str(self.root), "refresh": True, "per_page": 1, "page": 1})
        (self.state / "mounted").touch()

    def capacity(self):
        self.api("fs/get", {"path": str(self.root)})
        return {"status": "connected", "quota": "unavailable via this driver"}

    def ensure(self, folder):
        key = str(folder)
        if key not in self.dirs:
            self.api("fs/mkdir", {"path": key})
            self.dirs.add(key)

    def lookup(self, remote):
        path = self.root / remote
        self.ensure(path.parent)
        page = 1
        while True:
            result = self.api("fs/list", {"path": str(path.parent), "refresh": True,
                                          "page": page, "per_page": 200})
            for row in result.get("content") or []:
                if row["name"] == path.name:
                    if row["is_dir"]:
                        raise DriveError("Quark folder conflicts with an upload")
                    ref = str(row.get("id") or str(row["size"]) + "@" + row["modified"])
                    return ref, int(row["size"])
            if page * 200 >= result["total"]:
                return None
            page += 1

    def upload(self, item):
        self.ensure((self.root / item.remote).parent)
        self.api("fs/put", item=item)
        for delay in (0, 2, 5):
            if delay:
                time.sleep(delay)
            existing = self.lookup(item.remote)
            if existing and existing[1] == item.size:
                return existing[0]
        raise DriveError("Quark upload not confirmed")

    def remove(self, remote):
        path = self.root / remote
        self.api("fs/remove", {"dir": str(path.parent), "names": [path.name]})

    def move(self, remote, ref, dest):
        current = self.lookup(remote)
        if current is None:
            return
        if current[0] != ref:
            raise DriveError("Quark remote file changed")
        target, path = self.root / dest, self.root / remote
        self.ensure(target)
        self.api("fs/move", {"src_dir": str(path.parent), "dst_dir": str(target), "names": [path.name]})
        if self.lookup(remote):
            raise DriveError("Quark move not confirmed")
