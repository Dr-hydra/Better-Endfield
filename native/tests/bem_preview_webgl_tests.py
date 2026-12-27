"""Run with python native/tests/bem_preview_webgl_tests.py. Uses only a local browser."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


def browser_candidates():
    for key in ("BEM_PREVIEW_BROWSER", "CHROME_BIN"):
        if os.environ.get(key):
            yield Path(os.environ[key])
    for name in ("chrome-headless-shell", "chromium", "google-chrome", "chrome", "msedge"):
        if path := shutil.which(name):
            yield Path(path)
    if cache := os.environ.get("LOCALAPPDATA"):
        yield from sorted(Path(cache, "ms-playwright").glob(
            "chromium_headless_shell-*/chrome-headless-shell-*/chrome-headless-shell.exe"), reverse=True)
    for key in ("ProgramFiles(x86)", "ProgramFiles", "LOCALAPPDATA"):
        if root := os.environ.get(key):
            yield Path(root, "Microsoft/Edge/Application/msedge.exe")
            yield Path(root, "Google/Chrome/Application/chrome.exe")


class PreviewWebGLTests(unittest.TestCase):
    def run_page(self, url, size="1024,768"):
        browser = next((p for p in browser_candidates() if p.is_file()), None)
        if browser is None:
            self.skipTest("No local Chromium or Edge. Set BEM_PREVIEW_BROWSER to select an executable.")
        with tempfile.TemporaryDirectory(prefix="bem-preview-webgl-") as profile:
            run = subprocess.run([
                str(browser), "--headless=new", "--no-first-run", "--disable-extensions",
                "--disable-background-networking", "--no-default-browser-check", "--use-angle=swiftshader",
                "--enable-unsafe-swiftshader", "--force-device-scale-factor=1", f"--user-data-dir={profile}",
                f"--window-size={size}", "--dump-dom", url,
            ], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=45)
        self.assertEqual(run.returncode, 0, run.stderr[-1500:])
        result = re.search(r'<pre id="result">(.*?)</pre>', run.stdout, re.S)
        self.assertIsNotNone(result, run.stderr[-1500:])
        if result[1] == "SKIP WebGL2 unavailable":
            self.skipTest(result[1])
        self.assertEqual(result[1], "PASS", result[1] + "\n" + run.stderr[-1000:])

    def test_skinning_and_static_scene_transitions(self):
        self.run_page(Path(__file__).resolve().with_name("bem_preview_webgl.html").as_uri())

    def test_installed_package_page(self):
        tests = Path(__file__).resolve().parent
        source = tests.parents[1] / "resources" / "bem-preview"
        with tempfile.TemporaryDirectory(prefix="bem-preview-ui-") as temp:
            page = Path(temp) / "index.html"
            for asset in source.iterdir():
                if asset.suffix in (".js", ".css"):
                    shutil.copyfile(asset, page.parent / asset.name)
            # Keep the production page, scripts and CSP intact. Only the platform bridge and
            # per-session data requests are simulated, before the first preview request.
            shutil.copyfile(tests / "bem_preview_ui.js", page.parent / "bem_preview_ui.js")
            html = (source / page.name).read_text(encoding="utf-8")
            entry = '<script src="preview.js">'
            self.assertIn(entry, html)
            page.write_text(html.replace(entry, '<script src="bem_preview_ui.js"></script>' + entry),
                            encoding="utf-8")
            for query, size in [("theme=wpf&lang=en", "1280,800"),
                                ("theme=dark&lang=zh&android", "390,844"),
                                ("theme=endfield&lang=en&android&legacy", "640,320"),
                                ("theme=rhine&lang=zh&android&standalone", "360,720")]:
                with self.subTest(query=query):
                    self.run_page(page.as_uri() + "?" + query, size)


if __name__ == "__main__":
    unittest.main()
