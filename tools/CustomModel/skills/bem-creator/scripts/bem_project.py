#!/usr/bin/env python3
"""Inspect, patch and round-trip BEM projects using portable JSON and the installed BEM CLI."""
from __future__ import annotations

import argparse
import json
import struct
import sys
import tempfile
from pathlib import Path

from bem_audit import READ_ERRORS, read_manifest, selection_space
from bem_materials import audit_materials, apply_materials
from bem_rig import audit_rig, apply_rig
from bem_workspace import (Project, ToolError, discover_cli, load_object, manifest_refs, new_output,
                           project_path, publish, run_cli, write_json)

SECTIONS = ("summary", "resources", "components", "meshes", "draws", "textures", "parameters",
            "drivers", "options", "constraints", "rules", "deformations", "rig", "nodes", "palettes", "props", "issues")
PACKAGE = ("package_id", "name", "author", "version", "source_model_author", "description")
LEGACY_KEYS = ("root_offset", "visual_root_offset")


def package_info(m):
    return {k: m[k] for k in PACKAGE if k in m}


def legacy_placement(m):
    """For inspection only. The actual 1.6 target position must be supplied by the author."""
    result = []
    for key in LEGACY_KEYS:
        if key in m:
            row = m[key]
            delta = row.get("translation")
            if delta is None:
                delta = struct.unpack("<3f", struct.pack("<3I", *row["translation_bits"]))
            result.append({"path": row["path"], "local_delta": delta})
    return result


def resources(target):
    if "resources" in target:
        return {r["id"]: r for r in target["resources"]}
    return {target[name + "_resource"]: {"role": name} for name in ("world", "ui")}


def rows(section, m, materials, rig, project):
    """Produce addressable rows, keeping large palettes and rest tables out of summaries."""
    target = m["target"]
    if section == "resources":
        for rid, row in resources(target).items():
            yield {**row, "resource": rid}
    elif section in ("draws", "parameters", "drivers"):
        yield from materials[section]
    elif section == "components":
        for i, item in enumerate(target["components"]):
            fields = {k: v for k, v in item.items() if k not in ("bone_paths", "bone_names", "bind_space")}
            yield dict(fields, component=i, native_bones=len(item.get("bone_names", [])))
    elif section == "meshes":
        for i, mesh in enumerate(m["meshes"]):
            yield {**mesh, "mesh": i, "draws": len(mesh["draws"])}
    elif section == "textures":
        for i, row in enumerate(m["textures"]):
            yield {**row, "texture": i}
    elif section == "options":
        for row in m.get("option_groups", m.get("appearances", [])):
            yield {k: v for k, v in row.items() if k != "components"}
    elif section == "constraints":
        for i, condition in enumerate(m.get("selection_constraints", [])):
            yield {"constraint": i, "when": condition}
    elif section == "deformations":
        yield from m.get("mesh_deformations", [])
    elif section == "rules":
        if "component_rules" in m:
            yield from m["component_rules"]
        else:
            for look in m["appearances"]:
                for operation in look["components"]:
                    yield dict(operation, appearance=look["id"])
    elif section == "rig":
        for rid, data in rig["resources"].items():
            yield dict(data, resource=rid)
    elif section == "nodes":
        for rid, skeleton in target.get("skeletons", {}).items():
            poses = skeleton["rest_poses"]
            if project:
                source = iter(struct.iter_unpack("<10f", project.read(poses["source_payload"])))
                dest = iter(struct.iter_unpack("<10f", project.read(poses["target_payload"])))
            for i, node in enumerate(skeleton["nodes"]):
                row = dict(node, resource=rid, node=i)
                if project:
                    row["target_rest"] = next(dest, None)
                    if node["source_path"] is not None:
                        row["source_rest"] = next(source, None)
                yield row
    elif section == "palettes":
        for i, component in enumerate(target["components"]):
            for rid, paths in component.get("bone_paths", {}).items():
                for index, path in enumerate(paths):
                    yield dict(resource=rid, component=i, slot=index, path=path)
    elif section == "props":
        for rid, entries in target.get("prop_offsets", {}).items():
            for row in entries:
                yield dict(row, resource=rid)
    elif section == "issues":
        yield from rig["issues"]
        for warning in materials["warnings"]:
            yield {"severity": "warning", "message": warning}


