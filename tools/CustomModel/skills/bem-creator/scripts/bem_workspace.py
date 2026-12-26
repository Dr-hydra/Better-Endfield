"""Portable BEM authoring I/O for the skill. Only the official CLI creates packages."""
from __future__ import annotations

import copy
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path, PurePosixPath

from bem_audit import parse_json


class ToolError(ValueError):
    def __init__(self, code, message, **detail):
        super().__init__(message)
        self.code, self.detail = code, detail


def load_object(path):
    return parse_json(Path(path).read_bytes())


def write_json(path, value):
    raw = json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
    Path(path).write_text(raw, encoding="utf-8")


def local_cli():
    """An optional path next to SKILL.md. Do not look in the working directory."""
    pin = Path(__file__).resolve().parents[1] / ".bem-cli.local"
    if pin.is_file():
        path = Path(pin.read_text(encoding="utf-8-sig").strip()).expanduser()
        if path.is_absolute() and path.is_file():
            return path
    return None


def discover_cli(explicit=None):
    """Resolve a trusted installation, never an input Mod's directory."""
    scripts = Path(__file__).resolve().parent
    exe = "BetterEndfieldNext.BemConverter.exe"
    override = explicit or os.environ.get("BEM_CLI") or os.environ.get("BEM_REPO")
    if override:
        candidate = Path(override).expanduser()
        roots = [candidate]
        if not candidate.exists() and shutil.which(str(override)):
            roots = [Path(shutil.which(str(override)))]
    else:
        # BEM-Tools/skills/bem-creator, app/skills/bem-creator or DSH/skills/bem-creator
        roots = [scripts.parents[2]] if len(scripts.parents) > 2 else []
        if pin := local_cli():
            roots.append(pin)
        for command in (exe, "bem-tools", "bem_tool.py"):
            found = shutil.which(command)
            if found:
                roots.append(Path(found))
    for root in roots:
        paths = [root] if root.is_file() else [
            root / exe, root / "tools" / "BemConverter" / exe, root / "bem_tool.py",
            root / "tools" / "CustomModel" / "bem_tool.py",
            root / "lib" / "bin" / "cli" / "bem_tool.py",
            root / "bem-tools", root / "app" / "bem_tool.py",
        ]
        for path in paths:
            if path.is_file():
                if path.suffix.lower() == ".py":
                    return [sys.executable, str(path.resolve())]
                return [str(path.resolve())]
    raise ToolError("CLI_NOT_FOUND", "Set BEM_CLI or --cli to the converter or bem_tool.py, "
                    "or set BEM_REPO to a checkout.", requested=str(override or ""))


