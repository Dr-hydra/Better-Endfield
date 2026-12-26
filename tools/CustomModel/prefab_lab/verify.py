"""Checks before publishing any candidate. No game or device acceptance implied."""
import struct
from .archive import local, require, split_id
from parse_native_models import parse
from .skeleton import source_transforms


def verify_bytes(assembly, opened):
    """Compare bytes from the reopened UnityFS to the BEM streams and image payloads."""
    for change in assembly.operations:
        if change["operation"] != "replace":
            continue
        renderer = opened.objects[split_id(change["renderer"])[1]].read_typetree()
        result = opened.objects[renderer["m_Mesh"]["m_PathID"]].read_typetree()
        mesh = assembly.manifest["meshes"][change["mesh"]]
        require(bytes(result["m_IndexBuffer"]) == assembly.payloads[mesh["indices"]], "Index writeback")
        vertices = result["m_VertexData"]["m_DataSize"]
        offset = 0
        for stream in mesh["streams"]:
            offset = (offset + 15) & ~15
            raw = assembly.payloads[stream["payload"]]
            require(vertices[offset:offset+len(raw)] == raw, "Vertex stream writeback")
            offset += len(raw)
        require(offset == len(vertices), "Unexpected trailing vertex bytes")
        require(len(result["m_Shapes"]["channels"]) == change["source_shapes"], "Blend shapes lost")
    for (index, _), pointer in assembly.textures.items():
        desc = assembly.manifest["textures"][index]
        tex = opened.objects[pointer["m_PathID"]].read_typetree()
        require(tex["image data"] == assembly.payloads[desc["payload"]]
                and tex["m_TextureFormat"] == desc["format"] and not tex["m_StreamData"]["size"],
                "Texture payload/format differs")
    directory = opened.objects[assembly.prefab.container.path_id].read_typetree()
    for _, entry in directory["m_Container"] + directory["m_HashContainer"]:
        if entry["asset"] == assembly.prefab.asset["asset"]:
            start = entry["preloadIndex"]
            references = directory["m_PreloadTable"][start:start+entry["preloadSize"]]
            local_ids = {p["m_PathID"] for p in references if not p["m_FileID"]}
            require(local_ids.issuperset(assembly.prefab.added), "Missing newly created preload")
            require(all(p in references for p in assembly.prefab.imports.values()), "External preload missing")


def verify_material(native, donor, draw, records, manifest, report, counts):
    require(native["shader"]["id"] == donor["shader"]["id"] and native["name"] == donor["name"],
            "Material or shader mismatch")
    overrides = draw.get("material_overrides", {})
    if overrides:
        material = records[native["id"]]
        keywords = set(material["keywords"])
        require(keywords.issuperset(overrides.get("enable_keywords", []))
                and keywords.isdisjoint(overrides.get("disable_keywords", [])),
                "Material keyword mismatch")
        floats = {e["Key"]: e["Value"] for e in material["floats"]}
        for prop, number in overrides.get("floats", {}).items():
            require(struct.pack("<f", floats[prop]) == struct.pack("<f", number),
                    f"Material float mismatch: {prop}")
    for index in draw["textures"]:
        tex = manifest["textures"][index]
        slots = {q["property"]: q for q in native["textures"] if q["name"] == tex["original_name"]}
        originals = {q["property"]: q["id"] for q in donor["textures"] if q["name"] == tex["original_name"]}
        require(slots and slots.keys() == originals.keys(), "Texture property mismatch")
        for prop, q in slots.items():
            require(q["id"] == report["texture_ids"][str(index)][originals[prop]],
                    "Texture slot points to wrong input")
            stored = records[q["id"]]
            require(all(stored[k] == tex[k] for k in ("width", "height", "mips"))
                    and stored["serialized_color_space"] == int(tex["srgb"]),
                    "Texture dimension, mip count or color space mismatch")
        counts["texture_bindings"] += 1


