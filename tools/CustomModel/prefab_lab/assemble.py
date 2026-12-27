"""Build a renderer overlay without modifying the original shared mesh/material bundles."""
import json

from .archive import Prefab, local, pointers, require, split_id
from .geometry import write_mesh
from .skeleton import build_skeleton, package_palette


def apply_material_values(material, overrides):
    props = material["m_SavedProperties"]
    for key, target in (("floats", "m_Floats"), ("colors", "m_Colors"), ("vectors", "m_Colors")):
        values = overrides.get(key, {})
        if not values:
            continue
        table = dict(props[target])
        require(len(table) == len(props[target]), "Repeated material field")
        for prop, value in values.items():
            table[prop] = float(value) if key == "floats" else dict(zip("rgba", value))
        props[target] = list(table.items())
    enabled = set(overrides.get("enable_keywords", []))
    disabled = set(overrides.get("disable_keywords", []))
    if enabled or disabled:
        material["m_ValidKeywords"] = sorted(set(material["m_ValidKeywords"]) - disabled | enabled)
        material["m_InvalidKeywords"] = [k for k in material["m_InvalidKeywords"] if k not in enabled | disabled]
    if "render_queue" in overrides:
        material["m_CustomRenderQueue"] = overrides["render_queue"]
    if "shader_passes" in overrides:
        disabled_passes = set(material["disabledShaderPasses"])
        for name, state in overrides["shader_passes"].items():
            if state:
                disabled_passes.discard(name)
            else:
                disabled_passes.add(name)
        material["disabledShaderPasses"] = sorted(disabled_passes)


def select_renderers(database, resource, components, diagnostics=None):
    candidates = [row for row in database["renderers"] if row["resource_root"] == resource]
    result = {}
    for component in components:
        # Counts are useful only to disambiguate repeated names. A hotfix
        # changing topology must not defeat an otherwise unique match.
        path = component.get("renderer_path")
        pool = [r for r in candidates if r["renderer_kind"] == component.get("renderer_kind", "skinned")]
        matches = [r for r in pool if path and r["path"].removeprefix(resource + "/") == path]
        if not matches:
            matches = [r for r in pool if r["mesh_name"] == component["mesh_name"]]
        if len(matches) > 1:
            matches = [r for r in matches if r["original_index_count"] == component["original_index_count"]]
        if len(matches) != 1:
            reason = f"{resource}: ambiguous/absent {component['mesh_name']}"
            if diagnostics is None:
                raise ValueError(reason)
            diagnostics.append(dict(target=component["id"], reason=reason))
            continue
        result[component["id"]] = matches[0]
    return result


