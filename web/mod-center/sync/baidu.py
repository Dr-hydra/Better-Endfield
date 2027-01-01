"""Baidu Netdisk Open Platform, using the account's own application and refresh token."""
import hashlib
import json
from pathlib import PurePosixPath
import time
from urllib.parse import urlencode
from urllib.request import Request, urlopen
from uuid import uuid4

PAN = "https://pan.baidu.com"
FILE = PAN + "/rest/2.0/xpan/file"
BLOCK = 4 * 1024 * 1024


class DriveError(Exception):
    """Safe diagnostic containing no credentials, server bodies, or request URLs."""


def request(url, data=None, content_type="application/x-www-form-urlencoded"):
    if isinstance(data, dict):
        data = urlencode(data).encode()
    req = Request(url, data=data, headers={"Content-Type": content_type, "User-Agent": "pan.baidu.com"})
    with urlopen(req, timeout=120) as response:
        return json.load(response)


class Baidu:
    def __init__(self, config, state):
        self.config = config
        self.auth = state / "baidu-token.json"
        self.root = PurePosixPath(config.get("root") or "/apps/BetterEndfield")
        if not self.root.is_absolute() or ".." in self.root.parts:
            raise DriveError("Invalid Baidu application folder")
        self.token = {}
        if self.auth.exists():
            self.token = json.loads(self.auth.read_text())
        self.dirs = {"/"}

    def access(self, refresh=False):
        if refresh or self.token.get("expires", 0) < time.time() + 180:
            result = request("https://openapi.baidu.com/oauth/2.0/token", {
                "grant_type": "refresh_token", "client_id": self.config["client_id"],
                "client_secret": self.config["client_secret"],
                "refresh_token": self.token.get("refresh_token") or self.config["refresh_token"],
            })
            if not result.get("access_token"):
                raise DriveError("Baidu refresh failed")
            self.token = {"access_token": result["access_token"],
                          "refresh_token": result.get("refresh_token") or self.token.get("refresh_token"),
                          "expires": time.time() + int(result["expires_in"])}
            temp = self.auth.with_suffix(".tmp")
            temp.write_text(json.dumps(self.token))
            temp.chmod(0o600)
            temp.replace(self.auth)
        return self.token["access_token"]

    def api(self, method, params=None, body=None, url=FILE, content_type="application/x-www-form-urlencoded", allowed=()):
        for again in (False, True):
            query = dict(params or {}, access_token=self.access(again))
            if method:
                query["method"] = method
            data = request(url + "?" + urlencode(query), body, content_type)
            code = int(data.get("errno", data.get("error_code", 0)))
            if not code or code in allowed:
                return data
            if again or code not in (-6, 110, 111):
                raise DriveError(f"Baidu {method} error {code}")

    def capacity(self):
        info = self.api("", {"checkfree": 1, "checkexpire": 1}, url=PAN + "/api/quota")
        return {"total": info["total"], "used": info["used"]}

    def ensure(self, folder):
        if str(folder) in self.dirs:
            return
        self.ensure(folder.parent)
        if str(folder) != "/apps":
            self.api("create", body={"path": str(folder), "size": 0, "isdir": 1, "rtype": 0,
                                     "block_list": "[]"}, allowed=(-8,))
        self.dirs.add(str(folder))

    def lookup(self, remote):
        path = self.root / remote
        start = 0
        while True:
            response = self.api("list", {"dir": str(path.parent), "start": start, "limit": 1000}, allowed=(-9,))
            rows = response.get("list") or []
            for row in rows:
                if row["server_filename"] == path.name and not row["isdir"]:
                    return str(row["fs_id"]), int(row["size"])
            if len(rows) < 1000:
                return None
            start += len(rows)

    def upload(self, item):
        path = self.root / item.remote
        self.ensure(path.parent)
        with item.source.open("rb") as src:
            # MD5 of each API block is mandatory for precreate; no artifact digest.
            blocks = [hashlib.md5(chunk, usedforsecurity=False).hexdigest()
                      for chunk in iter(lambda: src.read(BLOCK), b"")]
            args = {"path": str(path), "size": item.size, "isdir": 0,
                    "block_list": json.dumps(blocks, separators=(",", ":")), "rtype": 0}
            pre = self.api("precreate", body=dict(args, autoinit=1))
            if pre.get("return_type") != 2:
                for index in pre["block_list"]:
                    src.seek(int(index) * BLOCK)
                    boundary = uuid4().hex
                    header = f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="block"\r\nContent-Type: application/octet-stream\r\n\r\n'
                    body = header.encode() + src.read(BLOCK) + f"\r\n--{boundary}--\r\n".encode()
                    block = self.api("upload", {"type": "tmpfile", "path": str(path), "uploadid": pre["uploadid"],
                                                "partseq": index}, body, "https://d.pcs.baidu.com/rest/2.0/pcs/superfile2",
                                     "multipart/form-data; boundary=" + boundary)
                    if block.get("md5", "").lower() != blocks[int(index)]:
                        raise DriveError("Baidu part verification failed")
                self.api("create", body=dict(args, uploadid=pre["uploadid"]))
        result = self.lookup(item.remote)
        if not result or result[1] != item.size:
            raise DriveError("Baidu upload not confirmed")
        return result[0]

    def remove(self, remote):
        result = self.api("filemanager", {"opera": "delete"},
                          {"async": 0, "filelist": json.dumps([str(self.root / remote)])})
        if any(r.get("errno") for r in result.get("info", [])):
            raise DriveError("Baidu deletion failed")

    def move(self, remote, ref, dest):
        current = self.lookup(remote)
        if current is None:
            return
        if current[0] != ref:
            raise DriveError("Baidu remote file changed")
        folder = self.root / dest
        self.ensure(folder)
        path = self.root / remote
        jobs = [{"path": str(path), "dest": str(folder), "newname": path.name}]
        result = self.api("filemanager", {"opera": "move"}, {"async": 0, "filelist": json.dumps(jobs), "ondup": "fail"})
        if any(r.get("errno") for r in result.get("info", [])) or self.lookup(remote):
            raise DriveError("Baidu move not confirmed")
