"""BEM rig math. Matrices are mathematical rows acting on column vectors.

Only the BEM byte codec transposes matrices. No renderer, pose or attachment
transform is implicitly replaced with an identity matrix.
"""
from __future__ import annotations

import math


_F32_MAX = 3.4028234663852886e38
_ROUNDING = 64 * 2.0 ** -23  # room for float32 products and Unity's decimal dumps
_LAST = [0.0, 0.0, 0.0, 1.0]


def vector(v, n, label):
    if (not isinstance(v, (tuple, list)) or len(v) != n or
            any(type(x) not in (int, float) or not abs(x) <= _F32_MAX for x in v)):
        raise ValueError(f"{label}: expected {n} finite float32 numbers")
    return list(map(float, v))


def _dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def _cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def matrix(value, label):
    if not isinstance(value, (tuple, list)) or len(value) != 4:
        raise ValueError(f"{label}: expected a 4x4 matrix in rows")
    rows = [vector(row, 4, f"{label}[{i}]") for i, row in enumerate(value)]
    if max(abs(a - b) for a, b in zip(rows[3], _LAST)) > _ROUNDING:
        raise ValueError(f"{label}: expected an affine last row [0,0,0,1], check transposition")
    return rows


def _mul(a, b):
    return [[_dot(row, col) for col in zip(*b)] for row in a]


def inverse(m, label):
    """Affine inverse, including non-unit renderer scale."""
    x, y, z = (r[:3] for r in m[:3])
    adj = [_cross(y, z), _cross(z, x), _cross(x, y)]
    det = _dot(x, adj[0])
    if not det or not math.isfinite(det):
        raise ValueError(f"{label}: singular transform")
    rows = [[v / det for v in row] for row in zip(*adj)]
    return [row + [-_dot(row, _pos(m))] for row in rows] + [_LAST[:]]


def _pos(m):
    return [r[3] for r in m[:3]]


def matrix_batch(values, name, paths=None):
    if isinstance(values, dict):
        if not paths or set(values) != set(paths):
            raise ValueError(f"{name}: supply bone_paths and exactly one matrix per palette path")
        values = [values[p] for p in paths]
    if not isinstance(values, list) or not values or (paths is not None and len(paths) != len(values)):
        raise ValueError(f"{name}: expected one 4x4 matrix per palette entry")
    return [matrix(m, f"{name}[{i}]") for i, m in enumerate(values)]


def make_bindposes(paths, bone_world, renderer_world):
    """Generate bindposes in palette order, using measured rest transforms only."""
    renderer = matrix(renderer_world, "renderer_world")
    inverse(renderer, "renderer_world")
    bones = matrix_batch(bone_world, "bone_world", paths)
    return [_mul(inverse(bone, f"bone_world[{i}]"), renderer) for i, bone in enumerate(bones)]


def _threshold(value, name):
    if value is not None and (type(value) not in (int, float) or not 0 <= value < math.inf):
        raise ValueError(f"{name} must be finite and nonnegative")


def check_bindpose(data, tolerance=None):
    """Measure inverse(renderer) @ bone @ bindpose vs identity. No implicit pass threshold."""
    _threshold(tolerance, "tolerance")
    if not isinstance(data, dict):
        raise ValueError("expected an object with renderer_world, bone_world and bindposes")
    paths = data.get("bone_paths")
    if paths is not None and (not isinstance(paths, list) or not paths or
                              not all(isinstance(p, str) and p for p in paths) or len(set(paths)) != len(paths)):
        raise ValueError("bone_paths must be a unique, ordered list of paths")
    renderer_inv = inverse(matrix(data.get("renderer_world"), "renderer_world"), "renderer_world")
    bones = matrix_batch(data.get("bone_world"), "bone_world", paths)
    poses = matrix_batch(data.get("bindposes"), "bindposes", paths)
    if len(bones) != len(poses):
        raise ValueError("bone_world and bindposes have different palette lengths")
    errors = []
    for i, (bone, pose) in enumerate(zip(bones, poses)):
        inverse(bone, f"bone_world[{i}]")
        inverse(pose, f"bindposes[{i}]")
        skin = _mul(renderer_inv, _mul(bone, pose))
        errors.append(max(abs(v - (r == c)) for r, row in enumerate(skin) for c, v in enumerate(row)))
    worst = max(range(len(errors)), key=errors.__getitem__)
    failed = None if tolerance is None else [i for i, error in enumerate(errors) if error > tolerance]
    return dict(ok=not failed, status="measured" if failed is None else ("outside" if failed else "within"),
                palette_count=len(errors), max_error=errors[worst], worst_palette_index=worst,
                worst_path=paths[worst] if paths else None, tolerance=tolerance, indices_over_tolerance=failed)


def _unit(q):
    length = math.hypot(*q)
    if not length:
        raise ValueError("indeterminate rotation, split the samples by action")
    return [x / length for x in q]


