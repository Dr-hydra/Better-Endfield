"""Manifest-only BEM material edits. bem_project owns versioning, payloads and validation."""
from __future__ import annotations

from copy import deepcopy
import re


_STATIC = "material_overrides"
_SLIDERS = "material_parameter_bindings"
_DRAW_KEYS = {_STATIC, _SLIDERS}
_PROPERTIES = {"floats", "colors", "vectors"}
_KEYWORDS = ("enable_keywords", "disable_keywords")
_RENDER = {"render_queue", "shader_passes"}
_SELECTORS = {"mesh", "draw", "material_component", "material_slot", "material_name",
              "target_component", "resource", "when"}
_ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,95}")
_PROP = re.compile(r"_[A-Za-z0-9_]{1,95}")
_KEYWORD = re.compile(r"[A-Z0-9_]{2,96}")
_TICKS = ("min", "max", "neutral", "default", "step")
_LEGACY_OFFSET = {"root_offset", "visual_root_offset"}
_MIGRATION = "Legacy root offset is read-only. Migrate the adjustment to BEM 1.6 skeleton or prop data."


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _object(value, label, keys=None):
    _require(isinstance(value, dict), f"{label} must be an object")
    if keys is not None:
        extra = value.keys() - keys
        _require(not extra, f"{label}: unexpected fields {sorted(extra)}")
    return value


def _array(value, label, size=None):
    _require(isinstance(value, list) and (size is None or len(value) == size),
             f"{label} must be an array" + ("" if size is None else f" of length {size}"))
    return value


def _number(value, lo, hi, label):
    _require(type(value) in (int, float) and lo <= value <= hi, f"{label} must be in [{lo}, {hi}]")


def _name(value, pattern, label):
    _require(isinstance(value, str) and pattern.fullmatch(value), f"Invalid {label}: {value!r}")
    return value


def _value(kind, prop, value):
    if kind == "floats":
        _number(value, -128, 128, prop)
    else:
        lo, hi = (0, 8) if kind == "colors" else (-65536, 65536)
        for channel in _array(value, prop, 4):
            _number(channel, lo, hi, prop)


def _slot(components, component, slot):
    if type(component) is int and 0 <= component < len(components):
        materials = components[component].get("materials", [])
        if type(slot) is int and 0 <= slot < len(materials):
            return materials[slot]
    return None


def _draws(manifest, warnings):
    # Draws identify the material donor. Replacement rules identify the receivers.
    targets = {}
    for rule in manifest.get("component_rules", []):
        for candidate in rule["candidates"]:
            if candidate["operation"] == "replace":
                targets.setdefault(candidate["mesh"], set()).add(rule["target"])
    for appearance in manifest.get("appearances", []):
        for candidate in appearance["components"]:
            if candidate["operation"] == "replace":
                targets.setdefault(candidate["mesh"], set()).add(candidate["target"])
    components = manifest.get("target", {}).get("components", [])
    for mi, mesh in enumerate(manifest.get("meshes", [])):
        for di, draw in enumerate(mesh.get("draws", [])):
            donor, slot, name = (draw.get(k) for k in ("material_component", "material_slot", "material_name"))
            if name is None or _slot(components, donor, slot) != name:
                warnings.append(f"draw {mi}/{di}: material identity differs from the donor component/slot")
            resource = (components[donor].get("resource")
                        if type(donor) is int and 0 <= donor < len(components) else None)
            row = dict(mesh=mi, draw=di, material_component=donor, material_slot=slot,
                       material_name=name, resource=resource, target_components=sorted(targets.get(mi, ())),
                       when=draw.get("when", True), textures=draw.get("textures", []))
            for key in (_STATIC, _SLIDERS):
                if key in draw:
                    row[key] = draw[key]
            yield row


