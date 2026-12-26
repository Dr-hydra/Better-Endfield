"""Compile bone-chain, curve and collider declarations into native solver components."""
import zlib

import numpy as np

from .archive import local, pointers, require, split_id


def cleared(value):
    """Drop source topology, selection points and cached build results, including hidden PPtrs."""
    if isinstance(value, dict):
        return {k: cleared(v) for k, v in value.items()}
    return type(value)()


def _template(prefab, root):
    matches = []
    for obj in prefab.original.objects.values():
        if obj.class_id != 114:
            continue
        tree = obj.read_typetree()
        cfg = tree.get("serializeData", {})
        if (cfg.get("clothType") == 1 and cfg.get("connectionMode") == 0
                and "serializeData2" in tree and local(root) in cfg["rootBones"]):
            matches.append((obj, tree))
    require(len(matches) <= 1, "Multiple physics owners of the requested chain")
    return matches[0] if matches else None


def add_chain(assembly, name):
    """Test on an explicit chain only. Never infer additional physics from an old BEM."""
    prefab = assembly.prefab
    source = {bone["id"]: bone["path"] for row in assembly.rows.values() for bone in row["bones"]
              if bone["name"] == name and bone.get("path")}
    require(len(source) == 1, f"Expected a unique weighted chain root: {name}")
    identity, source_path = next(iter(source.items()))
    root = split_id(identity)[1]
    mapping, report = clone_chain(prefab, root, name, source_path)
    if not mapping:
        return report
    remaps = []
    for change in assembly.operations:
        if change["operation"] != "replace" or change.get("static"):
            continue
        renderer = prefab.edit(split_id(change["renderer"])[1])
        mesh = prefab.edit(renderer["m_Mesh"]["m_PathID"])
        bm = assembly.manifest["meshes"][change["mesh"]]
        skin = bm["streams"][2]
        weights = assembly.payloads[skin["payload"]]
        for slot, bone in enumerate(renderer["m_Bones"]):
            pair = mapping.get(bone["m_PathID"])
            if not pair:
                continue
            require(skin["stride"] == 12, "The chain probe expects packed four-weight skin")
            ids = np.frombuffer(weights, "u1").reshape(-1, 12)[:, 8:]
            nonzero = np.frombuffer(weights, "<u2").reshape(-1, 6)[:, :4] > 0
            count = int(np.any((ids == slot) & nonzero, axis=1).sum())
            renderer["m_Bones"][slot] = pair[0]
            mesh["m_BoneNameHashes"][slot] = pair[1]
            remaps.append(dict(renderer=change["renderer"], slot=slot, path=pair[2],
                               transform=pair[0]["m_PathID"], weighted_vertices=count))
    require(any(r["weighted_vertices"] and r["transform"] != mapping[root][0]["m_PathID"]
                for r in remaps), "The new chain has no weighted moving bones")
    report["remaps"] = remaps
    return report


def clone_chain(prefab, root, name, source_path):
    """Assemble a native group independently of the renderer that will consume it."""
    original = prefab.original.objects
    template = _template(prefab, root)
    if not template:
        return {}, {"status": "no_matching_template", "root": name}
    obj, cloth = template
    cfg = cloth["serializeData"]
    # Only the original collider references may be shared by the additional component.
    require(not any(list(pointers(v)) for k, v in cfg.items()
                    if k not in ("rootBones", "ignoreFromRootBones", "colliderCollisionConstraint")),
            "Template has additional transform dependencies")
    parent = original[root].read_typetree()["m_Father"]["m_PathID"]
    relative = source_path.split("/", 1)[1].rsplit("/", 1)[0]
    clone_parent = parent
    node = root
    mapping = {}
    while node:
        require(node not in mapping, "Cyclic transform chain")
        children = original[node].read_typetree()["m_Children"]
        require(len(children) <= 1, "Select an unbranched example chain")
        label = f"BE_Probe_{name}_{len(mapping):02d}"
        ref, _ = prefab.clone_node(node, clone_parent, label)
        relative += "/" + label
        # Unity's existing bone path identifier, not an output file digest.
        mapping[node] = (ref, zlib.crc32(relative.encode("utf-8")), relative)
        clone_parent = ref["m_PathID"]
        node = children[0]["m_PathID"] if children else 0

    nodes = [v[0]["m_PathID"] for v in mapping.values()]
    attached = _attach(prefab, obj, cloth, "BE_Probe_Cloth", [nodes], selection_from_donor=True)
    return mapping, dict(attached, status="assembled", root=name, nodes=nodes)


