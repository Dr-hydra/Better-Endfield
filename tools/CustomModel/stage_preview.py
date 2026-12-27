"""Stage the manager's viewer under the creator host's private URL prefix."""
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT/'resources/bem-preview'
HOST = ROOT/'tools/CustomModel/dsh-plugin/lib/bem'


def stage_viewer(destination):
    viewer = destination/'viewer'
    viewer.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(HOST/'bridge.js', viewer/'bridge.js')
    for path in SOURCE.iterdir():
        if path.suffix not in ('.js', '.css', '.html', '.md'):
            continue
        text = path.read_text(encoding='utf-8')
        if path.name == 'index.html':
            text = text.replace('<script src="preview.js">', '<script src="bridge.js"></script><script src="preview.js">')
            text = text.replace('id="saveStatus"', 'id="saveStatus" hidden').replace('id="save"', 'id="save" hidden')
        elif path.suffix == '.js':
            # The manager owns the origin, but a DSH plugin owns only its prefix.
            text = text.replace('/data/', './data/').replace('`/decode-worker.js`', '`./decode-worker.js`')
            text = text.replace('if(window.chrome?.webview)', 'if(!window.BemHost && window.chrome?.webview)')
        (viewer/path.name).write_text(text, encoding='utf-8')
