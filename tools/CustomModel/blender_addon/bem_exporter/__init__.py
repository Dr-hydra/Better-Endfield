"""Blender exporter for editable BEM projects, motion samples and cloth plans.

The add-on intentionally exports a BEM project, not a final container.  The
portable BEM CLI remains responsible for validation, compression, version
selection and final packaging.  Objects named BEM_C<number> (or carrying the
same ``bem_component_id`` custom property) are exported as replacements.
"""
bl_info = {
    "name": "Better Endfield BEM Exporter",
    "author": "Better Endfield",
    "version": (0, 3, 0),
    "blender": (3, 6, 0),
    "location": "View3D > Sidebar > BEM",
    "category": "Import-Export",
}

import json
import math
import os
import re
import struct
import uuid
from itertools import chain
from pathlib import Path

try:
    import bpy
    from bpy.props import BoolProperty, EnumProperty, FloatProperty, IntProperty, StringProperty
    from bpy_extras.io_utils import ExportHelper
    from mathutils import Matrix
except ImportError:  # Allows syntax checking outside Blender.
    bpy = None


_FORMAT_BYTES = (4, 2, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4)


def _fail(message):
    raise ValueError(message)


def _unit(v):
    length = math.sqrt(sum(x * x for x in v))
    return tuple(x / length for x in v) if length > 1e-12 else (0.0, 0.0, 1.0)


def _dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _oct(n):
    n = _unit(n)
    scale = 1.0 / (abs(n[0]) + abs(n[1]) + abs(n[2]))
    x, y, z = n[0] * scale, n[1] * scale, n[2] * scale
    if z < 0.0:
        x, y = (1.0 - abs(y)) * (1.0 if x >= 0 else -1.0), (1.0 - abs(x)) * (1.0 if y >= 0 else -1.0)
    return x, y


def _encode_tangent(tangent, normal):
    n = _unit(normal)
    r = (n[1] - n[2], n[2] - n[0], n[0] - n[1])
    if math.sqrt(_dot(r, r)) < 1e-6:
        helper = (1.0, 0.0, 0.0) if abs(n[0]) >= 0.9 else (0.0, 1.0, 0.0)
        r = _cross(n, helper)
    r = _unit(r)
    b = _cross(r, n)
    cos_theta = max(-1.0, min(1.0, _dot(tangent, r)))
    sin_theta = max(-1.0, min(1.0, _dot(tangent, b)))
    denom = abs(cos_theta) + abs(sin_theta)
    u = cos_theta / denom if denom > 1e-12 else 1.0
    value = 1.0 - (1.0 - u) / 2.0
    return math.copysign(value, 1.0 if sin_theta == 0.0 else sin_theta)


def _pack_tbn(normal, tangent, bitangent_sign):
    ox, oy = _oct(normal)
    oz = _encode_tangent(tangent, normal)
    def signed10(value):
        return max(-511, min(511, int(round(value * 511.0)))) & 0x3FF
    x, y, z = signed10(ox), signed10(oy), signed10(oz)
    sign = 1 if bitangent_sign >= 0.0 else 0
    return x | (y << 10) | (z << 20) | (1 << 30) | (sign << 31)


def _color_byte(value):
    return max(-128, min(127, int(round((float(value) * 2.0 - 1.0) * 127.0))))


def _catalog(scene):
    path = Path(scene.bem_catalog_path)
    if not path.is_file(): _fail("BEM catalog file does not exist: " + str(path))
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("kind") != "bem-character-catalog": _fail("Selected file is not a BEM character catalog")
    return data


def _components(catalog):
    return [(int(k), v) for k, v in sorted(catalog.get("components", {}).items(), key=lambda x: int(x[0]))]


# Section 15: the exported package must carry the game version baseline that the
# catalog entry declares. Both platform versions plus the `hotfix` counter are
# required even when the package only targets one platform; the versions are
# lookup keys, so their format stays free while the counter is numeric.
_BASELINE_PLATFORMS = ("windows-x64", "android-arm64")
_BASELINE_REQUIRED = _BASELINE_PLATFORMS + ("hotfix",)


def _game_baseline(catalog):
    baseline = catalog.get("game")
    hint = ('catalog needs "game": {"windows-x64": "1.6.3", "android-arm64": "1.6.4", "hotfix": 0}')
    if not isinstance(baseline, dict) or set(baseline) != set(_BASELINE_REQUIRED):
        _fail("Catalog has no complete game baseline; " + hint)
    for key in _BASELINE_PLATFORMS:
        value = baseline[key]
        if not isinstance(value, str) or not value or len(value.encode("utf-8")) > 64 or \
                not all(0x20 <= ord(ch) <= 0x7e for ch in value):
            _fail("Invalid game baseline version in catalog; " + hint)
    hotfix = baseline["hotfix"]
    if isinstance(hotfix, bool) or not (isinstance(hotfix, int) and hotfix >= 0 or
                                       isinstance(hotfix, str) and hotfix.isdigit()):
        _fail("Game baseline hotfix must be a non-negative integer starting at 0; " + hint)
    return dict(baseline)