def _rest(prefab, number, cache):
    """Read both native and newly authored transforms in the same prefab space."""
    if number in cache:
        return cache[number]
    t = prefab.pending.get(number)
    if t is None:
        t = prefab.original.objects[number].read_typetree()
    x, y, z, w = (t["m_LocalRotation"][c] for c in "xyzw")
    vector = lambda key: [t[key][c] for c in "xyz"]
    axis = np.array([x, y, z])
    cross = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    rot = np.eye(3) + 2 * (w*cross + cross@cross) / (w*w + axis@axis)
    local_matrix = np.eye(4)
    local_matrix[:3, :3] = rot @ np.diag(vector("m_LocalScale"))
    local_matrix[:3, 3] = vector("m_LocalPosition")
    cache[number] = _rest(prefab, t["m_Father"]["m_PathID"], cache) @ local_matrix
    return cache[number]


def _selection(prefab, host, chains, source=None):
    """Build selection points in host space. Never import a donor's unrelated branches."""
    cache = {0: np.eye(4)}
    inverse = np.linalg.inv(_rest(prefab, host, cache))
    positions, attributes, longest = [], [], 0.
    for chain in chains:
        line = np.array([(inverse @ _rest(prefab, node, cache))[:3, 3] for node in chain])
        if not np.isfinite(line).all() or len(line) < 2:
            return None
        longest = max(longest, float(np.max(np.linalg.norm(np.diff(line, axis=0), axis=1))))
        positions.extend(dict(zip("xyz", map(float, pos))) for pos in line)
        attributes.extend({"Value": 1 if i == 0 else 2} for i in range(len(line)))
    if source is not None:
        # The native order is not the order of rootBones. Match a complete,
        # unambiguous spatial subset; otherwise leave auto selection to the game.
        old = source.get("positions", [])
        old_flags = source.get("attributes", [])
        if not old or len(old) != len(old_flags):
            return None
        def xyz(rows):
            return np.array([[p[c] for c in "xyz"] for p in rows])
        near = np.linalg.norm(xyz(positions)[:, None] - xyz(old)[None, :], axis=-1) < 1.e-5
        if not (near.sum(axis=1) == 1).all() or (near.sum(axis=0) > 1).any():
            return None
        order = near.argmax(axis=1)
        positions = [old[i] for i in order]
        attributes = [old_flags[i] for i in order]
    return dict(positions=positions, attributes=attributes, maxConnectionDistance=longest, userEdit=1)


def _attach(prefab, obj, cloth, label, chains, selection_from_donor=False):
    config = cloth["serializeData"]
    # Keep the new host in exactly the donor's transform space. Do not attach
    # the component to any transform its own solver will write.
    host = prefab.original.objects[cloth["m_GameObject"]["m_PathID"]].read_typetree()
    tr = host["m_Component"][0]["component"]["m_PathID"]
    parent = prefab.original.objects[tr].read_typetree()["m_Father"]["m_PathID"]
    previous = cloth["serializeData2"]
    fresh = cleared(previous)
    points = _selection(prefab, tr, chains, previous.get("selectionData", {}) if selection_from_donor else None)
    if points and "selectionData" in fresh:
        fresh["selectionData"].update(points)
    _, go = prefab.clone_node(tr, parent, label)
    config.update(rootBones=[local(nodes[0]) for nodes in chains], ignoreFromRootBones=[])
    config.setdefault("clothSimulateWeight", 1.0)
    cloth.update(m_GameObject=go, m_Enabled=1, serializeData2=fresh)
    component = prefab.add(obj, cloth)
    prefab.edit(go["m_PathID"])["m_Component"].append({"component": component})
    return dict(component=component["m_PathID"], template=obj.path_id, host=go["m_PathID"],
                chains=chains, selected=len(points["positions"]) if points else 0,
                colliders=len(config["colliderCollisionConstraint"]["colliderList"]))


def _number(value):
    scalar = float(value)
    require(np.isfinite(scalar), "Nonfinite physics value")
    return scalar


def _vector(value):
    require(isinstance(value, (list, tuple)) and len(value) == 3, "Expected three values")
    return dict(zip("xyz", map(_number, value)))