def audit(args, scratch):
    source = args.source
    doc = project_path(source)
    project, minor = None, None
    if doc:
        editable = Project(doc)
        m = editable.manifest
        assets = editable.data
        if args.deep:
            project = editable
    else:
        assets = {}
        m, minor = read_manifest(source, assets=assets)
        if args.deep:
            project = Project.open(source, scratch / "input", discover_cli(args.cli))
            m = project.manifest
            assets = project.data

    materials = audit_materials(m)
    rig = audit_rig(m, project.read if project else None)
    choices, exact = selection_space(m)
    target = m["target"]
    ids = resources(target)
    result = dict(ok=rig["ok"], source=str(source), scope="rig-payloads" if project else "metadata",
                  validated=False, format_version=None if minor is None else f"1.{minor}",
                  package=package_info(m), game_baseline=m.get("game_baseline"),
                  target={k: v for k, v in target.items() if k in (
                      "id", "kind", "character_id", "profile_id", "world_resource", "ui_resource", "revision")},
                  required_capabilities=m.get("required_capabilities", []),
                  selection_space=choices, selection_exact=exact, features=materials["features"],
                  assets={k: k in assets for k in ("preview", "ui")},
                  counts=dict(resources=len(ids), components=len(target["components"]), meshes=len(m["meshes"]),
                              draws=len(materials["draws"]), textures=len(m["textures"]),
                              options=len(m.get("option_groups", m.get("appearances", []))),
                              skeletons=len(target.get("skeletons", {})),
                              prop_offsets=sum(map(len, target.get("prop_offsets", {}).values()))))
    if "default_appearance_id" in m:
        result["default_appearance_id"] = m["default_appearance_id"]
    if "id" in target:
        result["target"]["target_id"] = target["id"]
    if materials["features"]["legacy_root_offset"]:
        result["legacy_placement"] = legacy_placement(m)
    if not exact:
        materials["warnings"].append("Selection count unavailable. Use the official validate command.")
    if "game_baseline" not in m:
        materials["warnings"].append("No baseline. Supply the actual game versions before packing a new model.")
    issues = list(rows("issues", m, materials, rig, project))
    result.update(issue_count=len(issues), issues=issues[:5])
    if args.section == "summary":
        result["resources"] = list(ids) if args.all else list(ids)[:args.limit]
        if args.resource or args.mesh is not None or args.component is not None or args.find or args.offset:
            raise ToolError("SECTION", "Select a table with --section before filtering rows.")
        return result
    if args.resource and args.resource not in ids:
        raise ToolError("RESOURCE", "Unknown resource ID", resources=list(ids))
    count, items = 0, []
    for row in rows(args.section, m, materials, rig, project):
        if args.resource and row.get("resource") != args.resource:
            # A legacy draw/component is shared by both World and UI.
            if "resources" in target or args.section not in ("draws", "components"):
                continue
        if args.mesh is not None and row.get("mesh") != args.mesh:
            continue
        if args.component is not None and row.get("component") != args.component:
            continue
        if args.find and args.find.casefold() not in json.dumps(row, ensure_ascii=False).casefold():
            continue
        if count >= args.offset and (args.all or len(items) < args.limit):
            items.append(row)
        count += 1
    end = args.offset + len(items)
    result.update(section=args.section, total=count, offset=args.offset,
                  next_offset=end if end < count else None, items=items)
    return result


