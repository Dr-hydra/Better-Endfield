"""Compile declarative edits into the private Unity object table, never the source CAB."""
from copy import deepcopy
import math

from .archive import local, require


def transform_values(spec, defaults=False):
    fields = {}
    for name, field, initial in (("position", "m_LocalPosition", [0., 0., 0.]),
                                 ("rotation", "m_LocalRotation", [0., 0., 0., 1.]),
                                 ("scale", "m_LocalScale", [1., 1., 1.])):
        if not defaults and name not in spec:
            continue
        values = [float(v) for v in spec.get(name, initial)]
        require(len(values) == len(initial) and all(math.isfinite(v) for v in values), "Invalid " + name)
        if name == "rotation":
            length = math.hypot(*values)
            require(length > 0, "Missing quaternion orientation")
            values = [v / length for v in values]
        fields[field] = dict(zip("xyzw", values))
    return fields


class Hierarchy:
    """Resolve names within one prefab. Aliases to added nodes survive reparenting."""
    def __init__(self, assembly):
        self.prefab = assembly.prefab
        root_object = self.prefab.asset["asset"]["m_PathID"]
        self.root = self.get(root_object)["m_Component"][0]["component"]["m_PathID"]
        # NPC prefabs can wrap the ordinary root in an identically named
        # GameObject. Resolve the same unique inner receiver as the runtime.
        wrapped = []
        for child in self.get(self.root)["m_Children"]:
            if child["m_FileID"] or not child["m_PathID"]:
                continue
            tr = self.get(child["m_PathID"])
            if self.get(tr["m_GameObject"]["m_PathID"])["m_Name"] == self.prefab.root:
                wrapped.append(child["m_PathID"])
        if len(wrapped) == 1:
            self.root = wrapped[0]
        self.aliases = {}
        self.owned = []
        self.paths = {}
        self.names = {}
        self.reindex()

    def get(self, number):
        if number in self.prefab.pending:
            return self.prefab.pending[number]
        return self.prefab.file.objects[number].read_typetree()

    def reindex(self):
        self.paths.clear()
        self.names.clear()
        todo = [(self.root, "")]
        while todo:
            number, parent = todo.pop()
            require(number not in self.names, "Circular Transform hierarchy")
            item = self.get(number)
            go = self.get(item["m_GameObject"]["m_PathID"])
            path = "/".join(filter(None, (parent, go["m_Name"]))) if number != self.root else ""
            self.paths[path] = number if path not in self.paths else None
            self.names[number] = path
            for child in item["m_Children"]:
                if not child["m_FileID"] and child["m_PathID"]:
                    todo.append((child["m_PathID"], path))

    def resolve(self, path):
        key = (path or "").strip("/")
        if key in ("", ".", self.prefab.root):
            return self.root
        key = key.removeprefix(self.prefab.root + "/")
        return self.aliases.get(key, self.paths.get(key))

    def need(self, path):
        value = self.resolve(path)
        require(value is not None, f"Missing or ambiguous node {path}")
        return value

    def create(self, spec):
        parent = self.need(spec.get("parent"))
        name, alias = spec["name"], spec.get("id")
        path = "/".join(filter(None, (self.names[parent], name)))
        require(name and "/" not in name and path not in self.paths, "Duplicate or invalid path " + path)
        require(not alias or self.resolve(alias) is None, "Ambiguous node ID " + str(alias))
        fields = transform_values(spec, True)
        # Use the native type tree, but never inherit the original components or pose.
        tr, go = self.prefab.clone_node(self.root, parent, name)
        number = tr["m_PathID"]
        self.prefab.edit(number).update(fields)
        self.prefab.edit(go["m_PathID"]).update(m_IsActive=bool(spec.get("active", True)))
        self.paths[path] = number
        self.names[number] = path
        if alias:
            self.aliases[alias] = number
        self.owned.append(number)
        return number

    def component(self, number, kind):
        obj = self.get(number)["m_GameObject"]["m_PathID"]
        if kind in ("Transform", 4):
            return number
        if kind in ("GameObject", 1):
            return obj
        components = [p["component"]["m_PathID"] for p in self.get(obj)["m_Component"]]
        found = [n for n in components if n in self.prefab.file.objects
                 and kind in (self.prefab.file.objects[n].class_id, self.prefab.file.objects[n].type.name)]
        require(len(found) == 1, f"Missing or ambiguous component {kind}")
        return found[0]

    def set_field(self, number, spec):
        """Edit serialized scalars or a typed local reference. Never rewrite type or object ownership."""
        obj = self.component(number, spec.get("component", "Transform"))
        parts = spec["field"].split(".")
        require(parts and parts[0] not in {"m_Script", "m_GameObject", "m_Father", "m_Children",
                "m_Component", "m_CorrespondingSourceObject", "m_PrefabInstance", "m_PrefabAsset"},
                "Use a hierarchy operation for structural fields")
        table = self.prefab.edit(obj)
        for part in parts[:-1]:
            table = table[int(part)] if isinstance(table, list) else table[part]
        key = int(parts[-1]) if isinstance(table, list) else parts[-1]
        old = table[key]
        if spec["op"] == "set_reference":
            require(isinstance(old, dict) and "m_PathID" in old and "m_FileID" in old, "Not a reference")
            ref = spec.get("reference")
            value = local(self.component(self.need(ref), spec.get("reference_component", "Transform")) if ref is not None else 0)
        else:
            require(key not in ("m_FileID", "m_PathID"), "Use set_reference for object links")
            value = spec["value"]
            if type(old) in (int, float) and type(value) in (int, float):
                require(math.isfinite(value), "Non-finite property")
                value = type(old)(value)
            else:
                require(type(old) in (bool, str) and type(old) is type(value), "Property type mismatch")
        table[key] = value

    def duplicate(self, number, spec):
        # Copy a local subtree and redirect internal references only. Shared
        # materials, scripts and links to other parts of the rig remain shared.
        parent = self.need(spec.get("parent"))
        name = spec["name"]
        require(number != self.root, "Select a subtree to copy")
        path = "/".join(filter(None, (self.names[parent], name)))
        require(name and "/" not in name and path not in self.paths, "Duplicate or invalid path " + path)
        remap = {}
        trees = []
        stack = [number]
        while stack:
            src = stack.pop()
            tr = self.get(src)
            stack.extend(c["m_PathID"] for c in tr["m_Children"] if not c["m_FileID"])
            obj = tr["m_GameObject"]["m_PathID"]
            parts = self.get(obj)["m_Component"]
            for n in [obj] + [p["component"]["m_PathID"] for p in parts if not p["component"]["m_FileID"]]:
                if n and n not in remap:
                    tree = deepcopy(self.get(n))
                    trees.append(tree)
                    remap[n] = self.prefab.add(self.prefab.file.objects[n], tree)["m_PathID"]
        from .archive import pointers
        for data in trees:
            for ptr in pointers(data):
                if not ptr["m_FileID"] and ptr["m_PathID"] in remap:
                    ptr["m_PathID"] = remap[ptr["m_PathID"]]
        new = remap[number]
        tr = self.prefab.edit(new)
        tr["m_Father"] = local(parent)
        self.prefab.edit(tr["m_GameObject"]["m_PathID"])["m_Name"] = name
        self.prefab.edit(parent)["m_Children"].append(local(new))
        if spec.get("id"):
            self.aliases[spec["id"]] = new
        self.reindex()

    def apply(self, spec):
        op = spec["op"]
        if op == "create":
            self.create(spec)
            return
        node = self.need(spec["path"])
        if op in ("set_active", "hide", "remove"):
            # Keep native PPtrs valid for animation and pooled instances.
            active = spec.get("active", spec.get("value", True)) if op == "set_active" else False
            require(isinstance(active, bool), "Expected boolean active")
            self.prefab.edit(self.component(node, "GameObject"))["m_IsActive"] = active
        elif op == "set_transform":
            self.prefab.edit(node).update(transform_values(spec))
        elif op in ("set_property", "set_reference"):
            self.set_field(node, spec)
        elif op == "copy":
            self.duplicate(node, spec)
        elif op == "reparent":
            parent = self.need(spec["parent"])
            path = self.names[node]
            require(node != self.root and node != parent and not self.names[parent].startswith(path + "/"),
                    "A node cannot parent itself or an ancestor")
            tr = self.prefab.edit(node)
            old = tr["m_Father"]["m_PathID"]
            if old != parent:
                dest = "/".join(filter(None, (self.names[parent], path.rpartition("/")[2])))
                require(dest not in self.paths, "Duplicate destination " + dest)
                self.prefab.edit(old)["m_Children"].remove(local(node))
                self.prefab.edit(parent)["m_Children"].append(local(node))
                tr["m_Father"] = local(parent)
                self.reindex()
        else:
            raise ValueError("Unknown operation " + op)


