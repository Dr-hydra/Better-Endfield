#!/usr/bin/env python3
"""Audit and patch BEM 1.6 rig data, or check measured rest and attachment matrices."""
from __future__ import annotations

import argparse
import copy
import json
import struct
import sys
import zipfile
from collections import Counter
from pathlib import Path

if __package__:
    from . import bem_rig_math as rig_math
else:
    import bem_rig_math as rig_math


TRS = struct.Struct("<10f")
MATRIX = struct.Struct("<16f")
XYZ = struct.Struct("<3f")
COORDS = "unity-y-up-left-handed"
POSE_ENCODING = "trs-f32-le-v1"
BIND_ENCODING = "matrix4x4-f32-colmajor"
SKELETON, ANIMATION, PROP = "skeleton-v1", "skeleton-animation-retarget-v1", "prop-offsets-v1"
SIDES = ("source", "target")
check_bindpose = rig_math.check_bindpose
fit_attachment = rig_math.fit_attachment


def _require(condition, loc, message):
    if not condition:
        raise ValueError(f"{loc}: {message}")


def _obj(value, loc, *, fields=None, allowed=None):
    _require(isinstance(value, dict), loc, "expected an object")
    if fields is not None:
        _require(set(value) == fields, loc, f"expected exactly {', '.join(sorted(fields))}")
    if allowed is not None:
        extra = set(value) - allowed
        _require(not extra, loc, f"unknown fields {sorted(map(str, extra))}")
    return value


def _path(value, loc):
    _require(isinstance(value, str) and not any(ch in value for ch in ("\\", ":", "\0")) and
             not any(p in ("", ".", "..") for p in value.split("/")) and len(value.encode()) <= 4096,
             loc, "expected a canonical resource-relative path of at most 4096 UTF-8 bytes")
    return value


def _resources(target):
    """Index the target table. Old-style skinned components cover both actual resource keys."""
    explicit = "resources" in target
    if explicit:
        _require(isinstance(target["resources"], list), "target.resources", "expected a list")
        ids = [_obj(r, "target.resources[]").get("id") for r in target["resources"]]
    else:
        ids = [target.get("world_resource"), target.get("ui_resource")]
    _require(ids and all(isinstance(r, str) and r for r in ids) and len(set(ids)) == len(ids),
             "target", "expected unique nonempty resource IDs")
    by_resource = {rid: [] for rid in ids}
    components = target.get("components")
    _require(isinstance(components, list), "target.components", "expected a component list")
    for i, c in enumerate(components):
        loc = f"target.components[{i}]"
        _obj(c, loc)
        _require(type(c.get("id")) is int and c["id"] == i, loc, "component id must equal its index")
        if explicit:
            rid = c.get("resource")
            _require(isinstance(rid, str) and rid in by_resource, loc + ".resource", "unknown resource")
            _require(c.get("renderer_kind") in ("static", "skinned"), loc, "unknown renderer_kind")
            if c["renderer_kind"] == "skinned":
                by_resource[rid].append(i)
        elif c.get("bone_names"):
            for indices in by_resource.values():
                indices.append(i)
    return by_resource


def _nodes(nodes, loc):
    _require(isinstance(nodes, list) and 0 < len(nodes) <= 65536, loc, "expected 1..65536 ordered nodes")
    targets, sources = {}, {}
    for i, node in enumerate(nodes):
        at = f"{loc}[{i}]"
        _obj(node, at, fields={"path", "parent", "source_path", "driver"})
        path = _path(node["path"], at + ".path")
        _require(path not in targets, at + ".path", f"duplicate target {path}")
        if i:
            parent = _path(node["parent"], at + ".parent")
            _require(parent in targets and path.startswith(parent + "/"), at + ".parent",
                     f"parent of {path} must precede the child and match its prefix")
        else:
            _require(node["parent"] is None, at + ".parent", "first node must be the unique root")
        source = node["source_path"]
        if source is not None:
            _path(source, at + ".source_path")
            _require(source not in sources, at + ".source_path", f"duplicate source {source}")
            sources[source] = node
        driver = _obj(node["driver"], at + ".driver")
        mode = driver.get("mode")
        if mode == "follow_source":
            _obj(driver, at + ".driver", fields={"mode", "source_path"})
            follow = _path(driver["source_path"], at + ".driver.source_path")
            _require(source is None and follow in sources, at + ".driver",
                     "follow_source needs a new node and an earlier native source_path")
        else:
            _obj(driver, at + ".driver", fields={"mode"})
            _require(mode == "identity" or (mode == "retarget_source" and source is not None),
                     at + ".driver", "use identity or retarget_source with a native source_path")
        targets[path] = node
    return {"source": sources, "target": targets}


