"""BEM 1.6 structural assembly. Animator-owned source bones retain their native pose."""
import struct
import zlib

from parse_native_models import Graph
from .archive import local, require, split_id


def source_transforms(raw):
    result = {}
    graph = Graph(raw)
    for transform in graph.transforms.values():
        hierarchy = graph.path(transform)["names"]
        if len(hierarchy) < 2:
            continue
        paths = result.setdefault(hierarchy[0], {})
        path = "/".join(hierarchy[2:] if hierarchy[1] == hierarchy[0] else hierarchy[1:])
        paths[path] = transform["id"] if path not in paths else None
    return result


def build_skeleton(assembly, source):
    prefab = assembly.prefab
    skeleton = assembly.manifest["target"].get("skeletons", {}).get(assembly.rig_id)
    if not skeleton:
        return {}, {}
    native = {path: split_id(identity)[1] for path, identity in source[prefab.root].items()
              if identity and split_id(identity)[0] == prefab.name}
    data = assembly.payloads[skeleton["rest_poses"]["target_payload"]]
    transforms, created = {}, {}
    prototype = next((split_id(b["id"])[1] for row in assembly.rows.values() for b in row.get("bones", [])),
                     next(iter(native.values()), None))
    for i, node in enumerate(skeleton["nodes"]):
        path, original = node["path"], node["source_path"]
        if original:
            require(original in native, "Native bone unresolved: " + original)
        if path == original:
            transforms[path] = native[path]
            continue
        require(path not in source[prefab.root], "Bone path already exists: " + path)
        parent = node["parent"]
        anchor = transforms[parent] if parent else native.get(path.rpartition("/")[0])
        require(anchor is not None, "Cannot determine the parent for " + path)
        ref, _ = prefab.clone_node(prototype, anchor, path.split("/")[-1])
        transforms[path] = created[path] = ref["m_PathID"]
        pose = struct.unpack_from("<10f", data, 40*i)
        prefab.edit(ref["m_PathID"]).update(m_LocalPosition=dict(zip("xyz", pose[:3])),
                                          m_LocalRotation=dict(zip("xyzw", pose[3:7])),
                                          m_LocalScale=dict(zip("xyz", pose[7:])))
    return transforms, created


def package_palette(component, resource, payloads, transforms):
    binding = component["bind_space"][resource]
    require(binding["mode"] == "package", "Expected package bind poses")
    paths = component["bone_paths"][resource]
    poses = []
    for values in struct.iter_unpack("<16f", payloads[binding["poses"]]):
        poses.append({f"e{i}{j}": values[i + 4*j] for i in range(4) for j in range(4)})
    require(len(paths) == len(poses), "Palette and bind pose count differ")
    return ([local(transforms[path]) for path in paths], poses,
            [zlib.crc32(path.encode("utf-8")) for path in paths])