def _curve(field, tuning):
    """Copy native curve key layout. Slopes are in normalized chain depth."""
    if not isinstance(tuning, dict):
        field.update(useCurve=0, value=_number(tuning))
        return
    value = _number(tuning.get("value", 1))
    if not tuning.get("curve"):
        field.update(useCurve=0, value=value)
        return
    keys = field["curve"]["m_Curve"]
    require(keys, "Native curve has no key layout")
    samples = {}
    for pair in tuning["curve"]:
        x, y = pair
        samples[_number(x)] = _number(y)
    ordered = sorted(samples.items())
    result = []
    for i, (x, y) in enumerate(ordered):
        key = dict(keys[0], time=x, value=y, weightedMode=0)
        for attr, neighbor in (("inSlope", i - 1), ("outSlope", i + 1)):
            if 0 <= neighbor < len(ordered):
                t, v = ordered[neighbor]
                key[attr] = _number((v - y) / (t - x))
            else:
                key[attr] = 0.0
        result.append(key)
    field["curve"]["m_Curve"] = result
    field.update(useCurve=1, value=value)


def _parameters(cfg, tuning):
    # Each field is independent. Leave an unavailable native setting or a
    # malformed optional override at its donor value and keep the group.
    curves = {"radius": ("radius",), "damping": ("damping",),
              "stiffness": ("distanceConstraint", "stiffness"),
              "limit": ("angleLimitConstraint", "limitAngle"),
              "restoration": ("angleRestorationConstraint", "stiffness")}
    scalars = {"gravity", "gravityFalloff", "animationPoseRatio", "blendWeight",
               "rootRotation", "rotationalInterpolation", "clothSimulateWeight"}
    inertias = {"anchorInertia", "worldInertia", "localInertia", "depthInertia", "movementInertiaSmoothing"}
    skipped = []
    for key, setting in tuning.items():
        try:
            if key in curves:
                node = cfg
                for field in curves[key]:
                    node = node[field]
                _curve(node, setting)
                if key == "limit":
                    cfg["angleLimitConstraint"]["useAngleLimit"] = 1
                if key == "restoration":
                    cfg["angleRestorationConstraint"]["useAngleRestoration"] = 1
            elif key == "gravityDirection" and key in cfg:
                cfg[key] = _vector(setting)
            else:
                if key in scalars:
                    table = cfg
                elif key in inertias:
                    table = cfg["inertiaConstraint"]
                elif key == "friction":
                    table = cfg["colliderCollisionConstraint"]
                else:
                    raise KeyError(key)
                require(key in table and isinstance(table[key], (float, int)), "Unsupported native field")
                table[key] = _number(setting)
        except (TypeError, KeyError, ValueError, ArithmeticError):
            skipped.append(key)
    return skipped


# These are preferences for the role's own presets. The actual coefficients
# come from a local native component unless overridden by author parameters.
_PRESETS = {"long_hair": ("hairback", "behindhair", "hairfrontlong", "hair"),
            "short_hair": ("hairfrontshort", "sidehair", "hair"),
            "tail": ("tail", "ribbon"), "skirt": ("skirt", "coat"),
            "cloth": ("coat", "ribbon", "skirt"), "accessory": ("hoop", "card", "ribbon")}


def _preset(templates, preset):
    for term in _PRESETS.get(preset, ("skirt",)):
        for name, obj in templates.items():
            if obj and term in name.lower().replace("_", ""):
                return name
    return next((name for name, obj in templates.items() if obj), None)