def _check_draw(draw, ids):
    static = _object(draw.get(_STATIC, {}), _STATIC, _PROPERTIES | _RENDER | set(_KEYWORDS))
    for kind in _PROPERTIES:
        for prop, value in _object(static.get(kind, {}), kind).items():
            _value(kind, _name(prop, _PROP, "material property"), value)
    for key in _KEYWORDS:
        for keyword in _array(static.get(key, []), key):
            _name(keyword, _KEYWORD, key)
    conflict = set(static.get(_KEYWORDS[0], [])) & set(static.get(_KEYWORDS[1], []))
    _require(not conflict, f"Keywords both enabled and disabled: {sorted(conflict)}")
    if "render_queue" in static:
        queue = static["render_queue"]
        _require(type(queue) is int and -1 <= queue <= 5000, "render_queue must be an integer in [-1, 5000]")
    for name, enabled in _object(static.get("shader_passes", {}), "shader_passes").items():
        _require(isinstance(name, str) and re.fullmatch(r"[ -~]{1,96}", name)
                 and name == name.strip() and type(enabled) is bool, f"Invalid shader pass or state: {name!r}")
    if _SLIDERS not in draw:
        return
    sliders = _object(draw[_SLIDERS], _SLIDERS, {"floats", "colors"})
    _require(sliders, f"{_SLIDERS} is empty")
    for kind, entries in sliders.items():
        _require(_object(entries, kind), f"Empty slider group: {kind}")
    for kind, entries in sliders.items():
        for prop, binding in entries.items():
            _name(prop, _PROP, "slider property")
            _require(all(prop not in static.get(other, {}) and prop not in sliders.get(other, {})
                         for other in _PROPERTIES - {kind}), f"Conflicting property types for {prop}")
            _object(binding, prop, {"parameter", "range"})
            pid = binding.get("parameter")
            _require(isinstance(pid, str) and pid in ids, f"{prop}: unknown parameter {pid!r}")
            for endpoint in _array(binding.get("range"), prop + ".range", 2):
                _value(kind, prop, endpoint)


def _check_parameter(item):
    _object(item, "parameter", {"id", "name", "available_when", *_TICKS})
    _require(isinstance(item.get("name"), str) and item["name"], "Parameter needs a name")
    _require(all(type(item.get(key)) is int for key in _TICKS), "Parameter needs integer min/max/neutral/default/step")
    lo, hi, step = item["min"], item["max"], item["step"]
    _require(0 <= lo < hi <= 1000 and 1 <= step <= 1000, "Invalid parameter interval or step")
    _require(all(lo <= item[k] <= hi and (item[k] - lo) % step == 0 for k in ("max", "neutral", "default")),
             "Parameter max, neutral and default must be on the tick grid")


def _driver_targets(driver, ids, components):
    """Validate references and yield the destinations that could have multiple writers."""
    _object(driver, "driver", {"id", "name", "waveform", "playback", "default_playing",
                               "base_frequency", "speed_multiplier", "bindings", "sound"})
    _require(driver.get("waveform", "pingpong") in ("pingpong", "sine", "jitter", "sawtooth", "step"),
             "Unknown driver waveform")
    _require(driver.get("playback", "loop") in ("loop", "once"), "Unknown driver playback mode")
    _require(type(driver.get("default_playing", False)) is bool, "default_playing must be boolean")
    for key in ("base_frequency", "speed_multiplier"):
        _number(driver.get(key, 1), 0, 10, key)
    bindings = _array(driver.get("bindings"), "bindings")
    _require(bindings, "A driver needs at least one binding")
    for binding in bindings:
        kind = _object(binding, "driver binding").get("type", "morph_parameter")
        if kind in ("blend_shape", "morph_parameter"):
            target = binding.get("target")
            _require(isinstance(target, str) and target in ids, f"Unknown morph parameter {target!r}")
            yield ("parameter", target)
        else:
            _require(kind in ("material_float", "material_color", "material_keyword"),
                     f"Unknown binding type {kind!r}")
            component, slot = binding.get("component", 0), binding.get("material_slot", 0)
            _require(_slot(components, component, slot) is not None,
                     f"Unknown driver component/slot {component}/{slot}")
            if kind == "material_keyword":
                key = _name(binding.get("keyword"), _KEYWORD, "keyword")
                _number(binding.get("threshold", 0.5), 0, 1, "threshold")
            else:
                key = _name(binding.get("property"), _PROP, "material property")
                if kind == "material_color":
                    for color in _array(binding.get("colors"), "colors", 2):
                        _value("colors", key, color)
            yield ("keyword" if kind == "material_keyword" else "property", component, slot, key)
        if "range" in binding and kind not in ("material_keyword", "material_color"):
            low, high = _array(binding["range"], "driver range", 2)
            bounds = (-128, 128) if kind == "material_float" else (0, 1)
            for value in (low, high):
                _number(value, *bounds, "driver endpoint")
            _require(low < high, "Driver range must increase")
    if "sound" in driver:
        sound = _object(driver["sound"], "sound", {"payload", "format", "gain", "offset_seconds", "loop"})
        payload = sound.get("payload")
        _require(type(payload) is int and 0 <= payload < 0xffffffff, "sound.payload needs an existing payload ID")
        if "format" in sound and sound["format"] != "":
            _name(sound["format"], re.compile(r"[A-Za-z0-9]+"), "sound.format extension")
        _number(sound.get("gain", 1), 0, 2, "sound.gain")
        _number(sound.get("offset_seconds", 0), 0, 60, "sound.offset_seconds")
        _require(type(sound.get("loop", True)) is bool, "sound.loop must be boolean")