def _attr_layout(component):
    strides = component.get("strides", [])
    attributes = component.get("attributes", [])
    if strides != [16, 12, 12]:
        _fail("Only the verified 16/12/12 skin layout is supported by this exporter")
    offsets = [0, 0, 0]
    result = []
    for attr in attributes:
        if len(attr) < 4 or attr[1] >= len(_FORMAT_BYTES): _fail("Invalid catalog vertex declaration")
        semantic, fmt, dimension, stream = attr[:4]
        result.append([semantic, fmt, dimension, stream, offsets[stream]])
        offsets[stream] += _FORMAT_BYTES[fmt] * dimension
    if offsets != strides: _fail("Catalog vertex declaration does not match its strides")
    return result


def _bone_weights(obj, vertex, bone_names):
    values = []
    for group in vertex.groups:
        if group.group >= len(obj.vertex_groups): continue
        name = obj.vertex_groups[group.group].name
        if name in bone_names and group.weight > 0.0: values.append((group.weight, bone_names.index(name)))
    if not values: _fail("Vertex has no weight for a target bone: " + obj.name)
    values.sort(reverse=True)
    values = values[:4]
    total = sum(v for v, _ in values)
    values = [(v / total, i) for v, i in values]
    weights = [0, 0, 0, 0]; indices = [0, 0, 0, 0]
    for i, (weight, bone) in enumerate(values): weights[i] = weight; indices[i] = bone
    encoded = [int(round(w * 65535.0)) for w in weights]
    encoded[0] += 65535 - sum(encoded)
    if max(indices) > 255: _fail("Target palette contains a bone index above 255")
    return encoded, indices


def _export_mesh(obj, component):
    if len(obj.material_slots) > 1: _fail("Each exported BEM object currently supports one material slot: " + obj.name)
    mesh = obj.data.copy()
    try:
        mesh.calc_loop_triangles()
        mesh.calc_tangents()
        uv_layer = mesh.uv_layers.active
        if uv_layer is None: _fail("Mesh has no active UV layer: " + obj.name)
        colors = getattr(mesh.color_attributes, "active_color", None)
        bone_names = component.get("bone_names", [])
        vertices0, vertices1, vertices2, indices = bytearray(), bytearray(), bytearray(), []
        for triangle in mesh.loop_triangles:
            for loop_index in triangle.loops:
                loop = mesh.loops[loop_index]
                vertex = mesh.vertices[loop.vertex_index]
                position = vertex.co
                normal = tuple(loop.normal)
                tangent = tuple(loop.tangent)
                packed = _pack_tbn(normal, tangent, loop.bitangent_sign)
                uv = uv_layer.data[loop_index].uv
                color = colors.data[loop_index].color if colors else (0.5, 0.5, 0.5, 0.5)
                weights, bones = _bone_weights(obj, vertex, bone_names)
                vertices0 += struct.pack("<3fI", position.x, position.y, position.z, packed)
                vertices1 += struct.pack("<2f4b", uv.x, uv.y, *[_color_byte(x) for x in color])
                vertices2 += struct.pack("<4H4B", *weights, *bones)
                indices.append(len(indices))
        index_size = 2 if len(indices) <= 65535 else 4
        index_bytes = struct.pack("<" + ("H" if index_size == 2 else "I") * len(indices), *indices)
        return dict(vertex_count=len(indices), index_count=len(indices), index_size=index_size,
                    streams=[vertices0, vertices1, vertices2], indices=index_bytes,
                    attributes=_attr_layout(component), bone_names=bone_names)
    finally:
        bpy.data.meshes.remove(mesh)


def _image_payloads(obj, component, payloads, textures, texture_by_name):
    # Texture replacement is explicit: set image["bem_original_name"] in Blender.
    names = set(component.get("material_textures", [[]])[0] if component.get("material_textures") else [])
    result = []
    for slot in obj.material_slots:
        material = slot.material
        if not material or not material.use_nodes: continue
        for node in material.node_tree.nodes:
            image = getattr(node, "image", None)
            original = image.get("bem_original_name") if image else None
            if not image or not original or original not in names: continue
            if original in texture_by_name:
                result.append(texture_by_name[original]); continue
            width, height = image.size
            if width <= 0 or height <= 0: _fail("Image has no pixel data: " + image.name)
            pixels = list(image.pixels[:])
            raw = bytearray()
            for i in range(0, len(pixels), 4): raw += bytes(max(0, min(255, int(round(x * 255.0)))) for x in pixels[i:i + 4])
            payload = len(payloads); payloads.append(bytes(raw))
            texture = dict(width=width, height=height, mips=1, format=4,
                           srgb=bool(image.get("bem_srgb", True)), original_name=original, payload=payload)
            if image.get("bem_semantic") == "normal":
                texture["semantic"] = "normal"
                texture["normal_encoding"] = image.get("bem_normal_encoding", "xyz-unorm")
            texture_by_name[original] = len(textures); textures.append(texture); result.append(texture_by_name[original])
    return result