def export_patch(project, section):
    """Export existing overrides and measured rests as reusable input for apply."""
    m = project.manifest
    patch = {"expect": {"package_id": m["package_id"], "version": m["version"]}}
    if section in ("materials", "all"):
        edits = []
        for row in audit_materials(m)["draws"]:
            fields = {key: row[key] for key in ("material_overrides", "material_parameter_bindings") if key in row}
            if fields:
                selector = {k: row[k] for k in ("mesh", "draw", "material_component", "material_slot", "material_name")}
                edits.append(dict(match=selector, expect=1, **fields))
        if edits:
            patch["draws"] = edits
        for key in ("parameters", "drivers"):
            if m.get(key):
                patch[key] = m[key]
    if section in ("rig", "all"):
        target = m["target"]
        checked = audit_rig(m, project.read)
        if not checked["ok"]:
            raise ToolError("RIG", "Check the input pose and palette data first.", issues=checked["issues"])
        groups = {}
        for rid, skeleton in target.get("skeletons", {}).items():
            nodes, poses = skeleton["nodes"], skeleton["rest_poses"]
            group = groups[rid] = {"nodes": nodes, "palettes": {}}
            for side, key in (("source", "source_path"), ("target", "path")):
                paths = [node[key] for node in nodes if node[key] is not None]
                raw = project.read(poses[side + "_payload"])
                group[side + "_rest"] = dict(zip(paths, struct.iter_unpack("<10f", raw), strict=True))
            for component in target["components"]:
                if rid not in component.get("bone_paths", {}):
                    continue
                raw = project.read(component["bind_space"][rid]["poses"])
                # BEM stores matrix columns. Patch JSON and the measurement tools accept rows.
                matrices = [[values[i::4] for i in range(4)] for values in struct.iter_unpack("<16f", raw)]
                group["palettes"][str(component["id"])] = dict(
                    bone_paths=component["bone_paths"][rid], bindposes=matrices)
        for rid, rows in target.get("prop_offsets", {}).items():
            groups.setdefault(rid, {})["prop_offsets"] = rows
        if groups:
            patch["rig"] = {"resources": groups}
    if len(patch) == 1:
        raise ToolError("EMPTY_PATCH", "No matching material, parameter, driver, rig or attachment data.")
    return patch


def export(args):
    output = new_output(args.output)
    if doc := project_path(args.source):
        Project(doc).check_destination(output)
        cli = None
    else:
        read_manifest(args.source)
        cli = discover_cli(args.cli)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="bem-export-", dir=output.parent) as tmp:
        scratch = Path(tmp)
        project = Project.open(args.source, scratch / "input", cli)
        patch = export_patch(project, args.section)
        staged = scratch / "patch.json"
        write_json(staged, patch)
        publish(staged, output)
        notes = []
        if any("sound" in d for d in patch.get("drivers", [])):
            notes.append("Sound references use this project's payload IDs. Verify them before reuse.")
        if any(k in project.manifest for k in LEGACY_KEYS):
            notes.append("Historical placement was omitted. Review and migrate it separately.")
        return dict(ok=True, source=str(args.source), output=str(output), fields=list(patch),
                    resources=list(patch.get("rig", {}).get("resources", {})),
                    draws=len(patch.get("draws", [])), warnings=notes)


def baseline(value):
    if isinstance(value, str):
        out = {}
        for pair in value.split(","):
            key, delim, text = pair.partition("=")
            if not delim or key.strip() in out:
                raise ToolError("BASELINE", "Expected unique platform=value pairs and hotfix=N")
            out[key.strip()] = text.strip()
        value = out
    if not isinstance(value, dict) or value.keys() != {"windows-x64", "android-arm64", "hotfix"}:
        raise ToolError("BASELINE", "Provide windows-x64, android-arm64 and hotfix together.")
    for key in ("windows-x64", "android-arm64"):
        v = value[key]
        if not isinstance(v, str) or not 1 <= len(v) <= 64 or not v.isascii() or not v.isprintable():
            raise ToolError("BASELINE", f"{key}: use a nonempty printable ASCII version up to 64 characters.")
    counter = value["hotfix"]
    if type(counter) is int and 0 <= counter <= 0xffffffff:
        return value
    if isinstance(counter, str) and counter.isdigit() and len(counter) <= 10:
        return value
    raise ToolError("BASELINE", "hotfix must be a nonnegative counter.")