def _quaternion(q, loc):
    _require(abs(sum(x * x for x in q) - 1.0) <= 0.001, loc, "expected a unit xyzw quaternion")


def _position(trs):
    # Compare the actual float32 positions. A decimal in a patch may have more precision.
    return XYZ.unpack(XYZ.pack(*trs[:3]))


def _offset(entry, loc):
    _obj(entry, loc)
    anchor = _path(entry.get("anchor_path"), loc + ".anchor_path")
    name = ""
    if "prop_name" in entry:
        name = _path(entry["prop_name"], loc + ".prop_name")
        _require("/" not in name and not name.endswith("(Clone)") and len(name.encode()) <= 256,
                 loc + ".prop_name", "expected a single object name without (Clone), at most 256 UTF-8 bytes")
    _require("translation" in entry or "rotation" in entry, loc, "supply translation or rotation")
    if "translation" in entry:
        rig_math.vector(entry["translation"], 3, loc + ".translation")
    if "rotation" in entry:
        _quaternion(rig_math.vector(entry["rotation"], 4, loc + ".rotation"), loc + ".rotation")
    return anchor, name


def _selectors(entries, loc):
    _require(isinstance(entries, list) and 0 < len(entries) <= 64, loc, "expected 1..64 prop rules")
    names, by_key = {}, {}
    for i, entry in enumerate(entries):
        anchor, name = _offset(entry, f"{loc}[{i}]")
        seen = names.setdefault(anchor, set())
        _require("" not in seen and (name or not seen) and name not in seen, f"{loc}[{i}]",
                 f"duplicate or overlapping prop selector at {anchor}")
        seen.add(name)
        by_key[(anchor, name)] = i
    return by_key


class _Pending:
    """New bytes in a private draft. Delay allocating real payload IDs until validation succeeds."""
    def __init__(self, raw):
        self.raw = raw


def _bytes(read, payload, size, loc):
    if isinstance(payload, _Pending):
        _require(len(payload.raw) == size, loc, f"new payload expected {size} bytes")
        return payload.raw
    _require(type(payload) is int and 0 <= payload <= 0xffffffff, loc, "expected a nonnegative payload id")
    if read is None:
        return None
    try:
        raw = read(payload)
    except (KeyError, IndexError, ValueError, OSError, RuntimeError) as exc:
        raise ValueError(f"{loc}: cannot read payload {payload} ({exc})") from exc
    _require(isinstance(raw, (bytes, bytearray, memoryview)), loc, f"payload {payload} must return bytes")
    _require(len(raw) == size, loc, f"payload {payload} expected {size} bytes, got {len(raw)}")
    return raw


def _read_rest(poses, side, paths, read, loc):
    count, field = side + "_count", side + "_payload"
    _require(type(poses.get(count)) is int and poses[count] == len(paths),
             loc + "." + count, f"expected {len(paths)} records in node order")
    raw = _bytes(read, poses.get(field), TRS.size * len(paths), loc + "." + field)
    if raw is None:
        return {}
    result = {}
    for i, (path, trs) in enumerate(zip(paths, TRS.iter_unpack(raw))):
        at = f"{loc}.{field}[{i}] ({path})"
        rig_math.vector(trs, 10, at)
        _quaternion(trs[3:7], at)
        x, y, z = trs[7:]
        _require(min(x, y, z) > 0 and max(abs(x - y), abs(x - z)) < 0.0001, at,
                 "expected positive uniform rest scale")
        result[path] = trs
    return result