def compile_entries(assembly, entries, platform, profiles=None):
    """Apply independent entries locally. Resolve forward parents without imposing declaration order."""
    profiles = profiles or {}
    applied, skipped, groups = [], [], []

    def parameters(group):
        if not isinstance(group.get("profile"), str):
            return group
        profile = profiles.get(group["profile"])
        if not profile or profile[0] != "native-cloth":
            skipped.append(dict(id=group.get("id"), profile=group["profile"], reason="Native profile unavailable"))
            return group
        return dict(group, parameters={**profile[1], **group.get("parameters", {})})

    graph = None
    for entry in entries:
        def enabled(table):
            return [item for item in entry.get(table, []) if platform in item.get("platforms", [platform])
                    and item.get("platform", platform) == platform]
        nodes, operations, cloth = (enabled(t) for t in ("nodes", "operations", "cloth"))
        if nodes or operations:
            graph = graph or Hierarchy(assembly)
        pending = nodes
        while pending:
            unresolved = []
            for node in pending:
                if graph.resolve(node.get("parent")) is None:
                    unresolved.append(node)
                    continue
                try:
                    graph.create(node)
                    applied.append(node["id"])
                except (ValueError, KeyError, TypeError, IndexError) as exc:
                    skipped.append(dict(id=node["id"], reason=str(exc)))
            if len(unresolved) == len(pending):
                skipped.extend(dict(id=n["id"], reason="Missing, ambiguous or circular parent") for n in unresolved)
                break
            pending = unresolved
        for op in operations:
            try:
                # A native-node reference is never a local path, even if a
                # sibling with the same name happens to exist in the snapshot.
                if (op["op"] == "copy" and "source" in op) or op["op"] in ("set_light","set_trail","set_particle"):
                    skipped.append(dict(id=op.get("id", op["op"]), reason="Applied during in-memory assembly"))
                    continue
                if op["op"] == "set_cloth":
                    from .physics import edit_native_group
                    notes = edit_native_group(assembly, parameters(op))
                    if notes:
                        skipped.append(dict(id=op.get("id", op["op"]), fields=notes))
                elif op["op"] == "set_material":
                    profile = profiles.get(op.get("profile", ""))
                    values = profile[1] if profile and profile[0] == "native-material" else {}
                    assembly.override_material(graph, op, values)
                else:
                    graph.apply(op)
                applied.append(op.get("id", op["op"]))
            except (ValueError, KeyError, TypeError, IndexError) as exc:
                skipped.append(dict(id=op.get("id", op["op"]), reason=str(exc)))
        groups.extend(parameters(group) for group in cloth)
    if graph:
        for n in graph.owned:
            path = graph.names[n]
            assembly.created[path] = n
            assembly.plan_nodes.append({"path": path, "parent": path.rpartition("/")[0]})
        def resolve_group(group):
            result = dict(group, roots=[graph.names.get(graph.resolve(root), root) for root in group["roots"]])
            if isinstance(group.get("colliders"), list):
                result["colliders"] = [dict(c, parent=graph.names.get(graph.resolve(c.get("parent")), c.get("parent")))
                                       if isinstance(c, dict) and c.get("parent") else c for c in group["colliders"]]
            return result
        groups = [resolve_group(g) for g in groups]
    return dict(applied=applied, skipped=skipped), groups