def _features(manifest):
    counts = dict(material_overrides=0, render_state=0, material_parameter_bindings=0,
                  parameters=len(manifest.get("parameters", [])), drivers=len(manifest.get("drivers", [])),
                  legacy_root_offset=bool(_LEGACY_OFFSET.intersection(manifest)))
    for mesh in manifest.get("meshes", []):
        for draw in mesh.get("draws", []):
            counts[_STATIC] += _STATIC in draw
            counts[_SLIDERS] += _SLIDERS in draw
            if isinstance(draw.get(_STATIC), dict) and _RENDER.intersection(draw[_STATIC]):
                counts["render_state"] += 1
    return counts


def _missing(features, caps):
    requirements = [("material_overrides", "material-overrides-v1"), ("render_state", "material-render-state-v1"),
                    ("parameters", "body-parameters"), ("material_parameter_bindings", "material-parameter-bindings-v1"),
                    ("drivers", "dynamic-drivers-v1")]
    return [cap for feature, cap in requirements if features[feature] and cap not in caps]


def audit_materials(manifest) -> dict:
    """Describe available draw addresses, not a single selected outfit or live shader state."""
    warnings = []
    draws = list(_draws(manifest, warnings))
    parameters = manifest.get("parameters", [])
    drivers = manifest.get("drivers", [])
    ids = {p["id"] for p in parameters}
    for kind, items in (("parameters", parameters), ("drivers", drivers)):
        if len({item["id"] for item in items}) != len(items):
            warnings.append(f"Duplicate ID in {kind}")
    for item in parameters:
        try:
            _check_parameter(item)
        except ValueError as error:
            warnings.append(f"parameter {item['id']}: {error}")
    for row in draws:
        try:
            _check_draw(row, ids)
        except ValueError as error:
            warnings.append(f"draw {row['mesh']}/{row['draw']}: {error}")
    writers = {}
    for driver in drivers:
        try:
            for target in _driver_targets(driver, ids, manifest.get("target", {}).get("components", [])):
                if target in writers:
                    warnings.append(f"Drivers {writers[target]} and {driver['id']} both write {target}")
                writers[target] = driver["id"]
        except ValueError as error:
            warnings.append(f"driver {driver['id']}: {error}")
    features = _features(manifest)
    if features["legacy_root_offset"]:
        warnings.append(_MIGRATION)
    caps = manifest.get("required_capabilities", [])
    for cap in _missing(features, caps):
        warnings.append(f"Missing capability: {cap}")
    return deepcopy(dict(features=features, draws=draws, parameters=parameters, drivers=drivers,
                         required_capabilities=caps, warnings=warnings))


def _select(rows, edit):
    if "match" in edit:
        _require("mesh" not in edit and "draw" not in edit, "Choose match or mesh/draw, not both")
        match = _object(edit["match"], "match", _SELECTORS)
        _require(match, "An empty draw match would edit every draw")
    else:
        match = {"mesh": edit["mesh"], "draw": edit["draw"]}
    for key, value in match.items():
        if key == "when":
            _require(type(value) is bool or isinstance(value, dict), "match.when needs a condition")
        elif key in ("material_name", "resource"):
            _require(isinstance(value, str) and value, f"match.{key} needs a name or ID")
        else:
            _require(type(value) is int and value >= 0, f"Invalid {key} index: {value!r}")
    if "mesh" in match and "draw" in match:
        address = (match["mesh"], match["draw"])
        candidates = (rows[address],) if address in rows else ()
    else:
        candidates = rows.values()
    hits = [row for row in candidates if all(
        value in row["target_components"] if key == "target_component" else row[key] == value
        for key, value in match.items())]
    expect = edit.get("expect", len(hits))
    _require(hits and type(expect) is int and len(hits) == expect,
             f"Selector {match!r} matched {len(hits)} draws" + (f", expected {expect}" if "expect" in edit else ""))
    return hits


def _merge_draw(target, edit, directions, warnings, location):
    if _STATIC in edit:
        patch = _object(edit[_STATIC], _STATIC, _PROPERTIES | _RENDER | set(_KEYWORDS))
        static = target.setdefault(_STATIC, {})
        for key, values in patch.items():
            if key in _KEYWORDS:
                other = _KEYWORDS[1] if key == _KEYWORDS[0] else _KEYWORDS[0]
                for word in _array(values, key):
                    _name(word, _KEYWORD, key)
                    _require(directions.setdefault(word, key) == key,
                             f"{location}: both enabling and disabling {word} in one patch")
                    if word in static.get(other, []):
                        static[other] = [kw for kw in static[other] if kw != word]
                        warnings.append(f"{location}: moved {word} from {other} to {key}")
                    if word not in static.setdefault(key, []):
                        static[key].append(word)
            elif key == "render_queue":
                static[key] = values
            else:
                static.setdefault(key, {}).update(_object(values, key))
    if _SLIDERS in edit:
        sliders = target.setdefault(_SLIDERS, {})
        for kind, group in _object(edit[_SLIDERS], _SLIDERS, {"floats", "colors"}).items():
            for prop, binding in _object(group, kind).items():
                sliders.setdefault(kind, {}).setdefault(prop, {}).update(_object(binding, prop))


