"""Translate a selected BEM mesh into an existing native Mesh type tree."""
import numpy as np

from .archive import require


def vector(v):
    return dict(zip("xyz", map(float, v)))


def bounds(points):
    lo, hi = points.min(axis=0), points.max(axis=0)
    return {"m_Center": vector((lo + hi) / 2), "m_Extent": vector((hi - lo) / 2)}


def bone_bounds(positions, poses, skin, stride):
    if stride == 4:
        indices = np.frombuffer(skin, dtype="u1").reshape(-1, 4)[:, :1]
        used = np.ones_like(indices, dtype=bool)
    elif stride == 12:
        indices = np.frombuffer(skin, dtype="u1").reshape(-1, 12)[:, 8:]
        used = np.frombuffer(skin, dtype="<u2").reshape(-1, 6)[:, :4] > 0
    else:
        require(stride == 32, "Unsupported weight layout")
        indices = np.frombuffer(skin, dtype="<u4").reshape(-1, 8)[:, 4:]
        used = np.frombuffer(skin, dtype="<f4").reshape(-1, 8)[:, :4] > 0
    vertex, lane = np.nonzero(used)
    bone = indices[vertex, lane]
    require(len(bone) and bone.max() < len(poses), "Invalid bone index")
    matrices = np.array([[[pose[f"e{i}{j}"] for j in range(4)] for i in range(3)]
                         for pose in poses], dtype=np.float64)
    low = np.full((len(poses), 3), np.inf)
    high = np.full_like(low, -np.inf)
    # Bound scratch memory for large outfits. Each box is in that bone's bind space.
    for start in range(0, len(vertex), 32768):
        ids = bone[start:start+32768]
        matrix = matrices[ids]
        xyz = positions[vertex[start:start+32768]]
        points = np.einsum("ijk,ik->ij", matrix[:, :, :3], xyz) + matrix[:, :, 3]
        require(np.isfinite(points).all(), "Invalid bone bounds")
        np.minimum.at(low, ids, points)
        np.maximum.at(high, ids, points)
    low[~np.isfinite(low)] = 0
    high[~np.isfinite(high)] = 0
    return [{"m_Min": vector(a), "m_Max": vector(b)} for a, b in zip(low, high)]


def write_mesh(tree, mesh, payloads, poses, names):
    data = tree["m_VertexData"]
    channels = data["m_Channels"]
    streams = [payloads[item["payload"]] for item in mesh["streams"]]
    strides = [item["stride"] for item in mesh["streams"]]
    count, size = mesh["vertex_count"], mesh["index_size"]
    require(mesh["attributes"][0] == [0, 0, 3, 0, 0], "Expected Float32 XYZ positions")
    xyz = np.ndarray((count, 3), "<f4", streams[0], strides=(strides[0], 4))
    require(np.isfinite(xyz).all(), "Nonfinite positions")
    present = {item[0] for item in mesh["attributes"]}
    for i, channel in enumerate(channels):
        if i not in present:
            channel.update(stream=0, offset=0, format=0, dimension=0)
    for i, fmt, dim, stream, offset in mesh["attributes"]:
        channel = channels[i]
        # Carry HG's packed normal/UV flags only when the declaration still matches.
        flags = channel["dimension"] & 0xf0
        if channel["format"] != fmt or channel["dimension"] & 15 != dim:
            flags = 0
        if i == 1 and fmt == 0 and dim == 1:
            require(flags == 0x30, "No matching HG packed normal template")
        if i in (12, 13) and (len(strides) < 3 or strides[2] != 4):
            flags = 0
        channel.update(stream=stream, offset=offset, format=fmt, dimension=flags | dim)
    raw = bytearray()
    for stream in streams:
        raw.extend(bytes(-len(raw) % 16))
        raw.extend(stream)
    indices = payloads[mesh["indices"]]
    # Shape deltas address vertex slots, not index order. Appending vertices
    # preserves the original prefix. An incompatible face loses only its old
    # deltas, never a sibling renderer or the author's replacement geometry.
    shapes = tree["m_Shapes"]
    if shapes["channels"]:
        old_count = data["m_VertexCount"]
        prefix = old_count * strides[0]
        if count < old_count or data["m_DataSize"][:prefix] != streams[0][:prefix]:
            for key in ("channels", "shapes", "vertices", "fullWeights"):
                if key in shapes:
                    shapes[key] = []
    data.update(m_VertexCount=count, m_DataSize=bytes(raw))
    tree["m_StreamData"].update(offset=0, size=0, path="")
    tree["m_VariableBoneCountWeights"]["m_Data"] = []
    tree["m_BonesPerVertex"] = (1 if strides[2] == 4 else 4) if poses else 0
    tree["m_BindPose"], tree["m_BoneNameHashes"] = poses, names
    tree["m_BonesAABB"] = bone_bounds(xyz, poses, streams[2], strides[2]) if poses else []
    tree["m_LocalAABB"] = bounds(xyz)
    tree["m_IndexFormat"] = int(size == 4)
    tree["m_IndexBuffer"] = list(indices)
    ib = np.frombuffer(indices, dtype="<u2" if size == 2 else "<u4")
    sections = []
    for draw in mesh["draws"]:
        start, n = draw["start"], draw["count"]
        selection = ib[start:start+n]
        section = dict(tree["m_SubMeshes"][0])
        section.update(firstByte=start * size, indexCount=n, topology=0, baseVertex=0,
                       firstVertex=int(selection.min()), vertexCount=int(np.ptp(selection)) + 1,
                       localAABB=bounds(xyz[selection]))
        sections.append(section)
    tree["m_SubMeshes"] = sections
    return tree
