"""Local, unpacked snapshots only. Output is a standard UnityFS test overlay."""
from copy import copy
from pathlib import Path
import re
import struct
from typing import Iterator

import UnityPy
import lz4.block


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unityfs(name, version, contents):
    """One serialized member, independently readable blocks, no optional digest."""
    require(re.fullmatch(r"CAB-[a-fA-F0-9]{32}", name), "Invalid serialized file name")
    size = len(contents)
    table, blocks = [], []
    step = 128 * 1024
    for pos in range(0, size, step):
        raw = contents[pos:pos+step]
        encoded = lz4.block.compress(raw, store_size=False)
        use_lz4 = len(encoded) < len(raw)
        blocks.append(encoded if use_lz4 else raw)
        table.append(struct.pack(">IIH", len(raw), len(blocks[-1]), 2 if use_lz4 else 0))
    info = bytes(16) + struct.pack(">I", len(blocks)) + b"".join(table)
    info += struct.pack(">IQQI", 1, 0, size, 4) + name.encode("ascii") + b"\0"
    prefix = b"UnityFS\0" + struct.pack(">I", 7) + b"5.x.x\0" + version.encode("ascii") + b"\0"
    offset = (len(prefix) + 20 + 15) & ~15
    length = offset + len(info) + sum(map(len, blocks))
    header = prefix + struct.pack(">QIII", length, len(info), len(info), 0x40)
    return b"".join([header.ljust(offset, b"\0"), info, *blocks])


def local(path_id):
    return {"m_FileID": 0, "m_PathID": path_id}


def split_id(identity):
    name, number = identity.split(":")
    require(re.fullmatch(r"cab-[a-f0-9]{32}", name), "Invalid member identity")
    return name, int(number)


class Inputs:
    def __init__(self, directory):
        self.paths = {p.name.lower(): p for p in Path(directory).glob("CAB-*")}
        self.opened = {}

    def member(self, name):
        if name not in self.opened:
            self.opened[name] = UnityPy.load(self.paths[name].read_bytes()).file
        return self.opened[name]

    def get(self, identity, class_id):
        name, number = split_id(identity)
        obj = self.member(name).objects[number]
        require(obj.class_id == class_id, f"{identity} is not class {class_id}")
        return obj


def pointers(tree) -> Iterator[dict]:
    if isinstance(tree, dict):
        if tree.keys() == {"m_FileID", "m_PathID"}:
            if tree["m_PathID"]:
                yield tree
        else:
            for value in tree.values():
                yield from pointers(value)
    elif isinstance(tree, tuple) or (isinstance(tree, list) and tree and
                                    isinstance(tree[0], (dict, tuple, list))):
        for value in tree:
            yield from pointers(value)