def export_scene(scene):
    catalog = _catalog(scene)
    character = scene.bem_character_id or catalog.get("character_id")
    if character != catalog.get("character_id"): _fail("Scene character does not match catalog")
    out = Path(scene.bem_output_directory).resolve()
    project_root = out / (scene.bem_project_name or (character + "-bem"))
    project_root.mkdir(parents=True, exist_ok=True)
    payload_root = project_root / "payloads"; payload_root.mkdir(exist_ok=True)
    payloads, meshes, textures, replacements = [], [], [], {}
    texture_by_name = {}
    by_id = dict(_components(catalog))
    for obj in scene.objects:
        component_id = obj.get("bem_component_id")
        match = re.fullmatch(r"BEM_C(\d+)(?:_.*)?", obj.name)
        if component_id is None and match: component_id = int(match.group(1))
        if component_id is None: continue
        component_id = int(component_id)
        if component_id not in by_id: _fail("Unknown BEM component: " + str(component_id))
        component = by_id[component_id]
        data = _export_mesh(obj, component)
        texture_ids = _image_payloads(obj, component, payloads, textures, texture_by_name)
        mesh_id = len(meshes)
        stream_ids = []
        for raw in data["streams"]:
            stream_ids.append(len(payloads)); payloads.append(raw)
        index_id = len(payloads); payloads.append(data["indices"])
        mesh = dict(vertex_count=data["vertex_count"], index_count=data["index_count"], index_size=data["index_size"],
                    streams=[dict(stride=s, payload=p) for s, p in zip(data["strides"] if "strides" in data else [16, 12, 12], stream_ids)],
                    indices=index_id, attributes=data["attributes"],
                    bones=[dict(component=component_id, index=i, name=name) for i, name in enumerate(data["bone_names"])],
                    draws=[dict(start=0, count=data["index_count"], material_component=component_id, material_slot=0,
                                material_name=(component.get("materials") or [""])[0], textures=texture_ids)])
        meshes.append(mesh); replacements[component_id] = dict(target=component_id, operation="replace", mesh=mesh_id)
    if not replacements: _fail("No BEM_C<number> objects were found")
    target_components = []
    for component_id, component in _components(catalog):
        target_components.append(dict(id=component_id, mesh_name=component["mesh_name"],
                                      original_index_count=component["original_index_count"],
                                      bone_names=component.get("bone_names", []), materials=component.get("materials", [])))
    manifest = dict(schema=1, package_id=scene.bem_package_id or "creator." + uuid.uuid4().hex,
                    name=scene.bem_package_name or project_root.name, author=scene.bem_package_author or "未填写",
                    version=scene.bem_package_version or "1.0.0",
                    game_baseline=_game_baseline(catalog),
                    required_capabilities=["native-materials", "palette-u8", "indices-u32", "fixed-appearances"],
                    target=dict(character_id=character, platform="windows-x64", profile_id=catalog.get("profile_id", ""),
                                revision=catalog.get("revision", ""), snapshot=catalog.get("source_snapshot", {}).get("manifest_version", ""),
                                world_resource=catalog["world_resource"], ui_resource=catalog["ui_resource"], components=target_components),
                    meshes=meshes, textures=textures, default_appearance_id="default",
                    appearances=[dict(id="default", name="Default", components=[replacements.get(i, dict(target=i, operation="keep"))
                                                                                     for i, _ in _components(catalog)])])
    options_text = scene.bem_option_groups_json.strip()
    rules_text = scene.bem_component_rules_json.strip()
    if options_text:
        options = json.loads(options_text)
        if not isinstance(options, list): _fail("Option groups JSON must be an array")
        if rules_text:
            rules = json.loads(rules_text)
        else:
            rules = []
            for i, _ in _components(catalog):
                candidate = dict(replacements.get(i, dict(target=i, operation="keep")))
                candidate.pop("target", None)
                rules.append(dict(target=i, candidates=[candidate]))
        if not isinstance(rules, list): _fail("Component rules JSON must be an array")
        manifest.pop("default_appearance_id", None); manifest.pop("appearances", None)
        manifest["option_groups"] = options; manifest["component_rules"] = rules
        if scene.bem_selection_constraints_json.strip():
            constraints = json.loads(scene.bem_selection_constraints_json)
            if not isinstance(constraints, list): _fail("Selection constraints JSON must be an array")
            manifest["selection_constraints"] = constraints
    names = []
    for index, raw in enumerate(payloads):
        name = f"payloads/{index:04d}.bin"; (project_root / name).write_bytes(raw); names.append(name)
    (project_root / "project.json").write_text(json.dumps(dict(manifest=manifest, payload_files=names), ensure_ascii=False, indent=2), encoding="utf-8")
    deformation_path = ""
    if scene.bem_deformations_path:
        source_deformation = Path(scene.bem_deformations_path).resolve()
        if not source_deformation.is_file(): _fail("BEM deformation file does not exist: " + str(source_deformation))
        target_deformation = project_root / source_deformation.name
        target_deformation.write_bytes(source_deformation.read_bytes())
        deformation_path = target_deformation.name
    task = dict(schema=1, kind="bem-export-task", mode="pack", source="project.json", output="dist/" + project_root.name + ".bem",
                report="reports/build.json", package=dict(id=manifest["package_id"], name=manifest["name"], author=manifest["author"], version=manifest["version"]))
    if deformation_path: task["deformations"] = deformation_path
    (project_root / "export.bemproj.json").write_text(json.dumps(task, ensure_ascii=False, indent=2), encoding="utf-8")
    return str(project_root / "export.bemproj.json")