def translate_legacy(m, rig, migrate):
    if type(migrate) is not bool:
        raise ToolError("MIGRATION", "migrate_legacy_root must be true or false")
    old = any(k in m for k in LEGACY_KEYS)
    resources = rig.get("resources", {})
    if not isinstance(resources, dict) or not all(isinstance(row, dict) for row in resources.values()):
        raise ToolError("RIG", "Use a resource ID to object mapping in rig.resources")
    moved = {rid for rid, data in resources.items() if "root_translation" in data}
    has_move = bool(moved)
    if old and has_move and not migrate:
        raise ToolError("LEGACY_PLACEMENT", "Check the original parent space and all affected resources. "
                        "Set migrate_legacy_root to true with reviewed absolute 1.6 root positions.",
                        previous=legacy_placement(m))
    if not migrate or not old:
        return False
    # The old placement applied per loaded resource. Deleting it on behalf of
    # just one receiver can silently change World, UI or an independent prefab.
    affected = set(m["target"].get("skeletons", {}))
    if not affected or affected - moved:
        raise ToolError("MIGRATION", "Supply a reviewed absolute root_translation for each skeleton. "
                        "Use the existing position for any resource that should stay in place.",
                        missing=sorted(affected - moved))
    for key in LEGACY_KEYS:
        m.pop(key, None)
    m["required_capabilities"] = [c for c in m["required_capabilities"] if c != "root-offset-v1"]
    return True


def edit(project, patch, draw=None, game_baseline=None):
    """Edit the scratch copy only. Array indices in the patch address the input."""
    m = project.manifest
    before = set()
    for node, key in manifest_refs(m):
        index = node[key]
        if type(index) is not int or not 0 <= index < len(project.paths):
            raise ToolError("PAYLOAD_ID", f"Invalid original {key} reference: {index!r}")
        before.add(index)
    patch = dict(patch)
    expect = patch.pop("expect", {})
    guards = {key: m.get(key) for key in ("package_id", "version", "game_baseline")}
    guards.update({key: m["target"].get(key) for key in ("character_id", "profile_id")})
    guards["target_id"] = m["target"].get("id")
    if not isinstance(expect, dict) or expect.keys() - guards.keys():
        raise ToolError("EXPECT", "Use exact source identifiers.", supported=list(guards))
    for key, value in expect.items():
        if guards[key] != value:
            raise ToolError("SOURCE_CHANGED", f"Unexpected source {key}", expected=value, actual=guards[key])
    updates = patch.pop("package", {})
    if not isinstance(updates, dict) or updates.keys() - set(PACKAGE):
        raise ToolError("PACKAGE", "Unknown package metadata", supported=list(PACKAGE))
    for key, val in updates.items():
        if not isinstance(val, str) or not val.strip():
            raise ToolError("PACKAGE", "Expected nonempty package strings.", field=key)
    if "game_baseline" in patch:
        if game_baseline is not None:
            raise ToolError("BASELINE", "Provide the baseline in the patch or on the command line once.")
        game_baseline = baseline(patch.pop("game_baseline"))
    if game_baseline is not None:
        updates = {**updates, "game_baseline": baseline(game_baseline)}
    changed = [k for k, v in updates.items() if m.get(k) != v]
    m.update(updates)
    migrate = patch.pop("migrate_legacy_root", False)
    rig = patch.pop("rig", {})
    if not isinstance(rig, dict):
        raise ToolError("RIG", "rig must be an object with a resources table")
    # Sound IDs refer to the original project. A new split IB or pose cannot supply a missing sound.
    for driver in patch.get("drivers", []):
        if "sound" in driver and "payload" in driver["sound"]:
            project.payload(driver["sound"]["payload"])
    promoted = bool(rig or any(patch.values())) and project.promote_fixed()
    rig_edit = apply_rig(m, rig, project.read, project.add) if rig else {"changes": [], "warnings": []}
    migrated = translate_legacy(m, rig, migrate)
    materials = apply_materials(m, patch, draw)
    retired = project.save(before)
    review = audit_rig(m, project.read)
    if not review["ok"]:
        raise ToolError("RIG", "Invalid skeleton or binding data after edit.", issues=review["issues"])
    warnings = materials.pop("warnings") + rig_edit.pop("warnings")
    if migrated:
        warnings.append("Legacy placement removed. Verify every affected resource and the parent coordinate space.")
    return dict(metadata_changed=changed, fixed_appearances_promoted=promoted, legacy_placement_migrated=migrated,
                materials=materials, rig=rig_edit, retired_payloads=retired, warnings=list(dict.fromkeys(warnings)))