def _colliders(assembly, cfg, choice, notes):
    """Select or duplicate native colliders. Never invent a script type."""
    collision = cfg["colliderCollisionConstraint"]
    if choice is True:
        return
    if choice is False:
        collision["colliderList"] = []
        return
    if not isinstance(choice, list):
        notes.append("colliders")
        return
    from .plan import Hierarchy
    prefab = assembly.prefab
    graph = Hierarchy(assembly)
    by_name = {}
    by_type = {}
    for obj in prefab.original.objects.values():
        if obj.class_id != 114:
            continue
        data = obj.read_typetree()
        if not all(key in data for key in ("center", "size", "m_GameObject", "m_Script")):
            continue
        if not all(isinstance(data[key], dict) and "x" in data[key] for key in ("center", "size")):
            continue
        host = graph.get(data["m_GameObject"]["m_PathID"])
        tr = host["m_Component"][0]["component"]["m_PathID"]
        if tr not in graph.names:
            continue
        # Restrict cloning to actual solver-referenced collider script types.
        for name in {host["m_Name"], graph.names[tr]}:
            by_name.setdefault(name, []).append(obj)
        kind = "capsule" if "direction" in data else "sphere"
        by_type.setdefault(kind, []).append(obj)

    scripts = set()
    for obj in prefab.original.objects.values():
        if obj.class_id != 114:
            continue
        refs = obj.read_typetree().get("serializeData", {}).get("colliderCollisionConstraint", {}).get("colliderList", [])
        for ref in refs:
            if not ref["m_FileID"] and ref["m_PathID"] in prefab.original.objects:
                scripts.add(prefab.original.objects[ref["m_PathID"]].type_id)
    resolved = []
    for spec in choice:
        try:
            name = spec if isinstance(spec, str) else spec.get("template")
            kind = "capsule" if isinstance(spec, str) else spec.get("shape", "capsule")
            options = by_name.get(name, []) if name else by_type.get(kind, [])
            options = [obj for obj in options if obj.type_id in scripts]
            require(options and (not name or len(options) == 1), "Unknown or ambiguous native collider")
            obj = options[0]
            if isinstance(spec, str):
                ref = local(obj.path_id)
            else:
                parent = graph.need(spec["parent"])
                target = graph.get(parent)["m_GameObject"]["m_PathID"]
                item = obj.read_typetree()
                item.update(m_GameObject=local(target), m_Enabled=1)
                for key in ("size", "center"):
                    if key in spec:
                        item[key] = _vector(spec[key])
                if "direction" in spec and "direction" in item:
                    item["direction"] = int(spec["direction"])
                for key in ("reverseDirection", "radiusSeparation", "alignedOnCenter"):
                    if key in item and key in spec:
                        item[key] = int(bool(spec[key]))
                ref = prefab.add(obj, item)
                prefab.edit(target)["m_Component"].append({"component": ref})
            if ref not in resolved:
                resolved.append(ref)
        except (KeyError, TypeError, AttributeError, ValueError, IndexError, ArithmeticError) as exc:
            notes.append("collider " + str(exc))
    if resolved or not choice:
        collision["colliderList"] = resolved


def edit_native_group(assembly, spec):
    """Edit an existing solver in-place on the private copy only."""
    prefab = assembly.prefab
    nodes = []
    for obj in prefab.original.objects.values():
        if obj.class_id != 114:
            continue
        info = obj.read_typetree()
        if info.get("serializeData", {}).get("clothType") != 1:
            continue
        host = prefab.original.objects[info["m_GameObject"]["m_PathID"]].read_typetree()
        if host["m_Name"] == spec["template"]:
            nodes.append(obj.path_id)
    require(len(nodes) == 1, "Unknown or ambiguous native cloth component")
    cloth = prefab.edit(nodes[0])
    notes = _parameters(cloth["serializeData"], spec.get("parameters", {}))
    _colliders(assembly, cloth["serializeData"], spec.get("colliders", True), notes)
    if isinstance(spec.get("enabled"), bool):
        cloth["m_Enabled"] = int(spec["enabled"])
    return notes


def _weighted_slots(assembly, runtime_geometry):
    """Report only joints that are actually reached by the chosen draw indices."""
    result = {}
    components, changes = runtime_geometry or (assembly.manifest["target"].get("components", []), assembly.operations)
    for change in changes:
        if change["operation"] != "replace" or change.get("static"):
            continue
        target = components[change["target"]]
        paths = target.get("bone_paths", {}).get(assembly.rig_id, [])
        if not paths:
            continue
        mesh = assembly.manifest["meshes"][change["mesh"]]
        stream = mesh["streams"][2]
        stride = stream["stride"]
        skin = assembly.payloads[stream["payload"]]
        if stride == 12:
            indices = np.frombuffer(skin, "u1").reshape(-1, 12)[:, 8:]
            weights = np.frombuffer(skin, "<u2").reshape(-1, 6)[:, :4]
        elif stride == 32:
            indices = np.frombuffer(skin, "<u4").reshape(-1, 8)[:, 4:]
            weights = np.frombuffer(skin, "<f4").reshape(-1, 8)[:, :4]
        else:
            indices = np.frombuffer(skin, "u1").reshape(-1, 4)[:, :1]
            weights = np.ones_like(indices)
        drawn = np.unique(np.frombuffer(assembly.payloads[mesh["indices"]], "<u%d" % mesh["index_size"]))
        counts = np.bincount(indices[drawn][weights[drawn] > 0])
        for slot, path in enumerate(paths):
            if slot >= len(counts) or counts[slot] <= 0:
                continue
            state = dict(slot=slot, path=path, weighted_vertices=int(counts[slot]))
            if runtime_geometry:
                state["target"] = change["target"]
            else:
                state["renderer"] = change["renderer"]
            if path not in result or result[path]["weighted_vertices"] < counts[slot]:
                result[path] = state
    return result