class BEM_OT_export_project(bpy.types.Operator):
    bl_idname = "bem.export_project"
    bl_label = "Export BEM project"
    bl_options = {"REGISTER", "UNDO"}
    def execute(self, context):
        try:
            path = export_scene(context.scene)
            self.report({"INFO"}, "BEM project exported: " + path)
            return {"FINISHED"}
        except Exception as error:
            self.report({"ERROR"}, str(error)); return {"CANCELLED"}


def _motion_armature(context):
    active = context.active_object
    if active and active.type == "ARMATURE" and active.mode in {"POSE", "OBJECT"} and active.select_get():
        return active
    selected = [obj for obj in context.selected_objects
                if obj.type == "ARMATURE" and obj.mode in {"POSE", "OBJECT"}]
    return selected[0] if len(selected) == 1 else None


def _pose_selection(armature):
    # Blender 5 stores the selection on PoseBone. Older rigs expose it on Bone.
    if armature.mode != "POSE":
        return []
    return [p for p in armature.pose.bones if getattr(p, "select", getattr(p.bone, "select", False))]


def _motion_paths(armature, scene, selected=None):
    mapping = {}
    if scene.bem_motion_map:
        with open(bpy.path.abspath(scene.bem_motion_map), encoding="utf-8-sig") as stream:
            mapping = json.load(stream)
        if not isinstance(mapping, dict):
            _fail("Bone map JSON must be an object mapping Blender names to relative game paths")

    def relative(value):
        if (not isinstance(value, str) or "\\" in value or "\0" in value or re.match(r"^[A-Za-z]:", value)
                or any(part in ("", ".", "..") for part in value.split("/"))):
            _fail(f"Invalid relative Prefab bone path {value!r}")
        return value

    prefix = relative(scene.bem_motion_prefix) if scene.bem_motion_prefix else ""
    paths = {}

    def path_of(bone):
        if bone.name in paths:
            return paths[bone.name]
        if bone.name in mapping:
            path = relative(mapping[bone.name])
        else:
            parent = path_of(bone.parent) if bone.parent else prefix
            path = relative(f"{parent}/{bone.name}" if parent else bone.name)
        paths[bone.name] = path
        return path

    if selected is None and scene.bem_motion_selected:
        selected = _pose_selection(armature)
    chosen = {}
    for bone in selected or armature.pose.bones:
        path = path_of(bone)
        if path in chosen:
            _fail(f"Both {chosen[path]} and {bone.name} map to {path}")
        chosen[path] = bone.name
    if not chosen:
        _fail("The selected armature has no bones")
    return chosen


def _rig_space(scene):
    meters = scene.bem_motion_units or scene.unit_settings.scale_length
    # x,y,z -> x,z,y is its own inverse. Conjugate to change both local bases.
    swap = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
    return meters, swap if scene.bem_motion_basis == "BLENDER" else None


def _write_json(output, data, *, pretty=False):
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(output.name + "." + uuid.uuid4().hex + ".tmp")
    try:
        with temporary.open("x", encoding="utf-8") as stream:
            json.dump(data, stream, ensure_ascii=False, allow_nan=False,
                      indent=2 if pretty else None, separators=None if pretty else (",", ":"))
        os.replace(temporary, output)
    finally:
        temporary.unlink(missing_ok=True)


def _motion_frames(scene):
    if scene.bem_motion_custom:
        start, end = scene.bem_motion_start, scene.bem_motion_end
    elif scene.use_preview_range:
        start, end = scene.frame_preview_start, scene.frame_preview_end
    else:
        start, end = scene.frame_start, scene.frame_end
    if end < start:
        _fail("Motion end frame must be at or after the start frame")
    # Always include the last frame, even when the step does not divide the range.
    return start, end, chain(range(start, end, scene.bem_motion_step), (end,))


def _editable_rig_channels(armature):
    # Returning to the old frame alone discards unkeyed edits on animated
    # channels. Preserve every pose bone, including unselected IK controls.
    for target in chain((armature,), armature.pose.bones):
        rotation = {"QUATERNION": "rotation_quaternion", "AXIS_ANGLE": "rotation_axis_angle"}.get(
            target.rotation_mode, "rotation_euler")
        channels = ["location", rotation, "scale"]
        if target == armature:
            channels.extend(("delta_location", "delta_rotation_euler", "delta_rotation_quaternion", "delta_scale"))
        for key in channels:
            if not target.is_property_readonly(key):
                yield target, key, tuple(getattr(target, key))


