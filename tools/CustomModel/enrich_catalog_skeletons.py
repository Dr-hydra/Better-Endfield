#!/usr/bin/env python3
"""Write BEM 1.6 skeleton sidecars next to (but separate from) character catalogs.

Catalogs hold runtime-observed component data and are never modified here.
Skeleton hierarchy / rest poses and bind-space payloads are stored in
``catalog/skeletons/<character_id>.json``. Offline/runtime differences in
existing component fields are reported as data for follow-up runtime probing,
not treated as catalog corrections.
"""
import argparse
import base64
import copy
import json
import math
import struct
from pathlib import Path

from import_runtime_catalog import compact_skeleton
from prepare_native_profile import bone_name_aliases, paired_resource
from runtime_native_probe import read, write


def lod0_rows(rows, resource, label):
    matches = [row for row in rows if row.get("resource_root") == resource
               and "/lod0/" in (row.get("path") or "")
               and row.get("mesh_name") == label]
    if len(matches) != 1:
        raise ValueError(f"native renderer identity ambiguous for {resource}/{label}: {len(matches)}")
    return matches[0]


def offline_attributes(mesh):
    layout = mesh.get("serialized_layout") or {}
    attributes, offsets = [], {}
    for channel in layout.get("channels") or []:
        raw = channel.get("dimension_raw") or 0
        if raw == 0:
            continue
        stream = channel["stream"]
        offsets.setdefault(stream, []).append((channel["offset"], channel))
        attributes.append([channel["attribute"], channel["format"], raw & 15, stream])
    for entries in offsets.values():
        end = 0
        for start, channel in sorted(entries, key=lambda item: item[0]):
            if start != end:
                return None, None
            size = (4, 2, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4)[channel["format"]]
            end = start + (channel["dimension_raw"] & 15) * size
    strides = [stream["aligned_storage_stride"] for stream in layout.get("streams") or []]
    return sorted(attributes), strides


def bind_space_for_component(database, rows, meshes, world, ui, component, skeletons):
    label = component["mesh_name"]
    palette = component["bone_names"]
    alias_map = {item["index"]: item["name"] for item in component.get("bone_name_aliases") or []
                 if item.get("resource") == "world"}
    result = {}
    for resource in (world, ui):
        row = lod0_rows(rows, resource, label)
        skeleton = skeletons[resource]
        path_index = {node["path"]: index for index, node in enumerate(skeleton["nodes"])}
        mesh = meshes[row["mesh_id"]]
        bones, poses = row["bones"], mesh.get("bindposes") or []
        if len(bones) != len(poses):
            raise ValueError(f"palette/bindpose count differs for {resource}/{label}")
        if len(bones) != len(palette):
            raise ValueError(f"palette size differs from offline bones for {resource}/{label}")
        expected = [alias_map.get(index, name) if resource == world else name
                    for index, name in enumerate(palette)]
        offline_names = [bone["name"] for bone in bones]
        if offline_names == expected:
            order = list(range(len(palette)))
        else:
            by_name = {}
            for index, name in enumerate(offline_names):
                by_name.setdefault(name, []).append(index)
            order = []
            for wanted in expected:
                candidates = by_name.get(wanted) or []
                if len(candidates) != 1:
                    raise ValueError(f"missing or ambiguous palette bone in offline data for {resource}/{label}: {wanted}")
                order.append(candidates[0])
        bone_nodes, raw = [], bytearray()
        for index in order:
            bone, matrix = bones[index], poses[index]
            path = bone.get("path") or ""
            prefix = resource + "/"
            relative = path[len(prefix):] if path.startswith(prefix) else ""
            node_index = path_index.get(relative)
            if node_index is None:
                raise ValueError(f"skeleton is missing palette bone {path}")
            if len(matrix) != 16 or not all(math.isfinite(float(value)) for value in matrix):
                raise ValueError(f"invalid bindpose matrix for {path}")
            # AnimeStudio stores row-major; Unity/BEM package bindposes are column-major.
            column_major = [matrix[row_index * 4 + column]
                            for column in range(4) for row_index in range(4)]
            raw.extend(struct.pack("<16f", *[float(value) for value in column_major]))
            bone_nodes.append(node_index)
        result[resource] = {
            "bone_nodes": bone_nodes,
            "bindposes": {
                "encoding": "matrix4x4-f32-colmajor",
                "count": len(bone_nodes),
                "data": base64.b64encode(bytes(raw)).decode("ascii"),
            },
        }
    return result


