"""Leave palettes, original channels, materials and cloth in the private CAB.

Only disposable, private assets are shortened. The selected BEM stays intact
and is the only source of full vertex/index streams and image bytes at run time.
"""
from .archive import require, split_id


class PendingObject:
    """Access an uncommitted object using the same interface as a serialized one."""
    def __init__(self, prefab, number):
        self.prefab = prefab
        self.path_id = number
        self.class_id = prefab.file.objects[number].class_id

    def read_typetree(self):
        return self.prefab.edit(self.path_id)

    def save_typetree(self, tree):
        self.prefab.pending[self.path_id] = tree


class CompactAssets:
    def __init__(self, path, manifest, payloads, choices, selection):
        self.file, self.manifest, self.payloads = path, manifest, payloads
        self.ops = {op["target"]: op for op in choices}
        self.look = selection
        self.assets = {}

    def reduce(self, report, prefab):
        # No full-size serialized intermediate or second BEM copy.
        from types import SimpleNamespace
        self.shrink(report, SimpleNamespace(objects={n: PendingObject(prefab, n) for n in prefab.pending}))

    def shrink(self, resource, assets):
        """Verify every removed byte against the selected package before omitting it."""
        from bem_v11 import texture_bytes
        meshes, textures = {}, {}
        for op in resource["operations"]:
            if op["operation"] != "replace" or op["source_shapes"] or op.get("static"):
                # Facial shape channels have vertex-sized deltas. Keep these meshes intact.
                continue
            target = op["target"]
            chosen = self.ops[target]
            require(chosen["operation"] == "replace" and chosen["mesh"] == op["mesh"],
                    "BEM mesh choice changed")
            renderer = assets.objects[split_id(op["renderer"])[1]].read_typetree()
            ref = renderer["m_Mesh"]
            require(not ref["m_FileID"], "Cannot shorten a borrowed mesh")
            obj = assets.objects[ref["m_PathID"]]
            require(obj.class_id == 43 and obj.path_id not in meshes, "Duplicate mesh owner")
            tree = obj.read_typetree()
            mesh = self.manifest["meshes"][op["mesh"]]
            data = tree["m_VertexData"]
            count, width = mesh["vertex_count"], mesh["index_size"]
            require(count == data["m_VertexCount"] and count >= 3 and not tree["m_Shapes"]["channels"],
                    "Unexpected mesh geometry")
            raw, small = bytearray(), bytearray()
            for src in mesh["streams"]:
                buf = self.payloads[src["payload"]]
                require(len(buf) == count * src["stride"], "BEM stream length changed")
                for dst, chunk in ((raw, buf), (small, buf[:3 * src["stride"]])):
                    dst.extend(bytes(-len(dst) % 16))
                    dst.extend(chunk)
            indices = self.payloads[mesh["indices"]]
            require(data["m_DataSize"] == raw and bytes(tree["m_IndexBuffer"]) == indices,
                    "BEM streams differ from the verified native mesh")
            # A valid triangle per material preserves the original submesh table,
            # vertex declaration, HG skin metadata, bind poses and bounds.
            sections = tree["m_SubMeshes"]
            counts = [s["indexCount"] for s in sections]
            require(counts == [draw["count"] for draw in mesh["draws"]], "Submesh partition changed")
            data.update(m_VertexCount=3, m_DataSize=bytes(small))
            tri = b"".join(n.to_bytes(width, "little") for n in range(3))
            tree.update(m_IndexBuffer=list(tri * len(sections)), m_IsReadable=True,
                        m_KeepVertices=True, m_KeepIndices=True)
            for i, sub in enumerate(sections):
                sub.update(firstByte=i * len(tri), indexCount=3, firstVertex=0, vertexCount=3)
            obj.save_typetree(tree)
            meshes[obj.path_id] = dict(target=target, name=tree["m_Name"], vertices=count,
                                       width=width, draws=counts, bones=len(tree["m_BindPose"]))

        for index, sources in resource["texture_ids"].items():
            desc = self.manifest["textures"][int(index)]
            for key in sources.values():
                cab, oid = split_id(key)
                require(cab == resource["member"] and oid not in textures, "Texture must be private")
                obj = assets.objects[oid]
                require(obj.class_id == 28, "Expected private Texture2D")
                tree = obj.read_typetree()
                pixels = self.payloads[desc["payload"]]
                require(tree["image data"] == pixels and tree["m_TextureFormat"] == desc["format"]
                        and tree["m_MipCount"] == desc["mips"], "Texture differs from BEM")
                # Use the package reader's block sizes for BC, ASTC, R8 and
                # RGBA. Only the temporary marker for a tiny map needs padding.
                block = texture_bytes(dict(desc, width=4, height=4, mips=1))
                require(len(pixels) >= min(block, texture_bytes(desc)), "Truncated texture")
                tree.update(m_Width=4, m_Height=4, m_MipCount=1, m_CompleteImageSize=block)
                tree["image data"] = pixels[:block].ljust(block, b"\0")
                obj.save_typetree(tree)
                textures[oid] = dict(payload=desc["payload"], name=desc["original_name"],
                                     width=desc["width"], height=desc["height"], mips=desc["mips"],
                                     format=desc["format"], srgb=bool(desc["srgb"]),
                                     sampler=tree["m_TextureSettings"], bindings=[])
        self.assets[resource["member"]] = meshes, textures

    def expected(self, resource, objects):
        # The independent reader must observe only the expected size changes.
        meshes, textures = self.assets[resource["member"]]
        seen = set()
        for row in objects:
            oid = int(row["path_id"])
            if oid in meshes:
                require(row["type"] == "Mesh", "Mesh readback type changed")
                row["vertex_count"] = 3
                for i, sub in enumerate(row["submeshes"]):
                    sub.update(index_count=3, first_byte=i * 3 * meshes[oid]["width"],
                               first_vertex=0, vertex_count=3)
                seen.add(oid)
            if oid in textures:
                require(row["type"] == "Texture2D", "Texture readback type changed")
                row.update(width=4, height=4, mips=1)
                seen.add(oid)
        require(seen == meshes.keys() | textures.keys(), "Missing light assets in native reader")

    def bindings(self, resource, member, rows):
        meshes, textures = self.assets[resource["member"]]
        root = resource["resource"] + "/"
        visited, receivers = set(), []
        for op in resource["operations"]:
            if op["operation"] == "hide":
                continue
            row = rows[op["renderer"].replace(resource["member"], member)]
            require(row["path"].startswith(root), "Renderer outside private root")
            path = row["path"][len(root):]
            if op["operation"] == "replace" and not op.get("static"):
                cab, oid = split_id(row["mesh_id"])
                if cab == member and oid in meshes:
                    require(meshes[oid]["target"] == op["target"] and len(row["bones"]) == meshes[oid]["bones"],
                            "Unexpected mesh binding")
                    meshes[oid]["renderer"] = path
            slots = [i for i, mat in enumerate(row["materials"]) if (mat.get("id") or "").startswith(member + ":")]
            if slots or op["operation"] == "replace":
                receivers.append(dict(renderer=path, target=op["target"], slots=slots))
            for slot, mat in enumerate(row["materials"]):
                mid = mat.get("id", "")
                if not mid.startswith(member + ":") or mid in visited:
                    continue
                visited.add(mid)
                for texture in mat["textures"]:
                    key = texture.get("id") or ""
                    if key.startswith(member + ":") and split_id(key)[1] in textures:
                        textures[split_id(key)[1]]["bindings"].append(
                            dict(renderer=path, slot=slot, property=texture["property"],
                                 **resource.get("material_donors", {}).get(str(split_id(mid)[1]), {})))
        require(all(x.get("renderer") for x in meshes.values()) and
                all(x["bindings"] for x in textures.values()), "Unbound light asset")
        return dict(package=self.file.name, selection=self.look,
                    meshes=list(meshes.values()), textures=list(textures.values()), receivers=receivers)