def sample_motion(context, armature):
    """Sample the evaluated local pose, including the rest transform and constraints."""
    scene = context.scene
    start, end, frames = _motion_frames(scene)
    chosen = _motion_paths(armature, scene)
    meters, swap = _rig_space(scene)
    samples = {path: [] for path in chosen}
    previous = {}
    sheared = set()
    saved = scene.frame_current, scene.frame_subframe
    rig_channels = list(_editable_rig_channels(armature))
    try:
        for frame in frames:
            scene.frame_set(frame)
            pose = armature.evaluated_get(context.evaluated_depsgraph_get()).pose
            t = (frame - start) / (end - start) if end != start else 0.0
            for path, name in chosen.items():
                bone = pose.bones[name]
                try:
                    local = bone.parent.matrix.inverted() @ bone.matrix if bone.parent else bone.matrix.copy()
                except ValueError as exc:
                    raise ValueError(f"Cannot invert the parent of {name} at frame {frame}") from exc
                if swap is not None:
                    local = swap @ local @ swap
                position, rotation, scale = local.decompose()
                rotation.normalize()
                if (rotation.dot(previous[path]) if path in previous else rotation.w) < 0:
                    rotation.negate()
                previous[path] = rotation
                # A non-uniformly scaled parent can introduce shear. Preserve
                # its closest TRS and tell the creator which bones were affected.
                if path not in sheared:
                    rebuilt = Matrix.LocRotScale(position, rotation, scale)
                    if any(not math.isclose(local[r][c], rebuilt[r][c], abs_tol=1e-5, rel_tol=1e-5)
                           for r in range(3) for c in range(3)):
                        sheared.add(path)
                samples[path].append(dict(t=t, position=list(position * meters),
                                          rotation=[rotation.x, rotation.y, rotation.z, rotation.w],
                                          scale=list(scale)))
    finally:
        scene.frame_set(saved[0], subframe=saved[1])
        changed = False
        for target, key, value in rig_channels:
            if tuple(getattr(target, key)) != value:
                setattr(target, key, value)
                changed = True
        if changed:
            context.view_layer.update()
    metadata = dict(start_frame=start, end_frame=end, step=scene.bem_motion_step,
                    fps=scene.render.fps / scene.render.fps_base, source_basis=scene.bem_motion_basis,
                    meters_per_unit=meters, coordinate_system="unity-y-up-left-handed")
    if sheared:
        metadata["approximated_shear"] = sorted(sheared)
    return dict(bones=samples, metadata=metadata)


class BEM_OT_export_motion(bpy.types.Operator, ExportHelper):
    bl_idname = "bem.export_motion"
    bl_label = "Export motion samples"
    bl_description = "Export the active rig's evaluated local pose for BEM motion-delta"
    filename_ext = ".json"
    filter_glob: StringProperty(default="*.json", options={"HIDDEN"})

    @classmethod
    def poll(cls, context):
        if not _motion_armature(context):
            cls.poll_message_set("Select one armature in Object or Pose Mode")
            return False
        return True

    def invoke(self, context, event):
        armature = _motion_armature(context)
        directory = context.scene.bem_output_directory or "//"
        self.filepath = os.path.join(bpy.path.abspath(directory), bpy.path.clean_name(armature.name) + ".motion.json")
        return super().invoke(context, event)

    def execute(self, context):
        try:
            if not self.filepath:
                _fail("Choose a JSON file for motion samples")
            output = Path(bpy.path.ensure_ext(bpy.path.abspath(self.filepath), self.filename_ext))
            mapping = context.scene.bem_motion_map
            if mapping and output.resolve() == Path(bpy.path.abspath(mapping)).resolve():
                _fail("Choose an output separate from the bone map")
            armature = _motion_armature(context)
            if armature.data.pose_position == "REST":
                self.report({"WARNING"}, "The armature is in Rest Position. Animation may be static.")
            result = sample_motion(context, armature)
            _write_json(output, result)
            sheared = result["metadata"].get("approximated_shear", [])
            if sheared:
                self.report({"WARNING"}, f"Approximated shear on {len(sheared)} bones. See JSON metadata.")
            bones = result["bones"]
            self.report({"INFO"}, f"Exported {len(bones)} bone tracks to {output}")
            return {"FINISHED"}
        except Exception as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}


def _cloth_input(scene):
    """Read an optional unpacked project, ZIP manifest or earlier plan."""
    if not scene.bem_cloth_source:
        return {}, {"version": 1, "entries": []}
    with open(bpy.path.abspath(scene.bem_cloth_source), encoding="utf-8-sig") as stream:
        source = json.load(stream)
    manifest = source.get("manifest", source)
    if "entries" in manifest:
        target, plan = {}, manifest
    elif "target" in manifest or "prefab_plan" in manifest:
        target = manifest.get("target", {})
        plan = manifest.get("prefab_plan", {"version": 1, "entries": []})
    else:
        _fail("Choose project.json, manifest.json or a Prefab plan")
    if plan.get("version") != 1 or not isinstance(plan.get("entries"), list):
        _fail("Expected a version 1 Prefab plan")
    return target, plan