class Prefab:
    """Change a private copy. Original CAB and path IDs stay stable for incoming references."""

    def __init__(self, inputs, name, root):
        self.name = name
        self.root = root
        self.original = inputs.member(name)
        self.file = UnityPy.load(inputs.paths[name].read_bytes()).file
        self.container, = [obj for obj in self.file.objects.values() if obj.class_id == 142]
        self.bundle = self.container.read_typetree()
        self.asset_path, self.asset = next(
            (path, item) for path, item in self.bundle["m_Container"]
            if Path(path).name == root + ".prefab")
        self.external = [Path(e.path).name.lower() for e in self.file.externals]
        self.modified = set()
        self.pending = {}
        self.added = []
        self.imports = {}
        self.next_id = 1

    def edit(self, number):
        if number not in self.pending:
            self.pending[number] = self.file.objects[number].read_typetree()
        return self.pending[number]

    def add(self, template, data):
        """Only copy native typed objects; never invent script/type identifiers."""
        obj = copy(template)
        while self.next_id in self.file.objects:
            self.next_id += 1
        obj.path_id = self.next_id
        obj.assets_file = self.file
        if template.assets_file is not self.original and template.assets_file is not self.file:
            require(template.class_id in (21, 28, 43), "Unsupported cross-file type")
            require(template.assets_file.unity_version == self.file.unity_version
                    and template.assets_file.target_platform == self.file.target_platform,
                    "Foreign target version/platform")
            types = [i for i, t in enumerate(self.file.types) if t.class_id == template.class_id]
            if not types:
                self.file.types.append(template.serialized_type)
                types = [len(self.file.types) - 1]
            obj.type_id, = types
            obj.serialized_type = self.file.types[obj.type_id]
            require(obj.serialized_type.old_type_hash == template.serialized_type.old_type_hash,
                    "Incompatible donor type trees")
        self.file.objects[obj.path_id] = obj
        self.pending[obj.path_id] = data
        self.added.append(obj.path_id)
        return local(obj.path_id)

    def clone_node(self, source_id, parent, name):
        """Clone only GameObject and Transform. Keep foreign components on the donor."""
        source = self.original.objects[source_id]
        transform = source.read_typetree()
        obj = self.original.objects[transform["m_GameObject"]["m_PathID"]]
        go = obj.read_typetree()
        go.update(m_Name=name, m_Component=[])
        go_ref = self.add(obj, go)
        transform.update(m_GameObject=go_ref, m_Father=local(parent), m_Children=[])
        ref = self.add(source, transform)
        go["m_Component"].append({"component": ref})
        self.edit(parent)["m_Children"].append(ref)
        return ref, go_ref

    def import_ref(self, source, owner, pointer):
        """Translate an external material's file-local pointer into the prefab's file table."""
        slot = pointer["m_FileID"]
        if not pointer["m_PathID"]:
            return local(0)
        if slot:
            ext = source.externals[slot - 1]
            name = Path(ext.path).name.lower()
        else:
            name = owner
        if name == self.name:
            return local(pointer["m_PathID"])
        if name not in self.external:
            require(slot > 0, "Missing direct dependency for donor-local object")
            self.file.externals.append(copy(ext))
            self.external.append(name)
            if name not in self.bundle["m_Dependencies"]:
                self.bundle["m_Dependencies"].append(name)
        file_id = 1 + self.external.index(name)
        result = {"m_FileID": file_id, "m_PathID": pointer["m_PathID"]}
        self.imports[file_id, pointer["m_PathID"]] = result
        return result

    def _preloads(self):
        # m_Container and HG's m_HashContainer can point into the same table.
        # Insert once, expand matching intervals and rebase subsequent subassets.
        table = self.bundle["m_PreloadTable"]
        start = self.asset["preloadIndex"]
        end = start + self.asset["preloadSize"]
        require(0 <= start < end <= len(table), "Invalid prefab preload span")
        root = self.asset["asset"]
        require(root in table[start:end] and root["m_FileID"] == 0, "Prefab root outside preload span")
        seen = {(p["m_FileID"], p["m_PathID"]) for p in table[start:end]}
        extra = [v for ref, v in self.imports.items() if ref not in seen]
        extra.extend(local(number) for number in self.added)
        entries = [v for key in ("m_Container", "m_HashContainer") for _, v in self.bundle[key]]
        entries.append(self.bundle["m_MainAsset"])
        for item in entries:
            first, count = item["preloadIndex"], item["preloadSize"]
            if not count:
                continue
            require(0 <= first < first + count <= len(table), "Invalid asset preload span")
            if first >= end:
                item["preloadIndex"] += len(extra)
            elif first + count > end or item["asset"] == root and first + count == end:
                item["preloadSize"] += len(extra)
        table[end:end] = extra
        self.bundle["m_Dependencies"].sort()
        self.pending[self.container.path_id] = self.bundle

    def save(self, directory, *, private_member=None, verify=True):
        self._preloads()
        for number, data in self.pending.items():
            self.file.objects[number].save_typetree(data)
            self.modified.add(number)
        cab = private_member or ("CAB-" + self.name[4:])
        data = unityfs(cab, self.file.unity_version, self.file.save())
        leaf = Path(self.bundle["m_Name"]).name
        require(re.fullmatch(r"[a-zA-Z0-9_-]+\.ab", leaf), "Unsupported bundle name")
        path = directory / leaf
        with path.open("xb") as stream:
            stream.write(data)
        if not verify:
            return path, None
        opened = UnityPy.load(path.read_bytes()).file.files[cab]
        require(opened.objects.keys() == self.file.objects.keys(), "Object directory changed")
        for number, obj in opened.objects.items():
            source = self.file.objects[number]
            expected = source.data if number in self.modified else self.original.objects[number].get_raw_data()
            require(obj.get_raw_data() == expected and obj.type_id == source.type_id,
                    f"Object content or type changed on write: {number}")
            if number in self.modified:
                decoded = obj.read_typetree()
                for ptr in pointers(decoded):
                    index = ptr["m_FileID"]
                    require(0 <= index <= len(opened.externals), "External reference outside directory")
                    require(index or ptr["m_PathID"] in opened.objects, "Dangling local reference")
        return path, opened
