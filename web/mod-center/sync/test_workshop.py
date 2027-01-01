"""Run with python -m unittest discover -s web/mod-center/sync."""
import json
import os
from pathlib import Path
import sqlite3
import tempfile
import unittest
from unittest.mock import Mock, patch
import zipfile

from baidu import Baidu, DriveError
from baidu_cookie import BaiduCookie, check_response, session_cookie
from catalog import Item, PRIVATE, PUBLIC, backup_files, public_files, release_files, snapshot
from release_outbox import queue_drive_release
from workshop import ledger, mirror


class WorkshopTests(unittest.TestCase):
    def test_manual_backup_does_not_run_drive_sync(self):
        import workshop
        with patch("sys.argv", ["workshop.py", "backup"]), patch.object(workshop, "STATE", self.root), \
                patch.object(workshop, "run", return_value=True) as run, patch("builtins.print"):
            workshop.main()
        run.assert_called_once_with("backup", "backup")

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "uploads"
        self.source.mkdir()
        (self.source / "file").write_bytes(b"test")
        (self.source / "preview").write_bytes(b"image")

    def test_scope_and_restorable_snapshot(self):
        db = sqlite3.connect(self.root / "catalog.sqlite")
        db.executescript("""
          CREATE TABLE resources(id,name,type,author_hidden,admin_hidden,updated_at);
          CREATE TABLE uploads(id,filename,size,kind,created_at);
          CREATE TABLE releases(resource_id,file_id,version,number);
          CREATE TABLE resource_targets(resource_id,target_id);
          CREATE TABLE resource_images(resource_id,upload_id);
          CREATE TABLE sessions(secret); CREATE TABLE oauth_states(secret);
          CREATE TABLE email_codes(secret); CREATE TABLE upload_sessions(secret);
          INSERT INTO sessions VALUES ('do-not-copy');
          INSERT INTO uploads VALUES ('file','test.zip',4,'file',0),('preview','cover.png',5,'image',0);
          INSERT INTO resources VALUES ('example','a/../b','character',0,0,0),('hidden','hide','weapon',0,1,0);
          INSERT INTO releases VALUES ('example','file','1.0',1),('example',NULL,'link',2),('hidden','file','',1);
          INSERT INTO resource_images VALUES ('example','preview');
          INSERT INTO resource_targets VALUES ('example','chr_0004_pelica'),('example','chr_0005_chen');
        """)
        db.close()
        public = list(public_files(self.root))
        self.assertEqual(len(public), 2)
        self.assertEqual({p.remote.split("/")[2] for p in public}, {"佩丽卡", "陈千语"})
        self.assertTrue(all(p.remote.startswith(PUBLIC + "/") and p.remote.endswith("/test.zip") for p in public))
        folder = self.root / "backup"
        snapshot(self.root, folder)
        snapshot(self.root, folder, manual=True)
        private = list(backup_files(self.root, folder))
        self.assertTrue(all(p.remote.startswith(PRIVATE + "/") for p in private))
        self.assertEqual(len(private), 4)  # two database snapshots, one image pack and one hosted file
        with zipfile.ZipFile(next((folder / "database").glob("*.zip"))) as z:
            restored = sqlite3.connect(z.extract("catalog.sqlite", self.root / "restore"))
            self.assertEqual(restored.execute("SELECT COUNT(*) FROM sessions").fetchone()[0], 0)
            self.assertEqual(restored.execute("SELECT COUNT(*) FROM resources").fetchone()[0], 2)
            restored.close()
        with zipfile.ZipFile(next((folder / "images").glob("*.zip"))) as z:
            self.assertEqual(z.read("preview"), b"image")

    def test_interrupted_upload_withdrawal_and_unmanaged_conflict(self):
        class Drive:
            files = {"external": ("preexisting", 4)}

            def lookup(self, path):
                return self.files.get(path)

            def upload(self, item):
                self.files[item.remote] = (item.identity, item.size)
                raise TimeoutError("private provider detail")

            def move(self, path, ref, dest):
                self.files[dest] = self.files.pop(path)

        db, drive = ledger(self.root), Drive()
        self.addCleanup(db.close)
        plan = {name: Item(name, self.source / "file", "file", 4, "public") for name in ("work", "external")}
        self.assertEqual(mirror(db, drive, plan)["failed"], 2)
        self.assertEqual(mirror(db, drive, plan, force=True), {"processed": 1, "failed": 1})
        self.assertEqual(mirror(db, drive, {})["processed"], 1)
        self.assertIn("external", drive.files)
        self.assertNotIn("work", drive.files)
        self.assertTrue(any(path.startswith(PRIVATE + "/retired/") for path in drive.files))

    def test_published_assets_only_and_nonblocking_failure(self):
        with patch.dict(os.environ, BE_RELEASE_DRIVE="1"):
            self.assertEqual(queue_drive_release("v1.2.3", self.source, ["file"], self.root), "queued")
            with patch("release_outbox.os.link", side_effect=OSError), patch("builtins.print") as report:
                self.assertEqual(queue_drive_release("v1.2.4", self.source, ["file"], self.root), "failed")
                report.assert_called_once()
        (self.source / "file").unlink()
        entries = list(release_files(self.root / "drive-outbox"))
        self.assertEqual([item.remote for item in entries], ["Better Endfield/1.2.3/file"])
        self.assertEqual(entries[0].source.read_bytes(), b"test")

    def test_cookie_drive_limits_credentials_and_distinguishes_missing_from_denied(self):
        with self.assertRaises(DriveError):
            session_cookie("other=dummy")
        self.assertEqual(session_cookie("Cookie: ignored=1; BDUSS=test=; unrelated=2"), "BDUSS=test=")
        with patch("baidu_cookie.client") as client:
            client.return_value = (client.api, ValueError)
            drive = BaiduCookie({"cookie": "BDUSS=test"}, self.root)
        meta = {"list": [{"path": "/Better Endfield/4.1.9/file", "isdir": 0, "fs_id": 7, "size": 5}]}
        response = Mock(status_code=404)
        response.json.return_value = {"error_code": 31066}
        missing = check_response(response).json()
        response.status_code = 403
        response.json.return_value = {"error_code": 31064}
        denied = check_response(response).json()
        response.status_code = 404
        response.json.side_effect = ValueError()
        with self.assertRaisesRegex(DriveError, "HTTP 404"):
            check_response(response)
        client.api.meta.side_effect = [missing, denied, meta, meta]
        path = "Better Endfield/4.1.9/file"
        self.assertIsNone(drive.lookup(path))
        with self.assertRaisesRegex(DriveError, "31064"):
            drive.lookup(path)
        self.assertEqual(drive.lookup(path), ("7", 5))
        with self.assertRaisesRegex(DriveError, "changed"):
            drive.move(path, "wrong", "archive")
        client.api.rename.assert_not_called()

        source = self.source / "large.zip"
        size = 8 * 1024**2
        with source.open("wb") as stream:
            stream.truncate(size)
        client.api.meta.side_effect = None
        receipt = {"path": "/" + path, "fs_id": 8, "size": size}
        client.api.meta.return_value = {"list": [receipt]}
        client.api.makedir.return_value = {"error_code": 31061}
        client.api.upload_file.return_value = receipt
        item = Item(path, source, "release", size, "release")
        self.assertEqual(drive.upload(item), "8")
        client.api.upload_file.assert_called_once()
        self.assertEqual(client.api.upload_file.call_args.args[0].name, str(source))
        self.assertEqual(client.api.upload_file.call_args.kwargs["ondup"], "newcopy")
        client.api.upload_slice.assert_not_called()

    def test_baidu_block_upload_and_confirmation(self):
        drive = Baidu({"root": "/apps/test"}, self.root)
        item = Item("backup/file", self.source / "file", "id", 4, "backup")
        seen = []
        def fake(method, params=None, body=None, *args, **kwargs):
            seen.append(method)
            if method == "precreate":
                self.assertEqual(len(json.loads(body["block_list"])), 2)
                return {"uploadid": "test", "block_list": [1]}
            if method == "upload":
                self.assertEqual(params["partseq"], 1)
                self.assertIn(b"\r\n\r\nst\r\n", body)
                return {"md5": expected}
            if method == "list":
                return {"list": [{"server_filename": "file", "isdir": 0, "size": 4, "fs_id": 5}]}
            return {}
        import hashlib
        expected = hashlib.md5(b"st", usedforsecurity=False).hexdigest()
        with patch.object(drive, "api", side_effect=fake), patch("baidu.BLOCK", 2):
            self.assertEqual(drive.upload(item), "5")
        self.assertEqual(seen[-4:], ["precreate", "upload", "create", "list"])