def _cloth_resource(target, role):
    suffix = "_postmodel" if role == "world" else "_uimodel"
    name = target.get(role + "_resource") or (target["character_id"] + suffix if target.get("character_id") else "")
    resources = target.get("resources", [])
    if not resources:
        return role, name
    matches = ([r for r in resources if r["id"] == role] or [r for r in resources if r["name"] == name]
               or [r for r in resources if r["name"].endswith(suffix)])
    if len(matches) != 1:
        return None, None
    return matches[0]["id"], matches[0]["name"]


def _cloth_paths(skeleton, entries, resource):
    """Index full paths in this resource only, including forward parent IDs."""
    existing, anchors, aliases = set(), set(), {}
    for node in skeleton.get("nodes", []):
        existing.add(node["path"])
        if node.get("source_path"):
            existing.add(node["source_path"])
            anchors.add(node["source_path"])
        if node.get("source_path") or node.get("driver", {}).get("mode") != "identity":
            anchors.add(node["path"])
    pending = [n for entry in entries for n in entry.get("nodes", [])]
    pending.extend(op for entry in entries for op in entry.get("operations", [])
                   if op.get("op") in ("create", "copy") and op.get("name"))
    ids = {node.get("id") for node in pending if node.get("id")}
    while pending:
        deferred = []
        for node in pending:
            parent = node.get("parent") or ""
            if parent in ids and parent not in aliases:
                deferred.append(node)
                continue
            parent = aliases.get(parent, parent).strip("/")
            if parent in (".", resource):
                parent = ""
            if resource:
                parent = parent.removeprefix(resource + "/")
            path = parent + "/" + node["name"] if parent else node["name"]
            existing.add(path)
            if node.get("id"):
                aliases[node["id"]] = path
        if len(deferred) == len(pending):
            break
        pending = deferred
    return existing, anchors, aliases


def _cloth_node(bone, path, node_id, meters, swap):
    # matrix_local is the rest pose in armature space, independent of the
    # displayed frame, constraint state and uncommitted pose adjustments.
    rest = bone.parent.matrix_local.inverted() @ bone.matrix_local if bone.parent else bone.matrix_local.copy()
    if swap is not None:
        rest = swap @ rest @ swap
    position, rotation, scale = rest.decompose()
    rotation.normalize()
    if rotation.w < 0:
        rotation.negate()
    parent, _, name = path.rpartition("/")
    return dict(id=node_id, parent=parent, name=name, position=list(position * meters),
                rotation=[rotation.x, rotation.y, rotation.z, rotation.w], scale=list(scale))


def cloth_plan(context, armature):
    scene = context.scene
    selected = _pose_selection(armature)
    if not selected:
        _fail("Select one or more bone chains in Pose Mode")
    chosen = _motion_paths(armature, scene, selected)
    target, plan = _cloth_input(scene)
    meters, swap = _rig_space(scene)
    group_id = scene.bem_cloth_id.strip() or "swing"
    roles = ("world", "ui") if scene.bem_cloth_target == "both" else (scene.bem_cloth_target,)
    added, chains, notices = 0, 0, []
    for role in roles:
        key, resource = _cloth_resource(target, role)
        if not key:
            notices.append(f"No unique {role} resource in this manifest")
            continue
        entries = [e for e in plan["entries"] if e["target"] in (key, resource)]
        rigs = target.get("skeletons", {})
        existing, anchors, aliases = _cloth_paths(rigs.get(key, rigs.get(resource, {})), entries, resource)
        bones = {p.removeprefix(resource + "/") if resource else p: armature.data.bones[n]
                 for p, n in chosen.items()}
        if len(bones) != len(chosen):
            _fail(f"Duplicate relative {role} bone path")
        paths = {bone.name: p for p, bone in bones.items()}
        for path, bone in bones.items():
            if bone.parent and bone.parent.name in paths and path.rpartition("/")[0] != paths[bone.parent.name]:
                _fail(f"Mapped {path} does not follow its selected parent {paths[bone.parent.name]}")
        # Native and animation-driven nodes can anchor a chain but must not
        # become its moving roots. Keep a selected fork static and start
        # independent chains at its children, as the native preset is linear.
        active = set(bones) - anchors
        children = {}
        for path in active:
            children.setdefault(path.rpartition("/")[0], []).append(path)
        forks = [path for path, branch in children.items() if len(branch) > 1 and path in active]
        if forks:
            notices.append(f"{role}: kept {len(forks)} selected forks static")
        for path in forks:
            while path in active:
                active.remove(path)
                path = path.rpartition("/")[0]
        roots = sorted(p for p in active if p.rpartition("/")[0] not in active)
        if not scene.bem_cloth_roots_only:
            count = len(roots)
            roots = [p for p in roots if p in existing or children.get(p)]
            if roots and count != len(roots):
                notices.append(f"{role}: skipped {count - len(roots)} new roots with no selected children")
        if not roots:
            notices.append(f"No independent {role} chain. Select at least two new bones or an existing chain root.")
            continue
        match = next(((e, g) for e in entries for g in e.get("cloth", []) if g["id"] == group_id), None)
        if match:
            entry, group = match
        else:
            identifier = f"cloth.{role}.{group_id}"
            if any(e["id"] == identifier for e in plan["entries"]):
                _fail(f"Entry ID {identifier} already exists. Choose a different group ID.")
            group = {"id": group_id}
            entry = dict(id=identifier, target=key, cloth=[group])
            plan["entries"].append(entry)
        group.update(roots=roots, preset=scene.bem_cloth_preset)
        chains += len(roots)
        if scene.bem_cloth_roots_only:
            continue
        serial = 0
        for path in sorted(bones, key=lambda p: (p.count("/"), p)):
            if path in existing or not any(path == r or path.startswith(r + "/") or r.startswith(path + "/")
                                          for r in roots):
                continue
            serial += 1
            while (node_id := f"{entry['id']}.bone.{serial}") in aliases:
                serial += 1
            node = _cloth_node(bones[path], path, node_id, meters, swap)
            entry.setdefault("nodes", []).append(node)
            added += 1
    if not chains:
        _fail(notices[-1])
    return plan, added, chains, notices


