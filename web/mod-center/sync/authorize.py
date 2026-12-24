"""Interactive server-only authorization. Credentials never appear in command arguments."""
import getpass
import json
import os
from pathlib import Path
import sys
import tempfile
import time
from urllib.parse import urlencode
import warnings

from baidu import Baidu, DriveError, request
from baidu_cookie import BaiduCookie, session_cookie
from quark import Quark
from workshop import STATE, lock


def secret(prompt):
    value = getpass.getpass(prompt).strip()
    if not value:
        raise SystemExit("已取消，未更改授权。")
    return value


def baidu_oauth():
    folder = input("百度应用文件夹名称，与开放平台配置一致（默认 BetterEndfield）> ").strip() or "BetterEndfield"
    if folder in (".", "..") or "/" in folder or "\\" in folder:
        raise SystemExit("只填写应用文件夹名，不要填写路径。")
    key = secret("AppKey / API Key（隐藏输入）> ")
    client_secret = secret("SecretKey（隐藏输入）> ")
    params = {"response_type": "code", "client_id": key, "redirect_uri": "oob", "scope": "basic netdisk", "confirm_login": 1}
    print("在自己的浏览器打开以下百度授权链接，确认网盘账号并授权。")
    print("https://openapi.baidu.com/oauth/2.0/authorize?" + urlencode(params))
    code = secret("粘贴百度返回的一次性授权码（隐藏输入）> ")
    result = request("https://openapi.baidu.com/oauth/2.0/token", {
        "grant_type": "authorization_code", "code": code, "client_id": key,
        "client_secret": client_secret, "redirect_uri": "oob",
    })
    if not result.get("refresh_token") or not result.get("access_token"):
        raise SystemExit("百度没有返回令牌，请核对应用权限、密钥和授权码。")
    cfg = dict(auth="oauth", client_id=key, client_secret=client_secret,
               root="/apps/" + folder, refresh_token=result["refresh_token"])
    with tempfile.TemporaryDirectory(dir=STATE) as tmp:
        drive = Baidu(cfg, Path(tmp))
        drive.token = {"access_token": result["access_token"], "expires": time.time() + 600}
        drive.capacity()
        drive.api("list", {"dir": cfg["root"], "limit": 1}, allowed=(-9,))
    return cfg


def baidu_cookie(root, parent):
    print("请使用本人百度网盘网页版的登录信息。第三方客户端只保留 PCS 所需的会话字段，登录失效后需重新授权。")
    value = secret("Cookie（隐藏输入）> ")
    cfg = dict(auth="cookie", cookie=session_cookie(value), root=parent)
    drive = BaiduCookie(cfg, root)
    quota = drive.capacity()
    if quota["total"] <= 0:
        raise DriveError("Baidu capacity unavailable")
    print("百度网盘剩余空间 %.1f GiB" % ((quota["total"] - quota["used"]) / (1024 ** 3)))
    return cfg


def quark(root):
    cookie = secret("夸克网盘 Cookie（隐藏输入）> ")
    if cookie.lower().startswith("cookie:"):
        cookie = cookie[7:].strip()
    if "=" not in cookie:
        raise SystemExit("Cookie 格式无效。")
    cfg = {"cookie": cookie, "parent_fid": "0"}
    for n in range(15):
        try:
            existing = (root / "mounted").exists()
            drive = Quark(cfg, root)
            if existing:
                drive.configure(cfg)
            drive.capacity()
            return cfg
        except ConnectionRefusedError:
            if n == 14:
                raise
            time.sleep(1)


def authorize(method):
    name = "baidu" if method == "baidu-cookie" else method
    path = STATE / "config.json"
    with lock("authorize"):
        settings = json.loads(path.read_text(encoding="utf-8"))
        old = settings[name]
        if old.get("enabled") and not (method == "baidu-cookie" and old.get("auth") == "cookie"):
            raise SystemExit("该网盘已启用。请先查看状态，避免误切账号。")
        if old.get("enabled"):
            print("更新授权时请使用原账号，避免在其他网盘继续使用旧账本。")
        print("将连接" + ("百度网盘" if name == "baidu" else "夸克网盘") + "。验证成功后会自动同步工坊作品、后续发布附件及私有备份。三个目录分开存放，不会创建分享链接。")
        if input("继续授权并启用同步？[y/N] ").lower().strip() not in ("y", "yes"):
            print("已取消，未更改授权。")
            return
        root = STATE / name
        root.mkdir(mode=0o700, exist_ok=True)
        if method == "baidu-cookie":
            parent = old.get("root", "/") if old.get("auth") == "cookie" else "/"
            cfg = baidu_cookie(root, parent)
        elif method == "baidu":
            cfg = baidu_oauth()
        else:
            cfg = quark(root)
        with lock(name):
            settings[name] = dict(cfg, enabled=True)
            with tempfile.NamedTemporaryFile("w", dir=STATE, delete=False, encoding="utf-8") as stream:
                json.dump(settings, stream, ensure_ascii=False, indent=2)
                stream.write("\n")
            temp = Path(stream.name)
            try:
                if name == "baidu":
                    (root / "baidu-token.json").unlink(missing_ok=True)
                temp.replace(path)
            finally:
                temp.unlink(missing_ok=True)
    print("授权检查通过，已启用后台同步。请勿分享系统备份或三个目录的父目录。")


if __name__ == "__main__":
    os.umask(0o077)
    warnings.simplefilter("error", getpass.GetPassWarning)
    if not sys.stdin.isatty():
        raise SystemExit("需要 SSH 交互终端，请使用 ssh -t。")
    if len(sys.argv) != 2 or sys.argv[1] not in ("baidu", "baidu-cookie", "quark"):
        raise SystemExit("选择 baidu、baidu-cookie 或 quark。")
    try:
        authorize(sys.argv[1])
    except (EOFError, KeyboardInterrupt):
        raise SystemExit("已取消。")
    except BlockingIOError:
        raise SystemExit("网盘同步或授权正在进行，请稍后再试。")
    except DriveError as exc:
        raise SystemExit("授权未通过，请核对配置。" + str(exc))
    except Exception as exc:
        raise SystemExit("授权未完成，请重试。错误类型 " + type(exc).__name__)