def component_differences(character, key, component, w, u, mesh, aliases):
    label = component["mesh_name"]
    differences = []

    def record(field, runtime, offline):
        differences.append(dict(character_id=character, component_id=key,
                                mesh_name=label, field=field,
                                runtime=runtime, offline=offline))

    if component.get("vertex_count") != mesh.get("vertex_count"):
        record("vertex_count", component.get("vertex_count"), mesh.get("vertex_count"))
    if component.get("submeshes") != mesh.get("submeshes"):
        record("submeshes", component.get("submeshes"), mesh.get("submeshes"))
    attributes, strides = offline_attributes(mesh)
    if attributes is not None and (component.get("attributes") != attributes
                                   or component.get("strides") != strides):
        record("vertex_layout",
               dict(attributes=component.get("attributes"), strides=component.get("strides")),
               dict(attributes=attributes, strides=strides))
    expected_order = [bone["name"] for bone in (u if aliases else w)["bones"]]
    if component["bone_names"] != expected_order:
        record("bone_order",
               component["bone_names"],
               [dict(index=index, runtime=name, offline=other)
                for index, (name, other) in enumerate(zip(component["bone_names"], expected_order))
                if name != other])
    return differences


def build_sidecar(catalog, database, manifest_version, game=None, revision=None):
    snapshot = database.get("source", {}).get("snapshot", {})
    if snapshot.get("manifest_version") != manifest_version:
        raise ValueError("offline snapshot differs from target manifest version")
    character = catalog["character_id"]
    world, ui = catalog["world_resource"], catalog["ui_resource"]
    if world != character + "_postmodel" or ui != character + "_uimodel":
        raise ValueError("catalog world/UI resource roots do not match character")
    skeletons = database.get("skeletons") or {}
    for resource in (world, ui):
        if not skeletons.get(resource, {}).get("nodes"):
            raise ValueError(f"offline database is missing skeleton for {resource}")
    rows, meshes = database["renderers"], database["meshes"]
    sidecar = dict(
        schema=1, kind="bem-character-skeleton", character_id=character,
        profile_id=catalog.get("profile_id"), platform=catalog.get("platform"),
        catalog_revision=catalog.get("revision"),
        revision=revision or catalog.get("revision"),
        game=copy.deepcopy(game if game is not None else catalog.get("game")),
        world_resource=world, ui_resource=ui,
        source_snapshot={**catalog.get("source_snapshot", {}),
                         "manifest_version": manifest_version},
        skeletons=compact_skeleton(database, {resource: skeletons[resource]
                                              for resource in (world, ui)}),
        components={})
    differences = []
    for key in sorted(catalog["components"], key=int):
        component = catalog["components"][key]
        label = component["mesh_name"]
        w = lod0_rows(rows, world, label)
        u = lod0_rows(rows, ui, label)
        mesh = meshes.get(w["mesh_id"])
        if mesh is None:
            raise ValueError(f"offline database is missing mesh for {label}")
        errors = paired_resource(w, u, meshes)
        aliases = []
        if errors == ["world/UI bone path/order differs"]:
            aliases = bone_name_aliases(w, u)
            if aliases:
                errors = []
        if errors:
            raise ValueError(f"component {key} ({label}) is not reusable: {'; '.join(errors)}")
        if (component.get("bone_name_aliases") or []) != aliases:
            raise ValueError(f"component {key} ({label}) bone aliases changed")
        expected_bones = {bone["name"] for bone in (u if aliases else w)["bones"]}
        if set(component["bone_names"]) != expected_bones:
            raise ValueError(f"component {key} ({label}) bone palette changed")
        if component.get("evidence", {}).get("mesh_id") != w["mesh_id"]:
            raise ValueError(f"component {key} ({label}) native Mesh identity changed")
        if component["original_index_count"] != w["original_index_count"]:
            raise ValueError(f"component {key} ({label}) index count changed")
        if component["materials"] != [material["name"] for material in w["materials"]]:
            raise ValueError(f"component {key} ({label}) material slots changed")
        if len(mesh.get("bindposes") or []) != len(w["bones"]):
            raise ValueError(f"component {key} ({label}) bindpose/bone count differs")
        differences.extend(component_differences(character, key, component, w, u, mesh, aliases))
        sidecar["components"][key] = dict(
            mesh_name=label,
            bind_space=bind_space_for_component(
                database, rows, meshes, world, ui, component, skeletons))
    return sidecar, differences


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--databases", type=Path, required=True,
                        help="directory containing <character>/database.json")
    parser.add_argument("--catalog", type=Path, required=True)
    parser.add_argument("--skeleton-dir", type=Path,
                        help="output directory for skeleton sidecars (default: <catalog>/skeletons)")
    parser.add_argument("--manifest-version", required=True)
    parser.add_argument("--game-baseline", help="e.g. windows-x64=1.7.2,android-arm64=1.7.2,hotfix=1")
    parser.add_argument("--revision", help="skeleton batch revision label")
    parser.add_argument("--differences", type=Path, help="write runtime/offline difference report JSON")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    skeleton_dir = args.skeleton_dir or (args.catalog / "skeletons")
    game = None
    if args.game_baseline:
        import bem_v1 as bem
        game = bem.parse_game_baseline(args.game_baseline)
        if isinstance(game.get("hotfix"), str) and game["hotfix"].isdigit():
            game["hotfix"] = int(game["hotfix"])
    catalogs = {}
    for path in sorted(args.catalog.glob("*.json")):
        catalog = read(path)
        if catalog.get("kind") == "bem-character-catalog":
            catalogs[catalog["character_id"]] = (path, catalog)
    databases = {}
    for path in sorted(args.databases.glob("*/database.json")):
        databases[path.parent.name] = path
    errors, pending, differences, summary = [], [], [], []
    for character in sorted(set(catalogs) | set(databases)):
        if character not in catalogs:
            errors.append(f"{character}: no catalog file")
            continue
        if character not in databases:
            errors.append(f"{character}: no offline database")
            continue
        path, catalog = catalogs[character]
        try:
            sidecar, delta = build_sidecar(catalog, read(databases[character]),
                                           args.manifest_version, game, args.revision)
            pending.append((character, sidecar))
            differences.extend(delta)
            summary.append(dict(character_id=character, profile_id=sidecar["profile_id"],
                components=len(sidecar["components"]),
                skeletons={resource: len(skeleton["names"])
                           for resource, skeleton in sidecar["skeletons"].items()}))
        except Exception as error:
            errors.append(f"{character}: {error}")
    if errors:
        for error in errors:
            print("ERROR " + error)
        print(json.dumps(dict(ok=0, failed=len(errors))))
        return 1
    if not args.dry_run:
        skeleton_dir.mkdir(parents=True, exist_ok=True)
        for character, sidecar in pending:
            write(skeleton_dir / (character + ".json"), sidecar)
    grouped = {}
    for item in differences:
        target = grouped.setdefault(item["character_id"], dict(
            character_id=item["character_id"], components={}))
        fields = target["components"].setdefault(item["component_id"], dict(
            mesh_name=item["mesh_name"], fields=[]))
        fields["fields"].append(item["field"])
    if args.differences is not None:
        report = dict(schema=1, kind="bem-catalog-offline-differences",
            manifest_version=args.manifest_version,
            game=game, characters_checked=len(pending),
            components_checked=sum(item["components"] for item in summary),
            differences=differences,
            probe_targets=[grouped[key] for key in sorted(grouped)])
        if not args.dry_run:
            write(args.differences, report)
    print(json.dumps(dict(ok=len(pending), failed=0, dry_run=args.dry_run,
        components=sum(item["components"] for item in summary),
        differences=len(differences),
        probe_targets=[item["character_id"] for item in sorted(grouped.values(), key=lambda x: x["character_id"])],
        characters=summary), ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