def apply(source, patch, output=None, *, draw=None, game_baseline=None, cli_path=None, draft=False):
    """Stage edits privately, validate and publish once. A dry run never leaves a package."""
    output = new_output(output) if output else None
    is_package = output is not None and output.suffix.lower() in (".bem", ".zip")
    if is_package and draft:
        raise ToolError("DRAFT", "Use --draft only for an editable directory or a dry run.")
    if output and not is_package and output.suffix.lower() == ".json":
        raise ToolError("OUTPUT_PATH", "Specify the new project directory, not its project.json.")
    doc = project_path(source)
    if doc and output:
        Project(doc).check_destination(output)
    if not doc:
        read_manifest(source)  # Reject multi-model downloads before invoking unpack.
    try:
        cli = discover_cli(cli_path)
    except ToolError:
        if not doc or is_package or cli_path:
            raise
        cli = None
    if output:
        output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="bem-edit-", dir=output.parent if output else None) as temp:
        scratch = Path(temp)
        project = Project.open(source, scratch / "edit", cli)
        if doc:
            project = project.stage(scratch / "edit")
        changes = edit(project, patch, draw, game_baseline)
        result = dict(ok=True, source=str(source), output=str(output) if output else None,
                      dry_run=output is None, validated=False, package=package_info(project.manifest),
                      game_baseline=project.manifest.get("game_baseline"), **changes)
        staged = project.root
        if not draft and cli and result["game_baseline"] is not None:
            built, verification = project.build(cli, scratch, bool(output and output.suffix.lower() == ".zip"))
            result.update(verification)
            if is_package:
                staged = built
        elif is_package:
            raise ToolError("BASELINE", "This package lacks a game baseline. Supply the verified versions "
                            "with --game-baseline or save to a new editable directory.")
        else:
            result["warnings"].append("Draft only. No official pack, validation or package readback.")
            if not cli:
                result["warnings"].append("Use --cli, BEM_CLI or BEM_REPO for binary tools.")
            if result["game_baseline"] is None:
                result["warnings"].append("Supply the actual baseline before packing.")
        if output:
            publish(staged, output)
        return result


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise ToolError("ARGUMENT", message)