def _read_skeleton(skeleton, loc, read, report):
    _obj(skeleton, loc, fields={"coordinate_system", "root_path", "nodes", "rest_poses"})
    _require(skeleton["coordinate_system"] == COORDS, loc + ".coordinate_system", f"expected {COORDS}")
    nodes = skeleton["nodes"]
    paths = _nodes(nodes, loc + ".nodes")
    _require(nodes[0]["path"] == skeleton["root_path"], loc + ".root_path", "must equal the first path")
    _require(paths["source"], loc + ".rest_poses.source_count",
             "at least one measured native mapping is needed because BEM disallows empty payloads")
    report.update(root_path=skeleton["root_path"], node_count=len(nodes), source_count=len(paths["source"]),
                  added=len(nodes) - len(paths["source"]), reused=sum(n["path"] == n["source_path"] for n in nodes),
                  drivers=dict(Counter(n["driver"]["mode"] for n in nodes)), rest_poses={},
                  root=copy.deepcopy(nodes[0]))
    place = loc + ".rest_poses"
    poses = _obj(skeleton["rest_poses"], place, fields={
        "encoding", "source_count", "target_count", "source_payload", "target_payload"})
    _require(poses["encoding"] == POSE_ENCODING, place + ".encoding", f"expected {POSE_ENCODING}")
    records = {}
    for side in SIDES:
        count = len(paths[side])
        summary = dict(payload=poses[side + "_payload"], count=count, expected_bytes=count * TRS.size,
                       checked=False)
        report["rest_poses"][side] = summary
        records[side] = _read_rest(poses, side, paths[side], read, place)
        summary["checked"] = read is not None
    if read is not None:
        root = report["root"]
        root["target_rest"] = list(records["target"][root["path"]])
        if root["source_path"] is not None:
            root["source_rest"] = list(records["source"][root["source_path"]])
        for i, node in enumerate(nodes):
            driver = node["driver"]
            if driver["mode"] == "identity":
                continue
            source = records["source"][driver.get("source_path", node["source_path"])]
            target = records["target"][node["path"]]
            at = f"{loc}.nodes[{i}].driver"
            _require(min(source[7], target[7]) > 0.0001, at,
                     "animation mapping requires source and target rest scale X > 0.0001")
            if driver["mode"] == "follow_source":
                _require(abs(sum(source[k] * target[k] for k in range(3, 7))) >= 0.9999, at,
                         f"follow_source rest rotation mismatch at {node['path']}")
    return paths["target"]


def _palette_paths(paths, loc, targets=None):
    _require(isinstance(paths, list) and 0 < len(paths) <= 65536, loc, "expected 1..65536 palette paths")
    seen = set()
    for i, path in enumerate(paths):
        at = f"{loc}[{i}]"
        _path(path, at)
        _require(path not in seen, at, f"duplicate palette path {path}")
        _require(targets is None or path in targets, at, f"unknown target path {path}")
        seen.add(path)
    return paths


def _read_palette(c, rid, targets, read, report):
    loc = f"target.components[{c['id']}]"
    paths = _palette_paths(c["bone_paths"][rid], loc + ".bone_paths." + rid, targets)
    loc += ".bind_space." + rid
    spaces = _obj(c["bind_space"][rid], loc, fields={"mode", "encoding", "count", "poses"})
    _require(spaces["mode"] == "package" and spaces["encoding"] == BIND_ENCODING, loc,
             f"expected package {BIND_ENCODING}")
    _require(type(spaces["count"]) is int and spaces["count"] == len(paths),
             loc + ".count", f"expected {len(paths)} bindposes")
    size = len(paths) * MATRIX.size
    report.update(count=len(paths), payload=spaces["poses"], expected_bytes=size, checked=False,
                  rest_closure="unmeasured: requires bone_world and renderer_world at rest")
    raw = _bytes(read, spaces["poses"], size, loc + ".poses")
    if raw is not None:
        for i, values in enumerate(MATRIX.iter_unpack(raw)):
            at = f"{loc}.poses[{i}] ({paths[i]})"
            rows = rig_math.matrix([values[r::4] for r in range(4)], at)
            rig_math.inverse(rows, at)
        report["checked"] = True


