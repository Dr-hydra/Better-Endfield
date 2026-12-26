"""Leave palettes, original channels, materials and cloth in the private CAB.

Only disposable, private assets are shortened. The selected BEM stays intact
and is the only source of full vertex/index streams and image bytes at run time.
"""
from pathlib import Path
import shutil

from prefab_lab.compact import CompactAssets
import bem_v1 as bem
from prepare_prefab_cache import selection
from prefab_lab.archive import require, split_id


class LightPackage(CompactAssets):
    def __init__(self, origin, report, root):
        source = Path(origin["package"])
        st = source.stat()
        require([st.st_size, st.st_mtime_ns] == origin["package_stamp"], "BEM changed after assembly")
        libraries = root / "packages"
        libraries.mkdir(exist_ok=True)
        self.file = libraries / source.name
        require(not self.file.exists(), "Duplicate package filename in this test catalog")
        shutil.copy2(source, self.file)
        self.manifest, self.payloads = bem.read_package(self.file)
        require(self.manifest["package_id"] == report["package_id"], "Different BEM package")
        minor = bem.geometry_minor(self.manifest, bem.package_minor(self.file))
        options = origin["options"]
        self.look = "&".join(o.replace("=", ":", 1) for o in options) if minor else origin["appearance"]
        self.ops = {op["target"]: op for op in selection(
            self.manifest, self.payloads, minor, origin["appearance"], options)}
        self.assets = {}