def run_cli(cli, command, *arguments):
    """Consume exactly the converter's JSON, including failures. No shell interpolation."""
    env = dict(os.environ, PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1", PYTHONIOENCODING="utf-8")
    process = subprocess.run([*cli, command, *map(str, arguments)], capture_output=True, env=env)
    if command == "--version" and not process.returncode:
        return process.stdout.decode("utf-8-sig").strip()
    try:
        report = parse_json(process.stdout)
    except (UnicodeError, ValueError) as error:
        reason = (process.stderr or process.stdout).decode("utf-8", "replace").strip()
        raise ToolError("CLI_OUTPUT", reason[-1500:] or str(error), command=command) from error
    if process.returncode or report.get("success") is not True:
        issues = report.get("issues") or []
        message = issues[0].get("message") if issues else report.get("error")
        raise ToolError("CLI_FAILED", message or f"{command} failed", command=command, issues=issues)
    return report


def new_output(path):
    path = Path(path).absolute()
    if os.path.lexists(path):
        raise ToolError("OUTPUT_EXISTS", "Choose an unused output path.", path=str(path))
    return path


def publish(staged, output):
    """Publish only after readback. An existing file must never be replaced."""
    output = new_output(output)
    if staged.is_dir():
        staged.rename(output)
        return
    try:
        os.link(staged, output)
    except FileExistsError:
        raise
    except OSError:
        # External Android storage need not support hard links.
        with staged.open("rb") as source, output.open("xb") as dest:
            try:
                shutil.copyfileobj(source, dest, length=1024**2)
                dest.flush()
            except BaseException:
                dest.close()
                output.unlink(missing_ok=True)
                raise


def manifest_refs(m):
    """Mutable references in an editable project, in stable semantic order."""
    for mesh in m["meshes"]:
        for stream in mesh["streams"]:
            yield stream, "payload"
        if "option_groups" in m:
            for draw in mesh["draws"]:
                yield draw, "indices"
        else:
            yield mesh, "indices"
    for tex in m["textures"]:
        yield tex, "payload"
    for channel in m.get("mesh_deformations", []):
        for frame in channel["frames"]:
            if "payload" in frame:
                yield frame, "payload"
    for driver in m.get("drivers", []):
        if "sound" in driver:
            yield driver["sound"], "payload"
    target = m["target"]
    for resource in sorted(target.get("skeletons", {})):
        poses = target["skeletons"][resource]["rest_poses"]
        yield poses, "source_payload"
        yield poses, "target_payload"
    for component in target.get("components", []):
        for resource in sorted(component.get("bind_space", {})):
            yield component["bind_space"][resource], "poses"


def _inside(root, relative):
    if not isinstance(relative, str) or not relative or ":" in relative:
        raise ToolError("PROJECT_PATH", f"Expected a project-relative path: {relative!r}")
    rel = PurePosixPath(relative.replace("\\", "/"))
    if rel.is_absolute() or ".." in rel.parts or not rel.parts:
        raise ToolError("PROJECT_PATH", f"Path must stay inside the project: {relative!r}")
    result = root
    for part in rel.parts:
        result = result / part
        if result.is_symlink() or getattr(result, "is_junction", lambda: False)():
            raise ToolError("PROJECT_PATH", f"Linked asset paths are not portable: {relative}")
    if not result.resolve().is_relative_to(root.resolve()):
        raise ToolError("PROJECT_PATH", f"Asset outside project: {relative}")
    return result


def project_path(source):
    path = source / "project.json" if source.is_dir() else source
    return path if path.suffix.lower() == ".json" else None


class Project:
    """An editable snapshot. Read only referenced files and keep binary data on disk."""
    def __init__(self, path):
        self.root = path.resolve().parent
        self.data = load_object(path)
        if self.data.get("kind") == "bem-export-task":
            raise ToolError("EXPORT_TASK", "Use the editable project.json or the built model, "
                            "not an export task.", source=self.data.get("source"))
        if not isinstance(self.data.get("manifest"), dict) or not isinstance(self.data.get("payload_files"), list):
            raise ToolError("NOT_PROJECT", "Expected an editable project with manifest and payload_files.")
        self.manifest = self.data["manifest"]
        self.paths = self.data["payload_files"]

    @classmethod
    def open(cls, source, staging, cli):
        path = project_path(source)
        if path is not None:
            return cls(path)
        report = run_cli(cli, "unpack", source, "-o", staging)
        if "packages" in report:
            raise ToolError("ZIP_COLLECTION", "Select one model first.", members=len(report["packages"]))
        return cls(staging / "project.json")

    def payload(self, index):
        if type(index) is not int or not 0 <= index < len(self.paths):
            raise ToolError("PAYLOAD_ID", f"Unknown payload {index!r}", count=len(self.paths))
        path = _inside(self.root, self.paths[index])
        if not path.is_file() or not 0 < path.stat().st_size <= 512 * 1024**2:
            raise ToolError("PAYLOAD_FILE", f"Missing or invalid payload {index}: {path}")
        return path

    def read(self, index):
        return self.payload(index).read_bytes()

    def check_destination(self, output):
        # A nested report would become part of the input's next panel ZIP.
        if "ui" in self.data and output.resolve().is_relative_to(_inside(self.root, self.data["ui"]).resolve()):
            raise ToolError("OUTPUT_PATH", "Keep output and reports outside the original UI directory.")

    def assets(self):
        if "preview" in self.data:
            path = _inside(self.root, self.data["preview"])
            if not path.is_file():
                raise ToolError("PROJECT_ASSET", "Missing project cover")
            yield "preview", path
        if "ui" in self.data:
            panel = _inside(self.root, self.data["ui"])
            if not panel.is_dir():
                raise ToolError("PROJECT_ASSET", "Missing panel directory")
            if not (panel / "index.html").is_file():
                raise ToolError("PROJECT_ASSET", "Missing panel index.html")
            for file in sorted(panel.rglob("*")):
                _inside(self.root, file.relative_to(self.root).as_posix())
                if file.is_file():
                    yield "ui/" + file.relative_to(panel).as_posix(), file

    def stage(self, new_root):
        """Make an isolated project copy. A user folder can contain unrelated files."""
        files = [self.payload(i) for i in range(len(self.paths))]
        assets = dict(self.assets())
        new_root.mkdir()
        data = copy.deepcopy(self.data)
        data["payload_files"] = []
        (new_root / "payloads").mkdir()
        for i, path in enumerate(files):
            dest = f"payloads/{i:04d}.bin"
            shutil.copyfile(path, new_root / dest)
            data["payload_files"].append(dest)
        for name, path in assets.items():
            if name == "preview":
                data["preview"] = name = "preview.png"
            else:
                data["ui"] = "ui"
            dest = new_root / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, dest)
        write_json(new_root / "project.json", data)
        return Project(new_root / "project.json")

    def add(self, raw):
        index = len(self.paths)
        name = f"payloads/{index:04d}.bin"
        with (self.root / name).open("xb") as dest:
            dest.write(raw)
        self.paths.append(name)
        return index

    def promote_fixed(self):
        """Represent all 1.0 looks as one group and split the shared index ranges."""
        m = self.manifest
        if "option_groups" in m:
            return False
        looks = m.pop("appearances")
        default = m.pop("default_appearance_id")
        rules = [{"target": i, "candidates": []} for i in range(len(m["target"]["components"]))]
        choices = []
        for look in looks:
            choices.append({k: look[k] for k in ("id", "name", "description") if k in look})
            if [c["target"] for c in look["components"]] != list(range(len(rules))):
                raise ToolError("FIXED_TARGETS", "Appearance does not cover the target table in order")
            for operation in look["components"]:
                item = dict(operation)
                target = item.pop("target")
                item["when"] = {"eq": ["appearance", look["id"]]}
                rules[target]["candidates"].append(item)
        m["option_groups"] = [{"id": "appearance", "default": default, "name": "Appearance", "choices": choices}]
        m["component_rules"] = rules
        for i, mesh in enumerate(m["meshes"]):
            index = mesh.pop("indices")
            size = mesh["index_size"]
            count = mesh.pop("index_count")
            raw = self.read(index)
            if type(size) is not int or size not in (2, 4) or len(raw) != count * size:
                raise ToolError("INDEX_LENGTH", f"Mesh {i} index count or width does not match its payload")
            end = 0
            for j, draw in enumerate(mesh["draws"]):
                first = draw.pop("start")
                length = draw["count"]
                if first != end or length <= 0 or length % 3 or first + length > count:
                    raise ToolError("INDEX_RANGE", f"Invalid original mesh {i}, draw {j} range")
                end += length
                draw["indices"] = index if length == count else self.add(raw[first * size:end * size])
            if end != count:
                raise ToolError("INDEX_RANGE", f"Draws do not cover the original mesh {i}")
        caps = m["required_capabilities"]
        caps[:] = [c for c in caps if c != "fixed-appearances"]
        if "composable-options" not in caps:
            caps.append("composable-options")
        return True

    def save(self, original_refs):
        # Only retire data displaced by this edit. A shared reference may still
        # belong to a second resource, an animation frame or a driver sound.
        refs = list(manifest_refs(self.manifest))
        used = {node[key] for node, key in refs}
        for node, key in refs:
            index = node[key]
            if type(index) is not int or index < 0 or index >= len(self.paths):
                raise ToolError("PAYLOAD_ID", f"Invalid {key} reference: {index!r}")
        for driver in self.manifest.get("drivers", []):
            if "sound" in driver:
                size = self.payload(driver["sound"]["payload"]).stat().st_size
                if not 16 <= size <= 32 * 1024**2:
                    raise ToolError("SOUND_LENGTH", "Driver sound payload outside 16 B to 32 MiB",
                                    driver=driver["id"], size=size)
        retired = original_refs - used
        if retired:
            mapping = {}
            keep = []
            for index, name in enumerate(self.paths):
                if index in retired:
                    continue
                mapping[index] = len(keep)
                keep.append(name)
            for name in {self.paths[i] for i in retired} - set(keep):
                _inside(self.root, name).unlink()
            self.paths[:] = keep
            for node, key in refs:
                node[key] = mapping[node[key]]
        write_json(self.root / "project.json", self.data)
        return len(retired)

    def verify(self, other):
        """Compare semantics and referenced bytes even when the writer deduplicates IDs."""
        def normalized(m):
            m = copy.deepcopy(m)
            values = []
            for node, field in manifest_refs(m):
                values.append(node[field])
                node[field] = None
            return m, values

        expected, before = normalized(self.manifest)
        actual, after = normalized(other.manifest)
        # prepare_export can add implied capabilities. Never lose one.
        if not set(expected.pop("required_capabilities")) <= set(actual.pop("required_capabilities")):
            raise ToolError("READBACK", "A required capability disappeared")
        if expected != actual or len(before) != len(after):
            fields = sorted(k for k in expected.keys() | actual.keys() if expected.get(k) != actual.get(k))
            raise ToolError("READBACK", "Unexpected manifest change", fields=fields)
        pairs = set(zip(before, after))
        for old, new in sorted(pairs):
            if not identical(self.payload(old), other.payload(new)):
                raise ToolError("READBACK", "Referenced resource bytes changed", before=old, after=new)
        original_assets, new_assets = dict(self.assets()), dict(other.assets())
        if original_assets.keys() != new_assets.keys() or any(
                not identical(path, new_assets[key]) for key, path in original_assets.items()):
            raise ToolError("READBACK", "Presentation assets changed")
        return {"payload_pairs": len(pairs), "assets": len(original_assets), "manifest": True}

    def build(self, cli, scratch, zipped=False):
        binary = scratch / "result.bem"
        run_cli(cli, "pack", self.root / "project.json", "-o", binary)
        model = binary
        if zipped:
            model = scratch / "result.zip"
            run_cli(cli, "pack-zip", binary, "-o", model)
        report = run_cli(cli, "validate", model)
        check = self.open(model, scratch / "check", cli)
        verified = self.verify(check)
        return model, {"validated": True, "format_version": report["format_version"],
                       "selection_space": report.get("selection_space"), "readback": verified,
                       "size": model.stat().st_size}


def identical(left, right):
    if left.stat().st_size != right.stat().st_size:
        return False
    with left.open("rb") as a, right.open("rb") as b:
        while chunk := a.read(1024**2):
            if chunk != b.read(len(chunk)):
                return False
        return not b.read(1)