def audit_rig(manifest, read_payload=None) -> dict:
    """Return per-resource summaries and located issues. With no reader, inspect only metadata."""
    issues, resources = [], {}
    result = dict(ok=True, deep=read_payload is not None, resources=resources, issues=issues)

    def issue(code, error, severity="error"):
        path, _, message = str(error).partition(": ")
        issues.append(dict(severity=severity, code=code, path=path, message=message))
        if severity == "error":
            result["ok"] = False

    try:
        target = _obj(_obj(manifest, "manifest").get("target"), "target")
        index = _resources(target)
        skeletons = _obj(target.get("skeletons", {}), "target.skeletons")
        props = _obj(target.get("prop_offsets", {}), "target.prop_offsets")
        capabilities = manifest.get("required_capabilities", [])
        _require(isinstance(capabilities, list) and all(isinstance(x, str) for x in capabilities),
                 "required_capabilities", "expected a list of capability names")
    except ValueError as exc:
        issue("rig.target", exc)
        return result
    result.update(has_skeleton="skeletons" in target, has_prop_offsets="prop_offsets" in target)
    if result["has_skeleton"] or result["has_prop_offsets"]:
        if "option_groups" not in manifest or "component_rules" not in manifest:
            issue("rig.project", "manifest: BEM 1.6 requires a composable project")
        if "composable-options" not in capabilities:
            issue("rig.capability", "required_capabilities: missing composable-options")
    if result["has_skeleton"] and SKELETON not in capabilities:
        issue("rig.capability", "required_capabilities: missing skeleton-v1")
    if not result["has_skeleton"] and (SKELETON in capabilities or ANIMATION in capabilities):
        issue("rig.capability", "target.skeletons: required by declared skeleton capabilities")
    if result["has_prop_offsets"]:
        if not props:
            issue("rig.prop", "target.prop_offsets: expected at least one resource")
        if PROP not in capabilities:
            issue("rig.capability", "required_capabilities: missing prop-offsets-v1")
    elif PROP in capabilities and not result["has_skeleton"]:
        issue("rig.capability", "target.prop_offsets: missing data for prop-offsets-v1")
    for rid in props.keys() - index.keys():
        issue("rig.prop", f"target.prop_offsets.{rid}: unknown target resource")
    for rid in skeletons.keys() - index.keys():
        issue("rig.skeleton", f"target.skeletons.{rid}: unknown target resource")
    targets = {}
    for rid, ids in index.items():
        summary = dict(skinned_components=ids, palettes={}, prop_offsets=[])
        resources[rid] = summary
        loc = "target.skeletons." + rid
        if result["has_skeleton"] and bool(ids) != (rid in skeletons):
            issue("rig.skeleton", loc + ": skeletons must cover exactly the skinned resources")
        if rid in skeletons:
            try:
                targets[rid] = _read_skeleton(skeletons[rid], loc, read_payload, summary)
                if ANIMATION not in capabilities and set(summary["drivers"]) - {"identity"}:
                    issue("rig.capability", loc + ": missing " + ANIMATION)
            except ValueError as exc:
                issue("rig.skeleton", exc)
        if rid in props:
            try:
                _selectors(props[rid], "target.prop_offsets." + rid)
                summary["prop_offsets"] = copy.deepcopy(props[rid])
            except ValueError as exc:
                issue("rig.prop", exc)
    for i, c in enumerate(target["components"]):
        loc = f"target.components[{i}]"
        applicable = [rid for rid, ids in index.items() if i in ids] if result["has_skeleton"] else []
        if not applicable:
            if "bone_paths" in c or "bind_space" in c:
                issue("rig.palette", loc + ": palettes require a skinned component and skeletons")
            continue
        for field in ("bone_paths", "bind_space"):
            if not isinstance(c.get(field), dict) or set(c[field]) != set(applicable):
                issue("rig.palette", f"{loc}.{field}: expected resource keys {applicable}")
        for rid in applicable:
            if not all(isinstance(c.get(k), dict) and rid in c[k] for k in ("bone_paths", "bind_space")):
                continue
            summary = resources[rid]["palettes"][str(i)] = {}
            try:
                _read_palette(c, rid, targets.get(rid), read_payload, summary)
                if summary["count"] > 256:
                    issue("rig.palette_size", f"{loc}.bone_paths.{rid}: strict native import limits the "
                          "palette to 256 entries, check the skin index width", "warning")
            except ValueError as exc:
                issue("rig.palette", exc)
    if props and not result["has_skeleton"]:
        skinned = {i for ids in index.values() for i in ids}
        rules = manifest.get("component_rules")
        for rule in rules if isinstance(rules, list) else ():
            if (isinstance(rule, dict) and type(rule.get("target")) is int and rule["target"] in skinned and
                    isinstance(rule.get("candidates"), list) and
                    any(isinstance(op, dict) and op.get("operation") == "replace"
                        for op in rule["candidates"])):
                issue("rig.prop_only_replace", f"target.components[{rule['target']}]: this runtime may require "
                      "a package palette for skinned replace even with prop_offsets alone", "warning")
    return result


