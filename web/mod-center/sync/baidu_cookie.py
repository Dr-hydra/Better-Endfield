"""Optional BaiduPCS-Py transport for a user-authorized Baidu Netdisk session."""
from io import BytesIO
from pathlib import PurePosixPath
from urllib.parse import urlsplit

from baidu import BLOCK, DriveError


def session_cookie(value):
    # Keep only the credential used by PCS file operations, not the whole browser session.
    raw = value.strip()
    if raw[:7].lower() == "cookie:":
        raw = raw[7:].strip()
    for field in raw.split(";"):
        name, _, token = field.strip().partition("=")
        if name == "BDUSS" and token and token.isascii() and token.isprintable():
            return "BDUSS=" + token
    raise DriveError("Baidu Netdisk session missing")


def client(cookie):
    from baidupcs_py.baidupcs import BaiduPCS, BaiduPCSError

    class FileClient(BaiduPCS):
        # The library's optional profile lookup uses a separate non-drive service.
        # Web identity is not needed for quota, metadata, upload, or move.
        def user_info(self):
            return {}

        def _request(self, method, url, **kwargs):
            parsed = urlsplit(url)
            if parsed.scheme != "https" or parsed.netloc != "pcs.baidu.com" or parsed.path not in (
                "/rest/2.0/pcs/file", "/rest/2.0/pcs/quota"
            ):
                raise DriveError("Unexpected Baidu endpoint")
            kwargs.update(timeout=(15, 180), allow_redirects=False)
            result = super()._request(method, url, **kwargs)
            if result.status_code != 200:
                raise DriveError(f"Baidu PCS HTTP {result.status_code}")
            return result

    api = FileClient(cookies={"BDUSS": session_cookie(cookie).partition("=")[2]})
    api._session.trust_env = False
    return api, BaiduPCSError


class BaiduCookie:
    def __init__(self, config, state):
        self.root = PurePosixPath(config.get("root") or "/")
        if not self.root.is_absolute() or ".." in self.root.parts:
            raise DriveError("Invalid Baidu folder")
        self.api, self.error = client(config.get("cookie", ""))
        self.dirs = {PurePosixPath("/")}

    def call(self, operation, *args, allowed=(), **kwargs):
        # Some PCS calls return an error object, others raise. Neither raw
        # responses nor request URLs may be exposed by the worker or console.
        try:
            data = getattr(self.api, operation)(*args, **kwargs)
            code = int(data.get("error_code") or data.get("errno") or 0)
        except self.error as exc:
            code = exc.error_code
            if not isinstance(code, int) or code == 0:
                raise DriveError("Baidu PCS connection failed") from None
        if code in allowed:
            return None
        if code:
            raise DriveError(f"Baidu PCS {operation} error {code}")
        return data

    def capacity(self):
        info = self.call("quota")
        return {"total": int(info["quota"]), "used": int(info["used"])}

    def ensure(self, folder):
        if folder in self.dirs:
            return
        self.ensure(folder.parent)
        self.call("makedir", str(folder), allowed=(31061,))
        self.dirs.add(folder)

    def lookup(self, remote):
        path = str(self.root / remote)
        meta = self.call("meta", path, allowed=(31063, 31066))
        if meta is None:
            return None
        rows = meta.get("list")
        if not rows or len(rows) != 1 or rows[0].get("path") != path or int(rows[0].get("isdir", 0)):
            raise DriveError("Baidu PCS unexpected metadata")
        return str(rows[0]["fs_id"]), int(rows[0]["size"])

    def upload(self, item):
        path = self.root / item.remote
        self.ensure(path.parent)
        with item.source.open("rb") as src:
            if item.size <= BLOCK:
                result = self.call("upload_file", src, str(path), ondup="newcopy")
            else:
                parts = [self.call("upload_slice", BytesIO(chunk))["md5"]
                         for chunk in iter(lambda: src.read(BLOCK), b"")]
                result = self.call("combine_slices", parts, str(path), ondup="newcopy")
        found = self.lookup(item.remote)
        if (result.get("path") != str(path) or not found or found[1] != item.size
                or str(result.get("fs_id")) != found[0]):
            raise DriveError("Baidu PCS upload not confirmed")
        return found[0]

    def move(self, remote, ref, dest):
        current = self.lookup(remote)
        if current is None:
            return
        if current[0] != ref:
            raise DriveError("Baidu PCS remote file changed")
        path, folder = self.root / remote, self.root / dest
        self.ensure(folder)
        self.call("rename", str(path), str(folder / path.name))
        if self.lookup(remote) or self.lookup(str(PurePosixPath(dest) / path.name)) != current:
            raise DriveError("Baidu PCS move not confirmed")