def _upsert(manifest, key, changes):
    if not _array(changes, key):
        return []
    items = manifest.setdefault(key, [])
    index = {item["id"]: item for item in items}
    _require(len(index) == len(items), f"Ambiguous duplicate IDs in existing {key}")
    changed, seen = [], set()
    for patch in changes:
        ident = _name(_object(patch, key).get("id"), _ID, key + " ID")
        _require(ident not in seen, f"Duplicate {key} ID in patch: {ident}")
        seen.add(ident)
        current = index.get(ident, {})
        updated = {**current, **patch}
        if key == "drivers":
            if "sound" in patch:
                updated["sound"] = {**current.get("sound", {}), **_object(patch["sound"], "sound")}
            list(_driver_targets(updated, {p["id"] for p in manifest.get("parameters", [])},
                                 manifest.get("target", {}).get("components", [])))
        else:
            _check_parameter(updated)
        if updated != current:
            changed.append(ident)
            if ident not in index:
                items.append(updated)
            else:
                current.update(updated)
    return changed


def apply_materials(manifest, fragment, draw=None) -> dict:
    """Apply one JSON patch atomically. Only the caller knows payload lengths and the output version."""
    if isinstance(fragment, dict) and _LEGACY_OFFSET.intersection(fragment):
        raise ValueError(_MIGRATION)
    _object(fragment, "material patch", _DRAW_KEYS | {"draws", "parameters", "drivers"})
    fragment = deepcopy(fragment)
    edits = _array(fragment.get("draws", []), "draws")
    fields = fragment.keys() & _DRAW_KEYS
    if fields or draw is not None:
        _require(fields and isinstance(draw, (list, tuple)) and len(draw) == 2,
                 "Top-level draw fields and --draw M D must be specified together")
        edits.insert(0, dict(mesh=draw[0], draw=draw[1], **{k: fragment[k] for k in fields}))
    # Work on private copies of the affected tables. Skeletons, payload references,
    # option trees and unrelated extension data can be large and stay untouched.
    working = manifest.copy()
    for key in ("parameters", "drivers", "required_capabilities"):
        if key in manifest and (key in fragment or key == "required_capabilities"):
            working[key] = deepcopy(manifest[key])
    params = _upsert(working, "parameters", fragment.get("parameters", []))
    drivers = _upsert(working, "drivers", fragment.get("drivers", []))
    warnings, directions, changed = [], {}, []
    if _LEGACY_OFFSET.intersection(manifest):
        warnings.append(_MIGRATION)
    if edits:
        rows = {(row["mesh"], row["draw"]): row for row in _draws(manifest, warnings)}
        working["meshes"] = list(manifest["meshes"])
        ids = {p["id"] for p in working.get("parameters", [])}
        for edit in edits:
            _object(edit, "draw patch", _DRAW_KEYS | {"mesh", "draw", "match", "expect"})
            _require(edit.keys() & _DRAW_KEYS, "A draw patch requires material fields")
            for hit in _select(rows, edit):
                mi, di = hit["mesh"], hit["draw"]
                original = manifest["meshes"][mi]
                if working["meshes"][mi] is original:
                    working["meshes"][mi] = {**original, "draws": list(original["draws"])}
                draws = working["meshes"][mi]["draws"]
                if (mi, di) not in directions:
                    draws[di] = deepcopy(original["draws"][di])
                    directions[mi, di] = {}
                _merge_draw(draws[di], deepcopy(edit), directions[mi, di], warnings, f"draw {mi}/{di}")
                if len(hit["target_components"]) > 1:
                    warnings.append(f"draw {mi}/{di} is shared by target components {hit['target_components']}")
        for mi, di in directions:
            target = working["meshes"][mi]["draws"][di]
            _check_draw(target, ids)
            if target != manifest["meshes"][mi]["draws"][di]:
                changed.append(dict(mesh=mi, draw=di))
    added = []
    if fragment:
        added = _missing(_features(working), working.get("required_capabilities", []))
        if added:
            working.setdefault("required_capabilities", []).extend(added)
    modified = bool(params or drivers or changed or added)
    if modified:
        manifest.update(working)
    return dict(changed=modified, draws=changed, parameters=params, drivers=drivers,
                capabilities_added=added, warnings=list(dict.fromkeys(warnings)))