class BEM_OT_export_cloth(bpy.types.Operator, ExportHelper):
    bl_idname = "bem.export_cloth"
    bl_label = "Export cloth plan"
    bl_description = "Export selected rest-pose chains for the game's native bone solver"
    filename_ext = ".json"
    filter_glob: StringProperty(default="*.json", options={"HIDDEN"})

    @classmethod
    def poll(cls, context):
        rig = _motion_armature(context)
        if not rig or rig.mode != "POSE":
            cls.poll_message_set("Select one armature in Pose Mode")
            return False
        return True

    def invoke(self, context, event):
        scene = context.scene
        directory = bpy.path.abspath(scene.bem_output_directory or "//")
        name = bpy.path.clean_name(_motion_armature(context).name + "." + scene.bem_cloth_target)
        self.filepath = os.path.join(directory, name + ".cloth.json")
        return super().invoke(context, event)

    def execute(self, context):
        try:
            if not self.filepath:
                _fail("Choose a JSON file for the cloth plan")
            output = Path(bpy.path.ensure_ext(bpy.path.abspath(self.filepath), self.filename_ext))
            for source in (context.scene.bem_motion_map, context.scene.bem_cloth_source):
                if source and output.resolve() == Path(bpy.path.abspath(source)).resolve():
                    _fail("Keep the exported plan separate from the source JSON and bone map")
            plan, added, chains, notices = cloth_plan(context, _motion_armature(context))
            _write_json(output, plan, pretty=True)
            for note in notices:
                self.report({"WARNING"}, note)
            self.report({"INFO"}, f"Exported {chains} chains and {added} new nodes to {output}")
            return {"FINISHED"}
        except Exception as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}


class BEM_PT_exporter(bpy.types.Panel):
    bl_label = "BEM Exporter"
    bl_idname = "BEM_PT_exporter"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "BEM"
    def draw(self, context):
        layout = self.layout; scene = context.scene
        layout.prop(scene, "bem_catalog_path"); layout.prop(scene, "bem_character_id")
        layout.prop(scene, "bem_output_directory"); layout.prop(scene, "bem_project_name")
        layout.prop(scene, "bem_package_id"); layout.prop(scene, "bem_package_name")
        layout.prop(scene, "bem_package_author"); layout.prop(scene, "bem_package_version")
        layout.prop(scene, "bem_option_groups_json"); layout.prop(scene, "bem_component_rules_json")
        layout.prop(scene, "bem_selection_constraints_json"); layout.prop(scene, "bem_deformations_path")
        layout.operator(BEM_OT_export_project.bl_idname)
        rig = layout.box()
        rig.label(text="BEM 2.0 • Rig coordinates", icon="ARMATURE_DATA")
        rig.prop(scene, "bem_motion_basis")
        rig.prop(scene, "bem_motion_units")
        rig.prop(scene, "bem_motion_prefix")
        rig.prop(scene, "bem_motion_map")
        cloth = layout.box()
        cloth.label(text="Bone physics", icon="BONE_DATA")
        cloth.prop(scene, "bem_cloth_source")
        cloth.prop(scene, "bem_cloth_target")
        cloth.prop(scene, "bem_cloth_id")
        cloth.prop(scene, "bem_cloth_preset")
        cloth.prop(scene, "bem_cloth_roots_only")
        cloth.operator(BEM_OT_export_cloth.bl_idname, icon="EXPORT")
        motion = layout.box()
        motion.label(text="Motion samples", icon="ACTION")
        motion.prop(scene, "bem_motion_selected")
        motion.prop(scene, "bem_motion_custom")
        if scene.bem_motion_custom:
            row = motion.row(align=True)
            row.prop(scene, "bem_motion_start")
            row.prop(scene, "bem_motion_end")
        else:
            start, end = ((scene.frame_preview_start, scene.frame_preview_end) if scene.use_preview_range
                          else (scene.frame_start, scene.frame_end))
            source = "Preview range" if scene.use_preview_range else "Timeline"
            motion.label(text=f"{source} {start} – {end}")
        motion.prop(scene, "bem_motion_step")
        motion.operator(BEM_OT_export_motion.bl_idname, icon="EXPORT")