def attach_groups(assembly, groups, *, runtime_geometry=None):
    """Attach the original solver to undriven BEM skeleton and plan nodes."""
    if not groups:
        return {"status": "not_requested"}
    prefab = assembly.prefab
    templates = {}
    for obj in prefab.original.objects.values():
        if obj.class_id != 114:
            continue
        data = obj.read_typetree()
        cfg = data.get("serializeData", {})
        if (cfg.get("clothType") != 1 or cfg.get("connectionMode") != 0 or "serializeData2" not in data):
            continue
        if any(list(pointers(v)) for k, v in cfg.items()
               if k not in ("rootBones", "ignoreFromRootBones", "colliderCollisionConstraint")):
            continue
        name = prefab.original.objects[data["m_GameObject"]["m_PathID"]].read_typetree()["m_Name"]
        templates[name] = obj if name not in templates else None

    bones = assembly.manifest["target"].get("skeletons", {}).get(assembly.rig_id, {}).get("nodes", [])
    owned = {b["path"]: assembly.created[b["path"]] for b in bones if b["driver"]["mode"] == "identity"
             and not b["source_path"] and b["path"] in assembly.created}
    owned.update({b["path"]: assembly.created[b["path"]] for b in assembly.plan_nodes})
    children = {}
    for node in [*bones, *assembly.plan_nodes]:
        children.setdefault(node["parent"], []).append(node["path"])
    try:
        skin = _weighted_slots(assembly, runtime_geometry)
    except (KeyError, ValueError, IndexError, TypeError, ArithmeticError) as exc:
        # Weight samples are diagnostics, never a dependency of the solver.
        skin = {}
        assembly.skipped.append(dict(operation="cloth_weights", reason=str(exc)))
    applied, skipped, assigned = [], [], set()
    for group in groups:
        tag = group["id"]
        template = group.get("template")
        if not template:
            template = _preset(templates, group.get("preset", ""))
        obj = templates.get(template)
        if obj is None or any(x["id"] == tag for x in applied):
            skipped.append(dict(group=tag, reason="unknown template or duplicate group"))
            continue
        chains, references, requested = [], [], set()
        for root in group["roots"]:
            path, paths = root, []
            while path in owned and path not in assigned and path not in requested:
                paths.append(path)
                next_paths = children.get(path, [])
                if not next_paths:
                    path = None
                    break
                if len(next_paths) != 1:
                    break
                path = next_paths[0]
            if path or len(paths) < 2:
                skipped.append(dict(group=tag, root=root, reason="missing, driven, shared or branched chain"))
                continue
            chains.append([owned[k] for k in paths])
            references.extend(skin[k] for k in paths if k in skin)
            requested.update(paths)
        if not chains:
            continue
        cloth = obj.read_typetree()
        cfg = cloth["serializeData"]
        cfg["clothSimulateWeight"] = 1.0
        try:
            notes = _parameters(cfg, group.get("parameters", {}))
            _colliders(assembly, cfg, group.get("colliders", True), notes)
            attached = _attach(prefab, obj, cloth, "BE_Cloth_" + tag, chains)
        except (ValueError, TypeError, KeyError, IndexError, ArithmeticError) as exc:
            skipped.append(dict(group=tag, reason=str(exc)))
            continue
        attached["template_name"] = template
        if group.get("profile"):
            attached["profile"] = group["profile"]
        if notes:
            attached["ignored"] = notes
        assigned.update(requested)
        # A single component may own several independently swinging chains.
        # Keep one moving, weighted joint per requested chain. The runtime
        # also measures the tip relative to the chain's unsimulated parent.
        probes = []
        if runtime_geometry and references:
            # No renderer is owned by the archive until the live World bind.
            attached["runtime_weights"] = references
        for index, chain in enumerate(chains):
            joints = [q for q in references if "renderer" in q and owned[q["path"]] in chain]
            if joints:
                best = max(joints, key=lambda q: (owned[q["path"]] != chain[0], q["weighted_vertices"]))
                probes.append(dict(best, chain=index, transform=owned[best["path"]]))
        if probes and not group.get("observe_all"):
            probes = [max(probes, key=lambda q: (q["transform"] != chains[q["chain"]][0],
                                                q["weighted_vertices"]))]
        applied.append(dict(attached, id=tag, probes=probes, weighted_slots=len(references)))
    return dict(status="groups" if applied else "skipped", groups=applied, skipped=skipped)
