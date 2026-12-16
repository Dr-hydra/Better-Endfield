"""Build a reference-resolved native character metadata database.

Consumes NativeAssetReader output, never name-joins unrelated objects. Offline
storage layouts are retained separately from any verified runtime observation.
This database is source evidence, not an automatically approved Mod profile.
"""
import argparse
import json
import math
from pathlib import Path


FORMAT_BYTES = (4, 2, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4)


def serialized_layout(channels):
    streams, issues, seen = {}, [], set()
    if not channels: return {"channels": [], "streams": [], "issues": ["serialized channels unavailable"]}
    for channel in channels:
        attr, stream, offset, fmt, raw = (channel[k] for k in ("attribute", "stream", "offset", "format", "dimension_raw"))
        if attr in seen: issues.append(f"duplicate channel {attr}")
        seen.add(attr)
        if raw == 0: continue
        dim = raw & 15
        if not 0 <= attr < 14 or not 0 <= stream < 4 or offset < 0 or not 0 <= fmt < len(FORMAT_BYTES) or not 1 <= dim <= 4:
            issues.append(f"unknown serialized channel {attr}: {channel}"); continue
        if raw != dim: issues.append(f"channel {attr} has HG flags 0x{raw & 240:02x}; runtime meaning needs observation")
        streams.setdefault(stream, []).append((offset, offset + dim * FORMAT_BYTES[fmt], attr))
    result = []
    for stream, ranges in sorted(streams.items()):
        end = 0
        for start, stop, attr in sorted(ranges):
            if start < end: issues.append(f"stream {stream} overlapping channel {attr}")
            if start > end: issues.append(f"stream {stream} has padding/gap before channel {attr}")
            end = max(end, stop)
        result.append({"stream": stream, "minimum_stride": end,
                       "aligned_storage_stride": (end + 3) // 4 * 4})
    return {"channels": channels, "streams": result, "issues": issues,
            "runtime_equivalence_verified": False}


class Graph:
    def __init__(self, raw):
        if raw.get("schema") != 1: raise ValueError("unsupported raw graph schema")
        self.objects = {}
        self.transforms = {}
        self.mesh_filters = {}
        for obj in raw["objects"]:
            if obj["id"] in self.objects: raise ValueError(f"duplicate serialized identity: {obj['id']}")
            self.objects[obj["id"]] = obj
            if obj["type"] == "Transform":
                go = obj["game_object"].get("id")
                if go in self.transforms: raise ValueError("multiple transforms for one GameObject")
                self.transforms[go] = obj
            elif obj["type"] == "MeshFilter":
                self.mesh_filters.setdefault(obj["game_object"].get("id"), []).append(obj)

    def get(self, pointer, expected=None, nullable=False):
        key = pointer.get("id") if pointer else None
        if key is None:
            if pointer and pointer.get("path_id", "0") != "0": raise ValueError("unresolved external file identity")
            if nullable: return None
            raise ValueError("required reference is null")
        result = self.objects.get(key)
        if result is None: raise ValueError(f"unresolved {expected or 'object'} reference: {key}")
        if expected and result["type"] != expected: raise ValueError(f"reference type mismatch: {key}")
        return result

    def path(self, transform):
        names, ids, seen = [], [], set()
        while transform is not None:
            if transform["id"] in seen or len(seen) >= 256: raise ValueError("transform hierarchy cycle/depth limit")
            seen.add(transform["id"]); ids.append(transform["id"])
            go = self.get(transform["game_object"], "GameObject")
            names.append(go["name"])
            transform = self.get(transform["parent"], "Transform", nullable=True)
        return {"names": list(reversed(names)), "ids": list(reversed(ids)), "path": "/".join(reversed(names))}


SKELETON_COLLIDER_PREFIXES = ("Magica Capsule Collider", "Magica Plane Collider")


def extract_skeletons(graph, renderers):
    """Collect each resource root's complete source skeleton with local rest TRS.

    The skeleton is the transform subtree under the resource's ``Root`` child,
    excluding editor/runtime collider helper transforms. Paths are relative to
    the resource root; parent is the preceding node index or -1 for the root.
    """
    by_id = {transform["id"]: transform for transform in graph.transforms.values()}
    children = {}
    for transform in by_id.values():
        parent = transform.get("parent")
        if parent and parent.get("resolved") and parent.get("id") in by_id:
            children.setdefault(parent["id"], []).append(transform["id"])
    name_cache = {}

    def name(tid):
        if tid not in name_cache:
            name_cache[tid] = graph.objects[by_id[tid]["game_object"]["id"]]["name"]
        return name_cache[tid]

    roots = {}
    for row in renderers:
        if row.get("transform_ids") and row.get("resource_root"):
            roots.setdefault(row["resource_root"], set()).add(row["transform_ids"][0])
    skeletons = {}
    for root, transform_ids in sorted(roots.items()):
        if len(transform_ids) != 1:
            continue
        root_id = next(iter(transform_ids))
        candidate = [child for child in children.get(root_id, []) if name(child) == "Root"]
        if len(candidate) != 1:
            continue
        nodes = []

        def visit(tid, parent_index, depth, prefix):
            if depth > 256:
                raise ValueError("skeleton hierarchy depth limit")
            transform = by_id[tid]
            node_name = name(tid)
            if node_name.startswith(SKELETON_COLLIDER_PREFIXES):
                return
            path = prefix + "/" + node_name if prefix else node_name
            position = transform.get("position") or {}
            rotation = transform.get("rotation") or {}
            scale = transform.get("scale") or {}
            rest = [float(position.get(key, 0.0)) for key in ("X", "Y", "Z")] + \
                   [float(rotation.get(key, 0.0)) for key in ("X", "Y", "Z", "W")] + \
                   [float(scale.get(key, 1.0)) for key in ("X", "Y", "Z")]
            if not all(math.isfinite(value) for value in rest):
                raise ValueError(f"non-finite skeleton rest pose: {path}")
            index = len(nodes)
            nodes.append({"path": path, "parent": parent_index, "rest": rest})
            for child in sorted(children.get(tid, []), key=name):
                visit(child, index, depth + 1, path)

        visit(candidate[0], -1, 1, "")
        skeletons[root] = {
            "root": "Root",
            "coordinate_system": "unity-y-up-left-handed",
            "nodes": nodes,
        }
    return skeletons


def parse(raw, observations=None):
    graph = Graph(raw)
    meshes = {}
    for obj in graph.objects.values():
        if obj["type"] != "Mesh": continue
        errors = []
        subs = obj.get("submeshes", [])
        if not subs or any(s["topology"] != "Triangles" or s["index_count"] <= 0 or s["index_count"] % 3 for s in subs):
            errors.append("unsupported/empty submesh topology")
        poses = obj.get("bindposes", [])
        if any(len(m) != 16 or any(not math.isfinite(x) for x in m) or not any(m) for m in poses):
            errors.append("invalid bindpose matrix array")
        meshes[obj["id"]] = {"id": obj["id"], "name": obj["name"], "vertex_count": obj["vertex_count"],
                              "asset_paths": obj.get("asset_paths", []),
                              "original_index_count": sum(s["index_count"] for s in subs), "submeshes": subs,
                              "bindposes": poses, "bone_name_hashes": obj.get("bone_name_hashes"),
                              "serialized_layout": serialized_layout(obj.get("serialized_channels", [])),
                              "errors": errors + ([obj["layout_error"]] if obj.get("layout_error") else [])}
    renderers = []
    for obj in graph.objects.values():
        if obj["type"] not in ("SkinnedMeshRenderer", "MeshRenderer"): continue
        skinned = obj["type"] == "SkinnedMeshRenderer"
        result = {"id": obj["id"], "name": None, "path": None, "resource_root": None,
                  "renderer_kind": "skinned" if skinned else "static",
                  "bones": [], "materials": [], "errors": [], "warnings": [], "runtime_layout": None}
        renderers.append(result)
        try:
            go = graph.get(obj["game_object"], "GameObject")
            result["name"] = go["name"]
            transform = graph.transforms.get(go["id"])
            if transform is None: raise ValueError("renderer transform missing")
            path = graph.path(transform)
            root_transform = graph.objects[path['ids'][0]]
            root_object = graph.get(root_transform['game_object'], 'GameObject')
            result.update(path=path["path"], transform_ids=path["ids"], resource_root=path["names"][0],
                          resource_asset_paths=root_object.get('asset_paths', []),
                          transform={k: transform[k] for k in ("position", "rotation", "scale")})
            if skinned:
                mesh_ref = obj["mesh"]
            else:
                filters = graph.mesh_filters.get(go["id"], [])
                if len(filters) != 1: raise ValueError("static renderer requires exactly one MeshFilter on its GameObject")
                result["mesh_filter_id"] = filters[0]["id"]
                mesh_ref = filters[0]["mesh"]
                additional = obj.get("additional_vertex_streams")
                result["additional_vertex_streams"] = additional
                if additional and (additional.get("id") or additional.get("path_id", "0") != "0"):
                    raise ValueError("static additional vertex streams are not supported")
            mesh = graph.get(mesh_ref, "Mesh")
            result["mesh_id"] = mesh["id"]
            result["mesh_name"] = mesh["name"]
            result["original_index_count"] = meshes[mesh["id"]]["original_index_count"]
            result["errors"].extend(meshes[mesh["id"]]["errors"])
            result["root_bone"] = obj.get("root_bone")
            for index, ref in enumerate(obj.get("bones", []) if skinned else []):
                try:
                    bone = graph.get(ref, "Transform")
                    bone_go = graph.get(bone["game_object"], "GameObject")
                    bp = graph.path(bone)
                    result["bones"].append({"index": index, "id": bone["id"], "name": bone_go["name"], "path": bp["path"]})
                except ValueError as exc:
                    result["bones"].append({"index": index, "id": ref.get("id"), "name": None})
                    result["errors"].append(f"bone {index}: {exc}")
            if skinned and not meshes[mesh["id"]]["bindposes"]:
                result["errors"].append("invalid bindpose matrix array")
            if skinned and len(result["bones"]) != len(meshes[mesh["id"]]["bindposes"]):
                result["errors"].append("bones/bindposes count mismatch")
            for slot, ref in enumerate(obj["materials"]):
                material_row = {"slot": slot, "id": ref.get("id"), "textures": []}
                result["materials"].append(material_row)
                try:
                    material = graph.get(ref, "Material")
                    material_row.update(name=material["name"], shader=material["shader"], keywords=material.get("keywords"),
                                        floats=material.get("floats"), ints=material.get("ints"), colors=material.get("colors"))
                    shader = graph.objects.get(material["shader"].get("id"))
                    material_row["shader"] = {**material["shader"], "name": (shader.get("name") or None) if shader else None,
                                              "asset_paths": shader.get("asset_paths", []) if shader else [], "code_parsed": False}
                    # Shader code is intentionally not parsed in this metadata tool.
                    for prop in material["textures"]:
                        texture_row = {"property": prop["property"], "id": prop["texture"].get("id"),
                                       "name": None, "scale": prop["scale"], "offset": prop["offset"], "metadata": None}
                        material_row["textures"].append(texture_row)
                        try:
                            tex = graph.get(prop["texture"], "Texture2D", nullable=True)
                            if tex:
                                texture_row.update(name=tex["name"], metadata={k: tex.get(k) for k in
                                                   ("width", "height", "format", "mips", "sampler")})
                        except ValueError as exc:
                            texture_row["error"] = str(exc)
                            result["errors"].append(f"material {slot}/{prop['property']}: {exc}")
                except ValueError as exc: result["errors"].append(f"material {slot}: {exc}")
            result["warnings"].append("offline layout only; full runtime vertex declaration needs observation")
        except ValueError as exc:
            result["errors"].append(str(exc))
        result["offline_references_complete"] = not result["errors"]
        result["conversion_ready"] = False
    result = {"schema": 1, "kind": "native_character_metadata", "source": {k: raw.get(k) for k in
              ("source", "backend", "backend_patch", "input_directory", "snapshot", "files", "backend_errors")},
              "meshes": meshes, "renderers": renderers, "runtime_verified": False}
    if observations: apply_observations(result, observations)
    result["resources"] = {root: [r["id"] for r in renderers if r["resource_root"] == root]
                           for root in sorted({r["resource_root"] for r in renderers if r["resource_root"]})}
    # A loaded prefab may intentionally contain no supported renderer (for
    # example an effect holder). Distinguish that from a missing asset bundle.
    for obj in graph.objects.values():
        if obj['type'] == 'GameObject' and any(p.lower().endswith('.prefab') for p in obj.get('asset_paths', [])):
            result['resources'].setdefault(obj['name'], [])
    result['empty_resources'] = sorted(root for root, ids in result['resources'].items() if not ids)
    snapshot = raw.get("snapshot") or {}
    expected = {Path(a["path"]).stem for a in snapshot.get("assets", [])}
    result["missing_resources"] = sorted(expected - set(result["resources"]))
    result["summary"] = {"meshes": len(meshes), "renderers": len(renderers),
                         "offline_complete": sum(r["offline_references_complete"] for r in renderers),
                         "runtime_layout_observed": sum(r["runtime_layout"] is not None for r in renderers)}
    skeletons = extract_skeletons(graph, renderers)
    if skeletons:
        result["skeletons"] = skeletons
    return result


def apply_observations(database, observations):
    if observations.get("schema") != 1 or not observations.get("evidence"):
        raise ValueError("runtime observations require schema=1 and evidence")
    snapshot = database["source"].get("snapshot")
    if snapshot and (observations.get("perforce_cl") != snapshot.get("perforce_cl") or
                     observations.get("manifest_version") != snapshot.get("manifest_version")):
        raise ValueError("runtime observations refer to a different/missing game snapshot")
    seen = set()
    for observation in observations["renderers"]:
        key = observation["id"]
        if key in seen: raise ValueError("duplicate runtime renderer observation")
        seen.add(key)
        matches = [r for r in database["renderers"] if r["id"] == key]
        if len(matches) != 1: raise ValueError("runtime observation identity is absent/ambiguous")
        row = matches[0]
        for field in ("resource_root", "path", "mesh_name", "original_index_count"):
            if observation[field] != row.get(field): raise ValueError(f"stale runtime observation: {field}")
        attributes, strides = observation["attributes"], observation["strides"]
        if (len(strides) != 3 if row.get("renderer_kind", "skinned") == "skinned" else not 1 <= len(strides) <= 3) or any(type(s) is not int or not 0 < s <= 64 for s in strides):
            raise ValueError("invalid runtime strides")
        if not attributes or [a[0] for a in attributes] != sorted({a[0] for a in attributes}):
            raise ValueError("runtime attributes must be unique and sorted")
        actual = [0] * len(strides)
        for attr, fmt, dim, stream in attributes:
            if not 0 <= attr < 14 or not 0 <= fmt < len(FORMAT_BYTES) or not 1 <= dim <= 4 or not 0 <= stream < len(strides):
                raise ValueError("invalid runtime vertex descriptor")
            if row.get("renderer_kind") == "static" and attr in (12, 13):
                raise ValueError("static runtime descriptor contains skin attributes")
            actual[stream] += FORMAT_BYTES[fmt] * dim
        if actual != strides: raise ValueError("runtime descriptor/stride mismatch")
        row["runtime_layout"] = {"attributes": attributes, "strides": strides, "evidence": observations["evidence"]}
        # Layout observations do not establish Mod bone/material semantics.
        row["warnings"] = [w for w in row["warnings"] if not w.startswith("offline layout only")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("graph", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--observations", type=Path)
    args = parser.parse_args()
    raw = json.loads(args.graph.read_text(encoding="utf-8-sig"))
    observations = json.loads(args.observations.read_text(encoding="utf-8-sig")) if args.observations else None
    result = parse(raw, observations)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    tmp = args.output.with_suffix(args.output.suffix + ".tmp")
    tmp.write_text(json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False), encoding="utf-8")
    tmp.replace(args.output)
    print(json.dumps(result["summary"], ensure_ascii=False))
    return 0 if result["renderers"] and not result["missing_resources"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