def _quaternion(m, label):
    """Extract xyzw using the largest component, including half-turns."""
    a, b, c = (r[:3] for r in m[:3])
    if (max(abs(_dot(u, v) - (i == j)) for i, u in enumerate((a, b, c))
            for j, v in enumerate((a, b, c))) > _ROUNDING or _dot(_cross(a, b), c) <= 0):
        raise ValueError(f"{label}: rigid transform required, check scale, shear or reflection")
    x, y, z = a[0], b[1], c[2]
    columns = [[1 + x - y - z, a[1] + b[0], a[2] + c[0], c[1] - b[2]],
               [a[1] + b[0], 1 - x + y - z, b[2] + c[1], a[2] - c[0]],
               [a[2] + c[0], b[2] + c[1], 1 - x - y + z, b[0] - a[1]],
               [c[1] - b[2], a[2] - c[0], b[0] - a[1], 1 + x + y + z]]
    k = max(range(4), key=lambda i: columns[i][i])
    return _unit(columns[k])


def _pose(p, q):
    x, y, z, w = q
    return [[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w), p[0]],
            [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w), p[1]],
            [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y), p[2]], _LAST[:]]


def _angle(q, r):
    # q and -q are the same rotation. Use chord length for precision near zero.
    sign = 1 if _dot(q, r) >= 0 else -1
    return math.degrees(4 * math.asin(math.dist(q, [sign * x for x in r]) / 2))


def _fit_pose(samples, label, position_mm, angle_deg):
    if not isinstance(samples, list) or not samples:
        raise ValueError(f"{label}: expected one or more 4x4 hand-in-prop samples")
    poses = []
    for i, value in enumerate(samples):
        loc = f"{label}[{i}]"
        m = matrix(value, loc)
        poses.append((_pos(m), _quaternion(m, loc)))
    indices = list(range(len(poses)))
    if position_mm is not None or angle_deg is not None:
        # Only select a cluster if the caller provided measurement limits.
        indices = []
        for p, q in poses:
            group = [i for i, (t, r) in enumerate(poses)
                     if (position_mm is None or math.dist(p, t) * 1000 <= position_mm)
                     and (angle_deg is None or _angle(q, r) <= angle_deg)]
            if len(group) > len(indices):
                indices = group
            if len(indices) == len(poses):
                break
        if len(indices) * 2 <= len(poses):
            raise ValueError(f"{label}: no majority pose within the requested limits, split by held action")
    points, rotations = zip(*(poses[i] for i in indices))
    centre = [sum(values) / len(indices) for values in zip(*points)]
    # Align quaternion signs before averaging a cluster of one held pose.
    reference = rotations[0]
    if any(abs(_dot(reference, q)) < _ROUNDING for q in rotations):
        raise ValueError(f"{label}: rotations span a half-turn, split by held action")
    aligned = [[x if _dot(reference, q) >= 0 else -x for x in q] for q in rotations]
    mean = _unit([sum(values) for values in zip(*aligned)])
    info = dict(samples=len(samples), inliers=len(indices), indices=indices,
                max_spread_mm=1000 * max(math.dist(p, centre) for p in points),
                max_spread_deg=max(_angle(q, mean) for q in rotations))
    return _pose(centre, mean), info


def fit_attachment(current, reference, *, base_local=None, position_mm=None, angle_deg=None):
    """Fit a prop-frame change. Only a measured original local transform gives a BEM offset."""
    _threshold(position_mm, "position_mm")
    _threshold(angle_deg, "angle_deg")
    a, cur = _fit_pose(current, "current", position_mm, angle_deg)
    b, ref = _fit_pose(reference, "reference", position_mm, angle_deg)
    delta = _mul(a, inverse(b, "reference"))
    result = dict(ok=True, current=cur, reference=ref, position_mm=position_mm, angle_deg=angle_deg,
                  offset_in_original_prop_frame=dict(translation=_pos(delta), rotation=_quaternion(delta, "delta")),
                  prop_offset=None, warnings=[])
    if min(cur["inliers"], ref["inliers"]) == 1:
        result["warnings"].append("A single pose cannot establish stability over time.")
    if position_mm is None and angle_deg is None and max(cur["samples"], ref["samples"]) > 1:
        result["warnings"].append("All samples used. Check the spread before treating them as one held action.")
    if base_local is not None:
        if isinstance(base_local, list) and len(base_local) == 10:
            trs = vector(base_local, 10, "base_local")
            if abs(_dot(trs[3:7], trs[3:7]) - 1) > 0.001 or min(trs[7:]) <= 0:
                raise ValueError("base_local: expected a unit xyzw quaternion and positive scale")
            base = _pose(trs[:3], _unit(trs[3:7]))
            for row in base[:3]:
                for c in range(3):
                    row[c] *= trs[c + 7]
        else:
            base = matrix(base_local, "base_local")
        moved = _mul(base, delta)
        # BE adds translation in the anchor frame and pre-multiplies rotation.
        change = _mul(moved, inverse(base, "base_local"))
        translation = [x - y for x, y in zip(_pos(moved), _pos(base))]
        result["prop_offset"] = dict(translation=vector(translation, 3, "anchor-frame translation"),
                                     rotation=_quaternion(change, "anchor-frame rotation"))
    else:
        result["warnings"].append("Missing base_local. Do not copy the prop-frame delta into prop_offsets.")
    undo = inverse(delta, "delta")
    aligned = [_mul(undo, current[i]) for i in cur["indices"]]
    qref = _quaternion(b, "reference")
    result["max_residual_mm"] = 1000 * max(math.dist(_pos(m), _pos(b)) for m in aligned)
    result["max_residual_deg"] = max(_angle(_quaternion(m, "corrected"), qref) for m in aligned)
    return result