_CLASSES = (BEM_OT_export_project, BEM_OT_export_motion, BEM_OT_export_cloth, BEM_PT_exporter)


def register():
    if bpy is None: return
    for cls in _CLASSES: bpy.utils.register_class(cls)
    bpy.types.Scene.bem_catalog_path = StringProperty(name="Catalog JSON", subtype="FILE_PATH")
    bpy.types.Scene.bem_character_id = StringProperty(name="Character ID")
    bpy.types.Scene.bem_output_directory = StringProperty(name="Output directory", subtype="DIR_PATH")
    bpy.types.Scene.bem_project_name = StringProperty(name="Project name", default="bem-project")
    bpy.types.Scene.bem_package_id = StringProperty(name="Package ID")
    bpy.types.Scene.bem_package_name = StringProperty(name="Package name", default="Blender Outfit")
    bpy.types.Scene.bem_package_author = StringProperty(name="Author", default="Author")
    bpy.types.Scene.bem_package_version = StringProperty(name="Version", default="1.0.0")
    bpy.types.Scene.bem_option_groups_json = StringProperty(name="Option groups JSON", default="")
    bpy.types.Scene.bem_component_rules_json = StringProperty(name="Component rules JSON", default="")
    bpy.types.Scene.bem_selection_constraints_json = StringProperty(name="Selection constraints JSON", default="")
    bpy.types.Scene.bem_deformations_path = StringProperty(name="BEM 1.3 deformation JSON", subtype="FILE_PATH")
    bpy.types.Scene.bem_motion_selected = BoolProperty(name="Prefer selected pose bones", default=True,
        description="If no bones are selected, sample the whole armature")
    bpy.types.Scene.bem_motion_custom = BoolProperty(name="Custom frame range", default=False)
    bpy.types.Scene.bem_motion_start = IntProperty(name="Start", default=1, min=-1048574, max=1048574)
    bpy.types.Scene.bem_motion_end = IntProperty(name="End", default=250, min=-1048574, max=1048574)
    bpy.types.Scene.bem_motion_step = IntProperty(name="Frame step", default=1, min=1)
    bpy.types.Scene.bem_motion_basis = EnumProperty(name="Local axes", items=(
        ("BLENDER", "Blender Z up", "Blender +Y forward, +Z up. Swap Y and Z for Unity"),
        ("UNITY", "Unity Y up", "Local matrices already use Unity axes. Keep them unchanged")))
    bpy.types.Scene.bem_motion_units = FloatProperty(name="Meters per unit", default=0, min=0, precision=5,
        description="0 uses the scene unit scale. Set 1 when positions already use meters")
    bpy.types.Scene.bem_motion_prefix = StringProperty(name="Path prefix",
        description="Optional target path before the first bone, relative to the Prefab root")
    bpy.types.Scene.bem_motion_map = StringProperty(name="Bone map JSON", subtype="FILE_PATH",
        description="Optional JSON object mapping Blender bone names to full relative paths")
    bpy.types.Scene.bem_cloth_source = StringProperty(name="Base JSON", subtype="FILE_PATH",
        description="Optional project.json, manifest.json or plan. Reuse its skeleton and keep existing entries")
    bpy.types.Scene.bem_cloth_target = EnumProperty(name="Target", items=(
        ("world", "World", "In-world model"), ("ui", "UI", "Character detail model"),
        ("both", "World + UI", "Same selection with separate paths and skeleton checks for each model")))
    bpy.types.Scene.bem_cloth_id = StringProperty(name="Group ID", default="swing",
        description="Use a new ID for a separate group. A matching group keeps its other settings")
    bpy.types.Scene.bem_cloth_preset = EnumProperty(name="Preset", default="accessory", items=(
        ("accessory", "Accessory", ""), ("long_hair", "Long hair", ""), ("short_hair", "Short hair", ""),
        ("tail", "Tail", ""), ("skirt", "Skirt", ""), ("cloth", "Cloth", "")))
    bpy.types.Scene.bem_cloth_roots_only = BoolProperty(name="Roots only",
        description="Reference existing chains without adding any bone nodes")


def unregister():
    if bpy is None: return
    for name in ("bem_catalog_path", "bem_character_id", "bem_output_directory", "bem_project_name",
                 "bem_package_id", "bem_package_name", "bem_package_author", "bem_package_version",
                 "bem_option_groups_json", "bem_component_rules_json", "bem_selection_constraints_json",
                 "bem_deformations_path", "bem_motion_selected", "bem_motion_custom",
                 "bem_motion_start", "bem_motion_end", "bem_motion_step", "bem_motion_basis",
                 "bem_motion_units", "bem_motion_prefix", "bem_motion_map", "bem_cloth_source",
                 "bem_cloth_target", "bem_cloth_id", "bem_cloth_preset", "bem_cloth_roots_only"):
        if hasattr(bpy.types.Scene, name): delattr(bpy.types.Scene, name)
    for cls in reversed(_CLASSES): bpy.utils.unregister_class(cls)


if __name__ == "__main__" and bpy is not None:
    register()