class Assembly:
    def __init__(self, inputs, database, resource, manifest, payloads, transforms):
        self.inputs, self.manifest, self.payloads = inputs, manifest, payloads
        target = manifest["target"]
        ids = {r["id"] for r in target.get("resources", []) if r["name"] == resource}
        components = [c for c in target.get("components", []) if not c.get("resource") or c["resource"] in ids]
        self.skipped = []
        self.tolerant = manifest.get("schema") == 2
        self.rig_id = next((key for key in ids if key in target.get("skeletons", {})), resource)
        role = ("ui" if target.get("ui_resource") == resource or "ui" in ids or resource.endswith("_uimodel")
                else "world" if target.get("world_resource") == resource or "world" in ids or resource.endswith("_postmodel")
                else None)
        self.bone_aliases = {(c["id"], a["index"]): a["name"] for c in components
                             for a in c.get("bone_name_aliases", []) if a["resource"] == role}
        self.rows = select_renderers(database, resource, components, self.skipped if self.tolerant else None)
        donors = self.rows.values() if self.rows else (
            row for row in database["renderers"] if row["resource_root"] == resource)
        members = {split_id(row["id"])[0] for row in donors}
        if not members:
            members = {split_id(identity)[0] for identity in transforms.get(resource, {}).values() if identity}
        require(len(members) == 1, f"Missing or ambiguous prefab root {resource}")
        name, = members
        self.plan_nodes = []
        self.prefab = Prefab(inputs, name, resource)
        self.transforms, self.created = build_skeleton(self, transforms)
        self.meshes = {}
        self.materials = {}
        self.material_donors = {}
        self.textures = {}
        self.operations = []

    def texture(self, index, identity):
        key = (index, identity)
        if key in self.textures:
            return self.textures[key]
        source = self.inputs.get(identity, 28)
        tree = source.read_typetree()
        desc = self.manifest["textures"][index]
        require(tree["m_Name"] == desc["original_name"], "Texture donor name mismatch")
        pixels = self.payloads[desc["payload"]]
        tree.update(m_Width=desc["width"], m_Height=desc["height"], m_MipCount=desc["mips"],
                    m_TextureFormat=desc["format"], m_ColorSpace=int(desc["srgb"]),
                    m_CompleteImageSize=len(pixels), m_MipsStripped=0,
                    m_StreamingMipmaps=False, m_IgnoreMasterTextureLimit=True,
                    m_IsPreProcessed=False, m_PlatformBlob=[])
        tree["image data"] = pixels
        tree["m_StreamData"].update(offset=0, size=0, path="")
        self.textures[key] = self.prefab.add(source, tree)
        return self.textures[key]

    def material(self, draw):
        donor = self.rows[draw["material_component"]]
        table = donor["materials"]
        slot = draw["material_slot"]
        row = table[slot] if 0 <= slot < len(table) else None
        if not row or row["name"] != draw["material_name"]:
            matches = [material for material in table if material["name"] == draw["material_name"]]
            require(len(matches) == 1, "Missing or ambiguous material " + draw["material_name"])
            row = matches[0]
            slot = table.index(row)
        overrides = draw.get("material_overrides", {})
        key = (row["id"], tuple(draw["textures"]), json.dumps(overrides, sort_keys=True))
        if key in self.materials:
            return self.materials[key]
        src = self.inputs.get(row["id"], 21)
        owner, _ = split_id(row["id"])
        material = src.read_typetree()
        apply_material_values(material, overrides)
        by_name = {self.manifest["textures"][i]["original_name"]: i for i in draw["textures"]}
        require(len(by_name) == len(draw["textures"]), "Ambiguous material texture replacement")
        slots = material["m_SavedProperties"]["m_TexEnvs"]
        require(len(slots) == len(row["textures"]), "Material texture table mismatch")
        replacements = {}
        for (prop, data), metadata in zip(slots, row["textures"]):
            require(prop == metadata["property"], "Material property mismatch")
            if metadata["name"] in by_name:
                index = by_name[metadata["name"]]
                replacements[id(data["m_Texture"])] = (index, metadata["id"])
        missing = set(draw["textures"]) - {i for i, _ in replacements.values()}
        if missing:
            if not self.tolerant:
                raise ValueError("Unresolved texture in " + row["name"])
            self.skipped.append(dict(material=row["name"], textures=sorted(missing), reason="Unknown native texture"))
        for ref in pointers(material):
            if id(ref) in replacements:
                try:
                    ref.update(self.texture(*replacements[id(ref)]))
                    continue
                except (KeyError, ValueError, IndexError) as exc:
                    if not self.tolerant:
                        raise
                    self.skipped.append(dict(material=row["name"], reason=str(exc)))
            ref.update(self.prefab.import_ref(src.assets_file, owner, ref))
        self.materials[key] = self.prefab.add(src, material)
        self.material_donors[str(self.materials[key]["m_PathID"])] = dict(
            donor_renderer=donor["path"].removeprefix(self.prefab.root + "/"), donor_slot=slot)
        return self.materials[key]

    def override_material(self, graph, op, profile):
        """Clone a single slot. Preserve the target shader and all texture references."""
        from copy import deepcopy
        transform = graph.need(op["path"])
        renderer_id = graph.component(transform, op.get("component", "SkinnedMeshRenderer"))
        renderer = self.prefab.edit(renderer_id)
        slot = op.get("slot", 0)
        require(isinstance(slot, int) and 0 <= slot < len(renderer["m_Materials"]), "Missing material slot")
        ref = renderer["m_Materials"][slot]
        file, number = ref["m_FileID"], ref["m_PathID"]
        if file:
            cab = self.prefab.external[file - 1]
            obj = self.inputs.get(f"{cab}:{number}", 21)
            material = obj.read_typetree()
            for ptr in pointers(material):
                ptr.update(self.prefab.import_ref(obj.assets_file, cab, ptr))
        else:
            obj = self.prefab.file.objects[number]
            require(obj.class_id == 21, "Missing native material")
            material = deepcopy(graph.get(number))
        overrides = dict(op.get("values", {}))
        for key in ("floats", "colors"):
            if key in profile:
                overrides[key] = {**profile[key], **overrides.get(key, {})}
        require(overrides, "No material parameters selected")
        apply_material_values(material, overrides)
        copy = self.prefab.add(obj, material)
        renderer["m_Materials"][slot] = copy
        original = self.material_donors.get(str(number)) if not file else None
        self.material_donors[str(copy["m_PathID"])] = original or dict(
            donor_renderer=graph.names[transform], donor_slot=slot)

    def palette(self, row, refs):
        bones, poses, names = [], [], []
        for ref in refs:
            donor = self.rows[ref["component"]]
            require(row["transform_ids"][:-1] == donor["transform_ids"][:-1]
                    and row["transform"] == donor["transform"], "Different donor mesh spaces")
            i = ref["index"]
            # A 1.2 alias applies to a slot on the donor, not the output
            # palette. Keep the native transform, hash and bind pose together.
            aliases = (ref["name"], self.bone_aliases.get((ref["component"], i), ref["name"]))
            if self.tolerant and (i >= len(donor["bones"]) or donor["bones"][i]["name"] not in aliases):
                matches = [j for j, b in enumerate(donor["bones"]) if b["name"] in aliases]
                require(len(matches) == 1, f"Missing or ambiguous bone: {ref['name']}")
                i = matches[0]
            bone = donor["bones"][i]
            require(bone["name"] in aliases, f"Bone slot changed: {ref['name']}")
            cab, number = split_id(bone["id"])
            require(cab == self.prefab.name and self.prefab.original.objects[number].class_id == 4,
                    "Bone is not a local Transform")
            mesh_id = donor["mesh_id"]
            if mesh_id not in self.meshes:
                self.meshes[mesh_id] = self.inputs.get(mesh_id, 43).read_typetree()
            mesh = self.meshes[mesh_id]
            bones.append(local(number))
            poses.append(mesh["m_BindPose"][i])
            names.append(mesh["m_BoneNameHashes"][i])
        return bones, poses, names

    def apply(self, choices):
        for choice in choices:
            row = self.rows.get(choice["target"])
            if not row:
                continue
            first = len(self.prefab.added)
            try:
                self.operations.append(self._apply(choice, row))
            except (KeyError, ValueError, IndexError, TypeError, ArithmeticError) as exc:
                if not self.tolerant:
                    raise
                # The receiver is published only at the end of _apply. Drop
                # just this component's unpublished material/mesh objects.
                unused = set(self.prefab.added[first:])
                for n in unused:
                    self.material_donors.pop(str(n), None)
                    self.prefab.pending.pop(n, None)
                    self.prefab.file.objects.pop(n, None)
                del self.prefab.added[first:]
                for table in (self.materials, self.textures):
                    for k in [key for key, ref in table.items() if ref["m_PathID"] in unused]:
                        del table[k]
                self.skipped.append(dict(target=choice["target"], reason=str(exc)))
        return self

    def _apply(self, choice, row):
        _, number = split_id(row["id"])
        op = choice["operation"]
        change = dict(renderer=row["id"], operation=op, target=choice["target"])
        if op == "keep":
            for slot in choice.get("material_overrides", []):
                renderer = self.prefab.edit(number)
                draw = dict(slot, material_component=choice["target"])
                try:
                    index = slot["material_slot"]
                    require(0 <= index < len(renderer["m_Materials"]), "Missing material slot")
                    renderer["m_Materials"][index] = self.material(draw)
                    change.setdefault("slots", []).append(draw)
                except (KeyError, ValueError, IndexError) as exc:
                    if not self.tolerant:
                        raise
                    self.skipped.append(dict(target=choice["target"], reason=str(exc)))
            return change
        renderer = self.prefab.edit(number)
        if op == "hide":
            renderer["m_Enabled"] = False
            return change
        require(op == "replace", "Unsupported operation " + op)
        mesh = self.manifest["meshes"][choice["mesh"]]
        component = self.manifest["target"]["components"][choice["target"]]
        static = row["renderer_kind"] == "static"
        if static:
            cab, index = split_id(row["mesh_filter_id"])
            require(cab == self.prefab.name, "MeshFilter belongs to another prefab")
            receiver = self.prefab.edit(index)
            bones, poses, names = [], [], []
            change["static"] = True
        else:
            receiver = renderer
            if component.get("bind_space"):
                bones, poses, names = package_palette(component, self.rig_id, self.payloads, self.transforms)
            else:
                bones, poses, names = self.palette(row, mesh["bones"])
        src = self.inputs.get(row["mesh_id"], 43)
        tree = src.read_typetree()
        change["mesh"] = choice["mesh"]
        write_mesh(tree, mesh, self.payloads, poses, names)
        change["source_shapes"] = len(tree["m_Shapes"]["channels"])
        materials = [self.material(draw) for draw in mesh["draws"]]
        receiver["m_Mesh"] = self.prefab.add(src, tree)
        if not static:
            renderer["m_Bones"] = bones
            if not change["source_shapes"]:
                renderer["m_BlendShapeWeights"] = []
            renderer["m_DirtyAABB"] = True
        renderer["m_Materials"] = materials
        return change