class _Draft:
    def __init__(self, manifest, read):
        self.data = dict(manifest)
        self.target = self.data["target"] = copy.deepcopy(_obj(manifest.get("target"), "target"))
        self.index = _resources(self.target)
        self.read = read
        self.pending, self.changes, self.warnings = [], [], []

    def put(self, obj, key, value, loc):
        if key not in obj or obj[key] != value:
            obj[key] = value
            self.changes.append(loc + "." + key)

    def payload(self, obj, key, raw, loc):
        old = obj.get(key)
        if type(old) is int and old >= 0 and self.read(old) == raw:
            return
        self.put(obj, key, _Pending(raw), loc)
        self.pending.append((obj, key))

    def skeleton(self, rid, patch):
        loc = "target.skeletons." + rid
        _require(self.index[rid], loc, "resource has no skinned component")
        table = _obj(self.target.setdefault("skeletons", {}), "target.skeletons")
        skeleton = table[rid] = copy.deepcopy(_obj(table.get(rid, {}), loc))
        if "nodes" in skeleton:
            _require(skeleton.get("coordinate_system") == COORDS, loc, "unknown existing coordinate system")
            rest = _obj(skeleton.get("rest_poses"), loc + ".rest_poses")
            _require(rest.get("encoding") == POSE_ENCODING, loc + ".rest_poses", "unknown pose encoding")
        nodes = copy.deepcopy(patch.get("nodes", skeleton.get("nodes")))
        _require(isinstance(nodes, list) and nodes, loc, "provide the full ordered nodes for a new skeleton")
        drivers = _obj(patch.get("drivers", {}), loc + ".drivers")
        for i, node in enumerate(nodes):
            _obj(node, f"{loc}.nodes[{i}]")
            path = _path(node.get("path"), f"{loc}.nodes[{i}].path")
            if path in drivers:
                node["driver"] = copy.deepcopy(drivers[path])
        position = source_position = None
        root = nodes[0]
        if "root_translation" in patch:
            at = loc + ".root_translation"
            move = _obj(patch["root_translation"], at, fields={"path", "position"})
            _require(move["path"] == root["path"], at, f"expected this resource's root {root['path']}")
            position = rig_math.vector(move["position"], 3, at + ".position")
            if "root_offset" in self.data or "visual_root_offset" in self.data:
                self.warnings.append(f"{loc}: the input had a legacy visual translation. Check for double offsets.")
        paths = _nodes(nodes, loc + ".nodes")
        _require(drivers.keys() <= paths["target"].keys(), loc + ".drivers", "unknown target path")
        self.put(skeleton, "coordinate_system", COORDS, loc)
        self.put(skeleton, "root_path", nodes[0]["path"], loc)
        pose_loc = loc + ".rest_poses"
        poses = _obj(skeleton.setdefault("rest_poses", {}), pose_loc)
        self.put(poses, "encoding", POSE_ENCODING, pose_loc)
        previous = _nodes(skeleton["nodes"], loc + ".nodes") if "nodes" in skeleton else {
            "source": {}, "target": {}}
        reparented = {p for p, n in paths["target"].items() if p in previous["target"] and
                      previous["target"][p]["parent"] != n["parent"]}
        changed = set(reparented)
        for side in SIDES:
            at = loc + "." + side + "_rest"
            edits = _obj(patch.get(side + "_rest", {}), at)
            old, new = previous[side], paths[side]
            _require(edits.keys() <= new.keys(), at, f"unknown {side} paths {list(edits.keys() - new.keys())}")
            if side == "target":
                _require(reparented <= edits.keys(), at, "supply local TRS in each changed parent frame")
            moving = side == "target" and position is not None
            if not moving and not edits and list(old) == list(new) and side + "_payload" in poses:
                continue
            saved = _read_rest(poses, side, old, self.read, pose_loc) if old else {}
            rows = bytearray()
            for path in new:
                if path in edits:
                    trs = rig_math.vector(edits[path], 10, f"{at}.{path}")
                else:
                    _require(path in saved, at, f"missing exact local TRS for {path}")
                    trs = list(saved[path])
                if side == "source" and path == root["source_path"]:
                    source_position = _position(trs)
                if moving and path == root["path"]:
                    xyz = _position(position)
                    old_xyz = saved[path][:3] if path in saved else source_position
                    moved = xyz != old_xyz or xyz != _position(trs)
                    # Reapplying a complete node table must not undo the driver enabled on the first run.
                    prior = old.get(path, {}).get("driver", {}).get("mode")
                    retain = prior == "retarget_source" and path not in drivers
                    if (moved or retain) and root["source_path"] == path and root["driver"]["mode"] == "identity":
                        _require(path not in drivers, at, "native root identity cannot apply a translation")
                        root["driver"] = {"mode": "retarget_source"}
                        if prior != "retarget_source":
                            self.warnings.append(f"{loc}: enabled retarget_source on the native root to apply its target TRS.")
                    trs[:3] = position
                row = TRS.pack(*trs)
                if side == "target" and (path not in saved or row != TRS.pack(*saved[path])):
                    changed.add(path)
                rows.extend(row)
            self.put(poses, side + "_count", len(new), pose_loc)
            self.payload(poses, side + "_payload", bytes(rows), pose_loc)
        self.put(skeleton, "nodes", nodes, loc)
        # A rest change also moves all descendants. Do not invent a renderer transform.
        for n in nodes:
            if n["parent"] in changed:
                changed.add(n["path"])
        return changed

    def palette(self, rid, cid, patch):
        loc = f"target.components[{cid}]"
        _obj(patch, loc, allowed={"bone_paths", "bindposes", "bone_world", "renderer_world"})
        component = self.target["components"][cid]
        palettes = _obj(component.setdefault("bone_paths", {}), loc + ".bone_paths")
        spaces = _obj(component.setdefault("bind_space", {}), loc + ".bind_space")
        paths = _palette_paths(patch.get("bone_paths", palettes.get(rid)), loc + ".bone_paths." + rid)
        if "bindposes" in patch:
            _require("bone_world" not in patch and "renderer_world" not in patch, loc,
                     "supply either bindposes or measured rest transforms")
            matrices = rig_math.matrix_batch(patch["bindposes"], loc + ".bindposes", paths)
        else:
            _require("bone_world" in patch and "renderer_world" in patch, loc,
                     "need bindposes or both bone_world and renderer_world in the same rest frame")
            matrices = rig_math.make_bindposes(paths, patch["bone_world"], patch["renderer_world"])
        raw = b"".join(MATRIX.pack(*(x for col in zip(*m) for x in rig_math.vector(col, 4, loc)))
                       for m in matrices)
        if rid in palettes and paths != palettes[rid]:
            self.warnings.append(f"{loc}.bone_paths.{rid}: verify the skin indices against the new order. "
                                 "Vertex streams were not changed.")
        self.put(palettes, rid, list(paths), loc + ".bone_paths")
        at = loc + ".bind_space." + rid
        binding = spaces[rid] = copy.deepcopy(_obj(spaces.get(rid, {}), at))
        for k, v in (("mode", "package"), ("encoding", BIND_ENCODING), ("count", len(paths))):
            self.put(binding, k, v, at)
        self.payload(binding, "poses", raw, at)

    def offsets(self, rid, edits):
        loc = "target.prop_offsets." + rid
        offsets = _obj(self.target.setdefault("prop_offsets", {}), "target.prop_offsets")
        entries = offsets[rid] = copy.deepcopy(offsets.get(rid, []))
        _require(isinstance(entries, list), loc, "expected a list of prop rules")
        existing = _selectors(entries, loc) if entries else {}
        incoming = _selectors(edits, loc)
        for key, i in incoming.items():
            entry = copy.deepcopy(edits[i])
            _obj(entry, f"{loc}[{i}]", allowed={"anchor_path", "prop_name", "translation", "rotation"})
            if key in existing:
                at = existing[key]
                for field, value in entry.items():
                    self.put(entries[at], field, value, f"{loc}[{at}]")
            else:
                self.changes.append(f"{loc}[{len(entries)}]")
                entries.append(entry)

    def resource(self, rid, patch):
        loc = "rig.resources." + str(rid)
        _require(rid in self.index, loc, "unknown resource, use the exact ID from target")
        skeleton_fields = {"nodes", "drivers", "source_rest", "target_rest", "root_translation"}
        _obj(patch, loc, allowed=skeleton_fields | {"palettes", "prop_offsets"})
        changed = self.skeleton(rid, patch) if skeleton_fields.intersection(patch) else set()
        palettes = _obj(patch.get("palettes", {}), loc + ".palettes")
        ids = {str(i): i for i in self.index[rid]}
        for key, entry in palettes.items():
            _require(key in ids, f"{loc}.palettes.{key}", "expected a skinned component ID in this resource")
            self.palette(rid, ids[key], entry)
        if "prop_offsets" in patch:
            self.offsets(rid, patch["prop_offsets"])
        if changed:
            affected = [cid for key, cid in ids.items() if key not in palettes and
                        changed.intersection(self.target["components"][cid].get("bone_paths", {}).get(rid, []))]
            if affected:
                self.warnings.append(f"{loc}: target rest changed. Bindposes retained for components {affected}. "
                                     "Check the intended displacement in each renderer's frame.")

    def capabilities(self):
        caps = self.data.get("required_capabilities", [])
        _require(isinstance(caps, list), "required_capabilities", "expected a list")
        updated = list(caps)
        used = []
        if "skeletons" in self.target or "prop_offsets" in self.target:
            used.append("composable-options")
        if "skeletons" in self.target:
            used.append(SKELETON)
            skeletons = _obj(self.target["skeletons"], "target.skeletons")
            if any(n["driver"]["mode"] != "identity" for s in skeletons.values() for n in s["nodes"]):
                used.append(ANIMATION)
        if "prop_offsets" in self.target:
            used.append(PROP)
        updated.extend(c for c in used if c not in updated)
        if updated != caps:
            self.data["required_capabilities"] = updated
            self.changes.append("required_capabilities")


