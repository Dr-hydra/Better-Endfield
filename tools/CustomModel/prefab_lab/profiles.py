"""Resolve native tuning data without copying a foreign rig or its object references."""
from pathlib import Path

from .archive import require

CLOTH = "native-cloth"
MATERIAL = "native-material"


def cloth_values(cfg):
    """Copy scalar/curve values, never a source script, bone, collider or cache."""
    values = {}
    for key in ("gravity", "gravityFalloff", "animationPoseRatio", "blendWeight", "clothSimulateWeight",
                "rootRotation", "rotationalInterpolation"):
        if key in cfg:
            values[key] = cfg[key]
    for key in ("anchorInertia", "worldInertia", "localInertia", "depthInertia", "movementInertiaSmoothing"):
        if key in cfg.get("inertiaConstraint", {}):
            values[key] = cfg["inertiaConstraint"][key]
    if "gravityDirection" in cfg:
        values["gravityDirection"] = [cfg["gravityDirection"][axis] for axis in "xyz"]
    if "friction" in cfg.get("colliderCollisionConstraint", {}):
        values["friction"] = cfg["colliderCollisionConstraint"]["friction"]
    curves = {"radius": cfg.get("radius"), "damping": cfg.get("damping"),
              "stiffness": cfg.get("distanceConstraint", {}).get("stiffness")}
    if cfg.get("angleLimitConstraint", {}).get("useAngleLimit"):
        curves["limit"] = cfg["angleLimitConstraint"]["limitAngle"]
    if cfg.get("angleRestorationConstraint", {}).get("useAngleRestoration"):
        curves["restoration"] = cfg["angleRestorationConstraint"]["stiffness"]
    for name, item in curves.items():
        if not item:
            continue
        samples = item.get("curve", {}).get("m_Curve", [])
        if item.get("useCurve") and samples:
            values[name] = dict(value=item["value"], curve=[[x["time"], x["value"]] for x in samples])
        else:
            values[name] = item["value"]
    return values


def material_values(tree, keys):
    props = tree["m_SavedProperties"]
    return {"floats": {k: val for k, val in props["m_Floats"] if k in keys},
            "colors": {k: [val[c] for c in "rgba"] for k, val in props["m_Colors"] if k in keys}}


def lookup(inputs, data, platform):
    kind = data["kind"]
    name = data["name"]
    root = data.get("resource", data["source"] + "_postmodel")
    if root in ("world", "ui"):
        root = data["source"] + ("_postmodel" if root == "world" else "_uimodel")
    matches = []
    for cab in inputs.paths:
        member = inputs.member(cab)
        if int(member.target_platform) != (13 if platform == "android-arm64" else 19):
            continue
        if kind == CLOTH and not any(o.class_id == 142 and any(
                Path(path).name == root + ".prefab" for path, _ in o.read_typetree()["m_Container"])
                for o in member.objects.values()):
            continue
        for obj in member.objects.values():
            if kind == CLOTH and obj.class_id == 114:
                tree = obj.read_typetree()
                cfg = tree.get("serializeData", {})
                if not isinstance(cfg, dict) or cfg.get("clothType") != 1:
                    continue
                host = member.objects[tree["m_GameObject"]["m_PathID"]].read_typetree()
                if host.get("m_Name") == name:
                    matches.append(cloth_values(cfg))
            elif kind == MATERIAL and obj.class_id == 21:
                mat = obj.read_typetree()
                if mat.get("m_Name") == name:
                    settings = material_values(mat, set(data["properties"]))
                    if any(settings.values()):
                        matches.append(settings)
    require(matches and all(m == matches[0] for m in matches), f"Missing or ambiguous native profile {name}")
    return matches[0]


def resolve(package, specs, source_reader, platform):
    resolved, problems = {}, []
    for item in specs:
        try:
            inputs = source_reader(item["source"])
            resolved[item["id"]] = (item["kind"], lookup(inputs, item, platform))
        except (KeyError, TypeError, IndexError, ValueError, OSError, RuntimeError) as exc:
            problems.append(dict(package=package, profile=item.get("id"), reason=str(exc)))
    return resolved, problems