def arguments(argv):
    parser = Parser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    doctor = sub.add_parser("doctor", help="identify the trusted CLI and check the interpreter")
    inspect = sub.add_parser("audit", help="read one model or project without modifying it")
    inspect.add_argument("--deep", action="store_true", help="also read skeleton TRS and bind matrices")
    inspect.add_argument("--section", choices=SECTIONS, default="summary")
    inspect.add_argument("--resource", help="exact resource ID")
    inspect.add_argument("--mesh", type=int, help="mesh index in meshes or draws")
    inspect.add_argument("--component", type=int, help="component index in components or palettes")
    inspect.add_argument("--find", help="case-insensitive substring in a row")
    inspect.add_argument("--offset", type=int, default=0)
    inspect.add_argument("--limit", type=int, default=20)
    inspect.add_argument("--all", action="store_true", help="return all remaining rows")
    change = sub.add_parser("apply", help="apply JSON in a private workspace, then verify the result")
    extract = sub.add_parser("export", help="export current material and rig settings as an editable patch")
    extract.add_argument("--section", choices=("materials", "rig", "all"), default="all")
    extract.add_argument("-o", "--output", required=True, type=Path, help="new patch JSON")
    for command in (doctor, inspect, extract, change):
        command.add_argument("--cli", help="converter executable, bem_tool.py or tool directory")
        command.add_argument("--report", type=Path, help="write the response to a fresh JSON file")
        if command is not doctor:
            command.add_argument("source", type=Path, help=".bem, single-model ZIP or editable project")
    change.add_argument("patch", type=Path, help="patch JSON, see references/BEM_PROJECT.md")
    change.add_argument("--draw", type=int, nargs=2, metavar=("MESH", "DRAW"))
    change.add_argument("--game-baseline", help="windows-x64=...,android-arm64=...,hotfix=N")
    choice = change.add_mutually_exclusive_group()
    choice.add_argument("-o", "--output", type=Path, help="fresh .bem, .zip or project directory")
    choice.add_argument("--dry-run", action="store_true", help="do not publish (default without -o)")
    change.add_argument("--draft", action="store_true", help="skip final packing, for editable work only")
    args = parser.parse_args(argv)
    if args.command == "audit":
        if args.offset < 0 or args.limit <= 0:
            raise ToolError("PAGE", "Use a nonnegative --offset and positive --limit.")
        for name, tables in (("mesh", ("meshes", "draws", "deformations")), ("component", ("components", "palettes")),
                             ("resource", ("resources", "rig", "components", "draws", "nodes", "palettes", "props"))):
            if getattr(args, name) is not None and args.section not in tables:
                raise ToolError("SECTION", f"--{name} requires one of --section {', '.join(tables)}")
    return args


def run(args):
    if args.command == "doctor":
        cli = discover_cli(args.cli)
        return dict(ok=True, python=sys.version.split()[0], cli=cli, version=run_cli(cli, "--version"))
    if args.command == "export":
        return export(args)
    if args.command == "audit":
        with tempfile.TemporaryDirectory(prefix="bem-audit-") as temp:
            return audit(args, Path(temp))
    return apply(args.source, load_object(args.patch), args.output, draw=args.draw,
                 game_baseline=args.game_baseline, cli_path=args.cli, draft=args.draft)


def failure(exc):
    result = dict(ok=False, code=getattr(exc, "code", "INVALID_INPUT"), error=str(exc))
    if isinstance(exc, ToolError):
        result["detail"] = exc.detail
    return result


def main(argv=None):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
    report, command = None, None
    try:
        args = arguments(argv)
        command = args.command
        if args.report:
            dest = new_output(args.report)
            output = getattr(args, "output", None)
            if output and (dest.resolve().is_relative_to(output.resolve()) or
                           output.resolve().is_relative_to(dest.resolve())):
                raise ToolError("REPORT_PATH", "Keep reports separate from output packages and directories.")
            if command != "doctor" and (project := project_path(args.source)):
                Project(project).check_destination(dest)
            dest.parent.mkdir(parents=True, exist_ok=True)
            report = dest
        result = run(args)
        json.dumps(result, allow_nan=False)
    except READ_ERRORS as exc:
        result = failure(exc)
    result.update(command=command, render_verified=False)
    if report:
        try:
            with report.open("x", encoding="utf-8") as f:
                json.dump(result, f, ensure_ascii=False, indent=2, allow_nan=False)
                f.write("\n")
            if result["ok"]:
                result = {k: result[k] for k in ("ok", "command", "validated", "output", "render_verified",
                                                "section", "total", "issue_count") if k in result}
            result["report"] = str(report)
        except OSError as exc:
            result["report_error"] = str(exc)
            result["ok"] = False
    print(json.dumps(result, ensure_ascii=False, allow_nan=False))
    return 0 if result["ok"] else 2


if __name__ == "__main__":
    sys.exit(main())
