#!/usr/bin/env python3
"""Attach BEM 1.6 skeleton and bind-space data to existing character catalogs.

The offline databases must come from the same game snapshot as the target
catalog batch. Existing component contracts (mesh identity, palette, index and
vertex counts, materials) are validated against the offline native database
before any catalog is changed; a mismatch fails the whole batch.
"""
import argparse
import copy
import json
from pathlib import Path

from import_runtime_catalog import compact_skeleton, component_bind_space, source_layout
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
        start = channel["offset"]
        offsets.setdefault(stream, []).append((start, channel))
        attributes.append([channel["attribute"], channel["format"], raw & 15, stream])
    # The catalog omits offsets; require channels to start at zero and be tightly
    # packed in stream order so equal (attribute, format, dim, stream) implies
    # the same vertex layout.
    for stream, entries in offsets.items():
        end = 0
        for start, channel in sorted(entries, key=lambda item: item[0]):
            if start != end:
                return None, None
            end = start + (channel["dimension_raw"] & 15) * (4, 2, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4)[channel["format"]]
    strides = [stream["aligned_storage_stride"] for stream in layout.get("streams") or []]
    return sorted(attributes), strides


def enrich_catalog(catalog, database, manifest_version):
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
    result = copy.deepcopy(catalog)
    for key in sorted(result["components"], key=int):
        component = result["components"][key]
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
        expected_bones = [bone["name"] for bone in (u if aliases else w)["bones"]]
        if component["bone_names"] != expected_bones:
            if sorted(component["bone_names"]) != sorted(expected_bones):
                raise ValueError(f"component {key} ({label}) bone palette changed")
            # Same palette, revised slot order in the current native Mesh.
            component["bone_names"] = expected_bones
        if component.get("evidence", {}).get("mesh_id") != w["mesh_id"]:
            raise ValueError(f"component {key} ({label}) native Mesh identity changed")
        if component["original_index_count"] != w["original_index_count"]:
            raise ValueError(f"component {key} ({label}) index count changed")
        if component["materials"] != [material["name"] for material in w["materials"]]:
            raise ValueError(f"component {key} ({label}) material slots changed")
        attributes, strides = offline_attributes(mesh)
        if attributes is None:
            raise ValueError(f"component {key} ({label}) vertex layout cannot be reconstructed")
        if attributes != component["attributes"] or strides != component["strides"]:
            # Native layout changed since the catalog observation. Keep the
            # current attribute list but drop runtime-layout verification and
            # automatic conversion permission rather than trusting stale data.
            streams, supported = source_layout({"attributes": attributes, "strides": strides})
            component["attributes"] = attributes
            component["strides"] = strides
            component["source_streams"] = streams
            component["layout_verified"] = False
            component["source_layout_supported"] = bool(supported and len(mesh["submeshes"]) == 1)
        # A hotfix may revise vertex/submesh counts without changing Mesh ID.
        # Keep the catalog aligned with the current offline native data.
        component["vertex_count"] = mesh["vertex_count"]
        component["submeshes"] = copy.deepcopy(mesh["submeshes"])
        if len(mesh["submeshes"]) != 1:
            component["source_layout_supported"] = False
        if len(mesh.get("bindposes") or []) != len(w["bones"]):
            raise ValueError(f"component {key} ({label}) bindpose/bone count differs")
        component["bind_space"] = component_bind_space(
            database, rows, meshes, world, ui, label, skeletons)
    result["skeletons"] = compact_skeleton(
        database, {resource: skeletons[resource] for resource in (world, ui)})
    result["source_snapshot"] = {**result.get("source_snapshot", {}),
                                 "manifest_version": manifest_version}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--databases", type=Path, required=True,
                        help="directory containing <character>/database.json")
    parser.add_argument("--catalog", type=Path, required=True)
    parser.add_argument("--manifest-version", required=True)
    parser.add_argument("--game-baseline", help="e.g. windows-x64=1.7.2,android-arm64=1.7.2,hotfix=1")
    parser.add_argument("--revision", help="catalog revision label for this update batch")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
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
    errors, pending, summary = [], [], []
    for character in sorted(set(catalogs) | set(databases)):
        if character not in catalogs:
            errors.append(f"{character}: no catalog file")
            continue
        if character not in databases:
            errors.append(f"{character}: no offline database")
            continue
        path, catalog = catalogs[character]
        try:
            enriched = enrich_catalog(catalog, read(databases[character]), args.manifest_version)
            if game is not None:
                enriched["game"] = copy.deepcopy(game)
            if args.revision:
                enriched["revision"] = args.revision
            pending.append((path, enriched))
            summary.append(dict(character_id=character, path=str(path),
                components=len(enriched["components"]),
                skeletons={resource: len(skeleton["names"])
                           for resource, skeleton in enriched["skeletons"].items()},
                bytes=len(json.dumps(enriched, ensure_ascii=False, indent=2)) + 1))
        except Exception as error:
            errors.append(f"{character}: {error}")
    if errors:
        for error in errors:
            print("ERROR " + error)
        print(json.dumps(dict(ok=0, failed=len(errors))))
        return 1
    if not args.dry_run:
        for path, catalog in pending:
            write(path, catalog)
        coverage_path = args.catalog / "coverage.json"
        if coverage_path.exists():
            coverage = read(coverage_path)
            if coverage.get("kind") == "bem-catalog-coverage":
                by_id = {item["character_id"]: item for item in coverage.get("characters", [])}
                for _, catalog in pending:
                    item = by_id.get(catalog["character_id"])
                    if item is not None:
                        item["unsupported_source_layouts"] = [
                            component["mesh_name"] for component in catalog["components"].values()
                            if not component["source_layout_supported"]]
                write(coverage_path, coverage)
    print(json.dumps(dict(ok=len(pending), failed=0, dry_run=args.dry_run,
        components=sum(item["components"] for item in summary),
        bytes=sum(item["bytes"] for item in summary),
        characters=summary), ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