def apply_rig(manifest, fragment, read_payload, add_payload) -> dict:
    """Apply one rig fragment to an in-memory manifest. Existing payloads are immutable."""
    _obj(manifest, "manifest")
    _obj(fragment, "rig", fields={"resources"})
    resources = _obj(fragment["resources"], "rig.resources")
    _require(callable(read_payload) and callable(add_payload), "rig", "payload callbacks are required")
    draft = _Draft(manifest, read_payload)
    try:
        for rid, patch in resources.items():
            draft.resource(rid, patch)
        if resources:
            draft.capabilities()
        review = audit_rig(draft.data, read_payload)
        for issue in review["issues"]:
            message = f"{issue['path']}: {issue['message']}"
            if issue["severity"] == "error":
                raise ValueError(message)
            draft.warnings.append(message)
        for obj, key in draft.pending:
            payload = add_payload(obj[key].raw)
            _require(type(payload) is int and 0 <= payload <= 0xffffffff, "add_payload", "invalid payload id")
            obj[key] = payload
    except (IndexError, TypeError, AttributeError, struct.error) as exc:
        raise ValueError(f"rig: invalid manifest or fragment ({exc})") from exc
    if draft.changes:
        manifest.update(target=draft.target, required_capabilities=draft.data["required_capabilities"])
    return dict(changes=draft.changes, warnings=draft.warnings)