def verify_graph(original, raw, manifest, payloads, reports):
    """Independently check the second AnimeStudio pass, including actual PPtr resolution."""
    checked = parse(raw)
    before = {row["id"]: row for row in original["renderers"]}
    after = {row["id"]: row for row in checked["renderers"]}
    require(before.keys() == after.keys(), "Renderer identity set differs after assembly")
    records = {row["id"]: row for row in raw["objects"]}
    paths = source_transforms(raw) if manifest["target"].get("skeletons") else {}
    for report in reports:
        resource = report["resource"]
        skeleton = manifest["target"].get("skeletons", {}).get(resource)
        if skeleton:
            rest = payloads[skeleton["rest_poses"]["target_payload"]]
            for i, node in enumerate(skeleton["nodes"]):
                if node["source_path"] == node["path"]:
                    continue
                tr = records[paths[resource][node["path"]]]
                values = [tr[k][axis] for k in ("position", "rotation", "scale")
                          for axis in ("XYZW" if k == "rotation" else "XYZ")]
                require(struct.pack("<10f", *values) == rest[40*i:40*i+40], "Local rest pose mismatch")
        physics = report["physics"]
        moved = {(r["renderer"], r["slot"]): r for r in physics.get("remaps", [])}
        groups = [physics] if physics["status"] == "assembled" else physics.get("groups", [])
        for group in groups:
            prefix = report["member"] + ":"
            cloth = records[prefix + str(group["component"])]
            source = records[prefix + str(group["template"])]
            expected = source["colliders"] if group["colliders"] else []
            require(cloth["owner"] == group["host"] and cloth["enabled"] and not cloth["prebuilt"]
                    and cloth["script"] == source["script"] and cloth["cloth_type"] == 1
                    and cloth["roots"] == [local(chain[0]) for chain in group["chains"]]
                    and cloth["colliders"] == expected, "Cloth configuration mismatch")
            host = records[prefix + str(group["host"])]
            require(any(c["id"] == cloth["id"] for c in host["components"]), "Missing cloth host link")
            for chain in group["chains"]:
                for parent, child in zip(chain, chain[1:]):
                    require(records[prefix + str(child)]["parent"]["id"] == prefix + str(parent),
                            "Broken physics hierarchy")
        counts = dict(bone_slots=0, draws=0, texture_bindings=0, vertices=0)
        rows = {change["target"]: before[change["renderer"]] for change in report["operations"]}
        for change in report["operations"]:
            identity = change["renderer"]
            old, new = before[identity], after[identity]
            require(new["offline_references_complete"], f"Unresolved reference: {new['errors']}")
            if change["operation"] == "hide":
                require(not records[identity]["enabled"], f"Renderer still enabled: {identity}")
            if change["operation"] != "replace":
                require(old["mesh_id"] == new["mesh_id"] and old["bones"] == new["bones"],
                        "Unrelated binding changed")
                for draw in change.get("slots", []):
                    i = draw["material_slot"]
                    verify_material(new["materials"][i], old["materials"][i], draw, records,
                                    manifest, report, counts)
                continue
            spec = manifest["meshes"][change["mesh"]]
            mesh = checked["meshes"][new["mesh_id"]]
            component = manifest["target"]["components"][change["target"]]
            palette = component.get("bone_paths", {}).get(resource)
            require(mesh["vertex_count"] == spec["vertex_count"]
                    and mesh["original_index_count"] == spec["index_count"]
                    and len(new["bones"]) == len(mesh["bindposes"]) == len(palette or spec["bones"])
                    and len(new["materials"]) == len(mesh["submeshes"]) == len(spec["draws"]),
                    "Native readback mesh counts differ")
            counts["vertices"] += spec["vertex_count"]
            for slot, ref in enumerate(palette or spec["bones"]):
                if palette:
                    require(new["bones"][slot]["path"] == resource + "/" + ref, "Palette path mismatch")
                    matrices = payloads[component["bind_space"][resource]["poses"]]
                    # The reader exposes the native serialized order (e00, e01, ...).
                    # BEM stores Unity's column-major in-memory layout (e00, e10, ...).
                    values = mesh["bindposes"][slot]
                    cols = [x for c in range(4) for x in values[c::4]]
                    require(struct.pack("<16f", *cols) == matrices[slot*64:slot*64+64],
                            f"BEM 1.6 matrix mismatch: {identity} slot {slot}")
                    counts["bone_slots"] += 1
                    continue
                donor = rows[ref["component"]]
                point = moved.get((identity, slot))
                expected = (report["member"] + ":" + str(point["transform"]) if point
                            else donor["bones"][ref["index"]]["id"])
                require(new["bones"][slot]["id"] == expected, "Bone slot identity mismatch")
                if point:
                    require(new["bones"][slot]["path"] == report["resource"] + "/" + point["path"],
                            "New bone parent/path mismatch")
                require(mesh["bindposes"][slot] ==
                        original["meshes"][donor["mesh_id"]]["bindposes"][ref["index"]], "Bind pose mismatch")
                counts["bone_slots"] += 1
            for i, draw in enumerate(spec["draws"]):
                native = new["materials"][i]
                donor = rows[draw["material_component"]]["materials"][draw["material_slot"]]
                require(mesh["submeshes"][i]["index_count"] == draw["count"]
                        and mesh["submeshes"][i]["first_byte"] == draw["start"] * spec["index_size"],
                        "Submesh mismatch")
                counts["draws"] += 1
                verify_material(native, donor, draw, records, manifest, report, counts)
        report["checked"] = counts
    return checked["summary"]