def _input(path, key=None):
    path = Path(path)
    if path.suffix.lower() not in (".npz", ".npy"):
        data = json.loads(path.read_text(encoding="utf-8-sig"))
        return data[key] if key and isinstance(data, dict) else data
    try:
        import numpy as np
    except ImportError as exc:
        raise ValueError("NumPy is needed for NPY/NPZ input only. JSON works without it.") from exc
    data = np.load(path, allow_pickle=False)
    if isinstance(data, np.ndarray):
        return data.tolist()
    with data:
        if key:
            return data[key].tolist()
        return {k: data[k].tolist() for k in ("bone_world", "renderer_world", "bindposes", "bone_paths")
                if k in data.files}


class _Parser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError(message)


def main(argv=None):
    parser = _Parser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    check = commands.add_parser("check-bindpose", help="measure rest closure in palette order")
    check.add_argument("input", help="JSON or NPZ containing bone_world, renderer_world and bindposes")
    check.add_argument("--tolerance", type=float, help="optional maximum absolute element error")
    fit = commands.add_parser("fit-attachment", help="fit held hand-in-prop transforms in metres")
    fit.add_argument("current", help="current (N,4,4) matrices as JSON or NPY")
    fit.add_argument("reference", help="reference (M,4,4) matrices as JSON or NPY")
    fit.add_argument("--base-local", help="measured unmodified prop local transform (4x4 or 10 TRS values)")
    fit.add_argument("--position-mm", type=float, help="optional held-pose cluster radius in millimetres")
    fit.add_argument("--angle-deg", type=float, help="optional held-pose cluster angle in degrees")
    fit.add_argument("--resource", help="target resource ID for the suggested patch")
    fit.add_argument("--anchor-path", help="exact relative parent path for the suggested patch")
    fit.add_argument("--prop-name", help="exact object name without (Clone)")
    try:
        args = parser.parse_args(argv)
        if args.command == "check-bindpose":
            result = check_bindpose(_input(args.input), args.tolerance)
        else:
            result = fit_attachment(_input(args.current, "current"), _input(args.reference, "reference"),
                                    base_local=_input(args.base_local, "base_local") if args.base_local else None,
                                    position_mm=args.position_mm, angle_deg=args.angle_deg)
            if any(v is not None for v in (args.resource, args.anchor_path, args.prop_name)):
                _require(args.resource and args.anchor_path and args.base_local, "fit-attachment",
                         "a patch requires --resource, --anchor-path and --base-local")
                entry = dict(anchor_path=args.anchor_path, **result["prop_offset"])
                if args.prop_name is not None:
                    entry["prop_name"] = args.prop_name
                _offset(entry, "prop_offsets[0]")
                result["patch"] = {"rig": {"resources": {args.resource: {"prop_offsets": [entry]}}}}
        print(json.dumps(result, ensure_ascii=False, allow_nan=False, indent=2))
        return 0 if result["ok"] else 1
    except (OSError, EOFError, ValueError, KeyError, TypeError, OverflowError, zipfile.BadZipFile) as exc:
        print(json.dumps({"ok": False, "error": str(exc)}, ensure_ascii=False))
        return 2


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    raise SystemExit(main())
