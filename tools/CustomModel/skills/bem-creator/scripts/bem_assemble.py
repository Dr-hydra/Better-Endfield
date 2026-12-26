#!/usr/bin/env python3
"""Build reviewed ComponentN states or a CLI conversion, then apply an optional project patch.

A sibling tool checkout enables state assembly. The frozen converter also supports
the default-state and recipe routes. Inputs are read-only on all routes.
"""
from __future__ import annotations

import argparse
import copy
import json
import os
import re
import sys
import tempfile
from contextlib import closing
from pathlib import Path, PurePosixPath
from typing import Any, Dict, List, Tuple

import bem_merge
import bem_peer
import bem_project
import bem_repair
from bem_workspace import ToolError, discover_cli, load_object, new_output, run_cli


def source_tools(cli):
    """Only use the trusted CLI installation or a configured checkout for imports."""
    candidates = [Path(cli[-1]).parent]
    if repo := os.environ.get("BEM_REPO"):
        candidates.extend((Path(repo), Path(repo) / "tools/CustomModel"))
    for root in candidates:
        if all((root / name).is_file() for name in ("component_auto.py", "bem_projects.py", "bem_v1.py")):
            return root.resolve()
    return None


def need(test: bool, message: str):
    if not test:
        raise ValueError(message)


def lines(body: str) -> List[str]:
    return [s for raw in body.splitlines() if (s := raw.split(';', 1)[0].strip())]


def serialize(sec: Dict[str, str]) -> str:
    return '\n\n'.join('[' + n + ']\n' + b for n, b in sec.items()) + '\n'


class Overlay:
    """Expose only the reviewed INI in memory. All buffers come from the original Source."""
    def __init__(self, source, ini, sec):
        self.source = source
        self.path = source.path
        self.names = source.names
        self.ini = ini
        self.raw = serialize(sec).encode("utf-8")

    def read_exact(self, name):
        return self.raw if name == self.ini else self.source.read_exact(name)


def catalogs_with_legacy_aliases(root, database):
    """Use a recorded alias only for its exact native snapshot and component."""
    database = copy.deepcopy(database)
    path = root / "catalog/identities/verified-legacy-aliases.json"
    if not path.is_file():
        path = root / "catalog/verified-legacy-aliases.json"
    if not path.is_file():
        return database
    verified = load_object(path)
    for catalog in database:
        version = catalog.get("source_snapshot", {}).get("manifest_version")
        if not version or version != verified.get("manifest_version"):
            continue
        row = verified.get("characters", {}).get(catalog["character_id"], {})
        for alias, cid in row.get("entries", {}).items():
            proof = row.get("evidence", {}).get(alias, {})
            native = catalog["components"].get(str(cid))
            mesh = proof.get("native_mesh_id")
            if (native and mesh and mesh == native.get("evidence", {}).get("mesh_id")
                    and proof.get("native_component") == cid
                    and proof.get("native_mesh_name") == native.get("mesh_name")
                    and proof.get("original_index_count") == native.get("original_index_count")):
                catalog["entries"].setdefault(alias, cid)
    return database


def normalize_variable_syntax(sec: Dict[str, str]) -> Tuple[Dict[str, str], List[Dict[str, Any]]]:
    sec = copy.deepcopy(sec)
    changes = []
    for name, body in sec.items():
        output = []
        for line in body.splitlines():
            if re.match(r'\s*(?:filename|data)\s*=', line):
                output.append(line)
                continue
            canonical = re.sub(r'\$([A-Za-z_]\w*)(?![\w\\])', lambda m: '$' + m[1].lower(), line)
            if name == 'Constants':
                m = re.fullmatch(r'\s*((?:(?:global|persist)\s+)+)(\$\w+)(?:\s*=\s*([^;]+))?\s*(?:;.*)?', canonical)
                if m and 'global' in m[1].split():
                    canonical = 'global ' + ('persist ' if 'persist' in m[1].split() else '') + m[2] + ' = ' + (m[3].strip() if m[3] else '0')
            if canonical != line:
                changes.append({'section': name, 'source': line, 'normalized': canonical})
            output.append(canonical)
        sec[name] = '\n'.join(output)
    return sec, changes


def state_review(sec):
    from bem_ini import Section
    from bem_state_probe import cycle_states
    from convert_efmi_poc import parse_ini_constants
    constants = {"$" + k: v for k, v in parse_ini_constants(sec.get("Constants", "")).items()}
    dynamic = {"$object_detected": 1, "$mod_enabled": 1, "$lod_level": 0, "$lod_detected": 0, "DRAW_TYPE": 4}
    table = {name: Section(name, 0, body) for name, body in sec.items()}
    states, truncated, assumptions = cycle_states([("", table)], constants, dynamic, 64)
    if truncated:
        raise ToolError("STATE_SPACE", "The fixed-appearance format permits 64 looks. "
                        "Use composable option_groups and component_rules for this source.")
    return {"states": states, "state_count": len(states), "guard_assumptions": assumptions}


def override_constants(sec: Dict[str, str], state: Dict[str, Any]) -> Dict[str, str]:
    sec = copy.deepcopy(sec)
    for var, val in state.items():
        pattern = r'(?m)^(\s*global\s+(?:persist\s+)?' + re.escape(var) + r'\s*=\s*)-?\d+[ \t]*(;[^\n]*)?$'
        sec['Constants'], n = re.subn(pattern, lambda m: m[1] + str(val), sec['Constants'])
        need(n == 1, f"STATE_DEFAULT: expected one assignment to {var}")
    return sec


def remove_zero_draws(sec: Dict[str, str]) -> Tuple[Dict[str, str], List[Dict[str, Any]]]:
    sec = copy.deepcopy(sec)
    evidence = []
    for name, body in sec.items():
        if not name.startswith('CommandList'):
            continue
        kept = []
        for line in body.splitlines():
            statement = line.split(';', 1)[0].strip()
            zero = bool(re.fullmatch(r'drawindexed\s*=\s*0\s*,\s*\d+\s*,\s*-?\d+', statement) or
                        re.fullmatch(r'drawindexedinstanced\s*=\s*0\s*,\s*INSTANCE_COUNT\s*,\s*\d+\s*,\s*-?\d+\s*,\s*FIRST_INSTANCE', statement))
            if zero:
                evidence.append({'section': name, 'statement': statement})
            else:
                kept.append(line)
        sec[name] = '\n'.join(kept)
    return sec, evidence


def normalize_entries(sec, entries):
    """Reuse the same checked lowering as the repair command. Never discard a callback."""
    import component_auto
    from efmi_source import sections

    def check():
        for entry in entries:
            callback = component_auto.validate_entry(sec, entry)
            need(callback in sec, f"ENTRY_CALLBACK: missing [{callback}]")

    try:
        check()
        return sec, []
    except ValueError:
        pass
    with tempfile.TemporaryDirectory(prefix="bem-entry-") as folder:
        src, dst = Path(folder) / "source.ini", Path(folder) / "normalized.ini"
        src.write_text(serialize(sec), encoding="utf-8")
        report = bem_repair.entry_normalize(src, dst, zero_draw_policy="refuse")
        if not report["ok"] or not report["written"]:
            raise ToolError("ENTRY_PROGRAM", "Review the unresolved entry or supply a recipe.",
                            entries=report.get("refused_sections"))
        sec = sections(dst.read_text(encoding="utf-8-sig"))
        check()
        return sec, report["lowered"]


def auto_repair_draw_counts(src, ini, sec, entries, accept_truncation=False):
    """Check resolved, active draws. Never assume a filename, stride, start or binding."""
    import component_auto as auto
    from efmi_source import value

    state = auto.default_constants(sec)
    sec = dict(sec)
    repairs = []
    for entry in entries:
        callback = auto.validate_entry(sec, entry)
        if lines(sec[callback]) == ["drawindexed = INDEX_COUNT, FIRST_INDEX, 0"]:
            continue
        draws = auto.selected_draws(sec, callback, static_constants=state)
        if not draws:
            continue
        buffers = draws[0]["buffers"]
        if not all(not d["bindings"] and d["base"] == 0 and d["buffers"] == buffers for d in draws):
            raise ToolError("DRAW_STATE", "Changing buffers, textures or base vertices need a reviewed recipe.",
                            callback=callback)
        ib = buffers.get("ib")
        need(ib in sec, f"INDEX_RESOURCE: {callback} has no static IB")
        fmt = value(sec[ib], "format") or ""
        width = {"R16_UINT": 2, "R32_UINT": 4}.get(fmt.removeprefix("DXGI_FORMAT_"))
        need(width, f"INDEX_FORMAT: {ib} uses {fmt}")
        # Match the exact file in the source directory. The builder still enforces its byte limit.
        filename = value(sec[ib], "filename")
        need(filename, f"INDEX_RESOURCE: missing filename on {ib}")
        relative = PurePosixPath(ini).parent / filename.replace("\\", "/")
        path = (src.path / relative).resolve()
        need(str(relative) in src.names and path.is_relative_to(src.path.resolve()), f"INDEX_PATH: {relative}")
        need(path.stat().st_size % width == 0, f"INDEX_FORMAT: truncated {relative}")
        changed = False
        for draw in draws:
            count = draw["count"]
            if draw["start"] + count <= path.stat().st_size // width:
                continue
            result = bem_repair.clamp_ib(path, draw["start"], count, width, accept_truncation)
            draw["count"] = result["clamped_count"]
            repairs.append(dict(component=entry["target"], callback=callback, resource=ib, ib_file=str(relative),
                                stride=width, first=draw["start"], original_requested=count,
                                clamped_indices=draw["count"], truncated_indices=count - draw["count"]))
            changed = True
        if changed:
            # Lower this state's actual resolved draws only. A textual replacement would also
            # change inactive branches or another entry using the same nested command list.
            isolated = f"CommandListBEMAdjusted{entry['source_component']}"
            need(isolated not in sec, f"ENTRY_NAME_TAKEN: {isolated}")
            sec[isolated] = "\n".join([f"{slot} = {name}" for slot, name in buffers.items()] +
                                      [f"drawindexed = {d['count']}, {d['start']}, 0" for d in draws])
            field = entry["section"]
            sec[field], n = re.subn(r"(\bref\s+)" + re.escape(callback) + r"\b",
                                    lambda match: match[1] + isolated, sec[field])
            need(n == 1, f"ENTRY_CALLBACK: ambiguous {callback}")
    return sec, repairs


def append_unique(rows: List[Any], item: Any) -> int:
    for i, old in enumerate(rows):
        if old == item:
            return i
    rows.append(item)
    return len(rows) - 1


def merge_into(out, part) -> Dict[str, Any]:
    need(out.m['target'] == part.m['target'], 'APPEARANCE_TARGET')
    # prepare_builder can promote even a single look for 32-byte skin streams.
    # Preserve that look's exact draw order when adding it to a multi-state project.
    def ref(key):
        return out.payload(part.payloads[key])
    tm, mm = {}, {}
    for i, raw in enumerate(part.m['textures']):
        t = copy.deepcopy(raw)
        t['payload'] = ref(t['payload'])
        tm[i] = append_unique(out.m['textures'], t)
    for i, raw in enumerate(part.m['meshes']):
        m = copy.deepcopy(raw)
        if 'indices' in m:
            m['indices'] = ref(m['indices'])
        else:
            data = bytearray()
            for draw in m['draws']:
                draw['start'] = len(data) // m['index_size']
                data.extend(part.payloads[draw.pop('indices')])
            m['indices'] = out.payload(data)
            m['index_count'] = len(data) // m['index_size']
        for s in m['streams']:
            s['payload'] = ref(s['payload'])
        for d in m['draws']:
            d['textures'] = [tm[n] for n in d['textures']]
        mm[i] = append_unique(out.m['meshes'], m)
    if 'component_rules' in part.m:
        need(len(part.m['option_groups']) == 1 and len(part.m['option_groups'][0]['choices']) == 1,
             "STATE_SOURCE: expected a single prepared source look")
        app = dict(components=[])
        for rule in part.m['component_rules']:
            need(len(rule['candidates']) == 1, "STATE_SOURCE: multiple candidates on a prepared look")
            item = copy.deepcopy(rule['candidates'][0])
            item.pop('when', None)
            app['components'].append(dict(item, target=rule['target']))
    else:
        app = copy.deepcopy(part.m['appearances'][0])
    for op in app['components']:
        if op['operation'] == 'replace':
            op['mesh'] = mm[op['mesh']]
    return app


def assemble_states(source, scratch, root, ini, accept_truncation, game_baseline):
    if str(root) not in sys.path:
        sys.path.insert(0, str(root))
    import bem_v1 as bem
    import bem_projects
    import component_auto
    from bem_export import prepare_builder
    from convert_efmi_poc import Source
    from efmi_shapes import require_shape_binding

    need(source.is_dir(), "STATE_SOURCE: extract the source directory first or use a reviewed recipe")
    if ini:
        need((source / ini).resolve().is_relative_to(source.resolve()), "ENTRY_PATH: INI escapes source")
    merged = bem_merge.merge(source, ini)
    docs = merged.documents()
    if len(docs) != 1 or docs[0][0] != merged.entry:
        raise ToolError("ENTRY_SCOPE", "Review the active INIs with bem_merge.py and provide a recipe.",
                        entry=merged.entry, active=[path for path, _ in docs], notes=merged.notes)
    require_shape_binding(source, None)
    ini, document = docs[0]
    sec, syntax = normalize_variable_syntax({name: section.body for name, section in document.items()})
    catalogs = catalogs_with_legacy_aliases(root, component_auto.catalogs())
    catalog, entries = component_auto.match_catalog(sec, catalogs)
    sec, lowered = normalize_entries(sec, entries)
    sec, zeros = remove_zero_draws(sec)
    review = state_review(sec)
    repairs, warnings, states = [], [], []
    output = None
    with closing(Source(source)) as src:
        for number, state in enumerate(review["states"]):
            active = override_constants(sec, state)
            active, fixes = auto_repair_draw_counts(src, ini, active, entries, accept_truncation)
            repairs.extend(dict(fix, state=number) for fix in fixes)
            part, evidence = component_auto.prepare(Overlay(src, ini, active), ini, database=[catalog])
            warnings.extend(row for row in evidence.get("warnings", []) if row not in warnings)
            if output is None:
                output = bem.Builder(part.m["package_id"], part.m["name"], part.m["author"],
                                     part.m["version"], part.m["target"], catalog)
            appearance = merge_into(output, part)
            appearance.update(id=f"state_{number}", name=f"外观 {number + 1}" if state else "默认外观",
                              description=", ".join(f"{k}={v}" for k, v in state.items()))
            output.m["appearances"].append(appearance)
            states.append(dict(id=appearance["id"], values=state))
    output.m["default_appearance_id"] = states[0]["id"]
    prepare_builder(output)
    bem.require_game_baseline(output.m, game_baseline, catalog)
    project = scratch / "assembled"
    project.mkdir()
    bem_projects._stage_project(output.m, output.payloads, project)
    evidence = dict(mode="states", entry=ini, character=catalog["character_id"],
                    entries=entries, states=states, assumptions=review.get("guard_assumptions", {}),
                    ib_repairs=repairs, lowered=lowered, zero_draws=zeros, normalized=len(syntax),
                    scrubbed=len(merged.scrubbed), warnings=warnings, notes=merged.notes)
    return project, evidence


def assemble_source(source_path, output_bem, package_name=None, peer_root=None, *, mode="auto",
                    recipe=None, ini=None, package_id=None, author=None, package_version=None,
                    game_baseline=None, patch=None, draw=None, accept_truncation=False,
                    cli_path=None, deformations=None):
    source, output = Path(source_path).resolve(), new_output(output_bem)
    if output.suffix.lower() not in (".bem", ".zip"):
        raise ToolError("OUTPUT_PATH", "Choose a fresh .bem or single-model .zip.")
    cli = discover_cli(cli_path)
    root = source_tools(cli)
    if mode == "auto":
        mode = "states" if source.is_dir() and root and not (recipe or deformations) else "default"
    if mode == "states" and (recipe or deformations or not root):
        raise ToolError("STATE_TOOLS", "For states use BEM_REPO with a source checkout. "
                        "For a recipe or shape spec use --mode auto.")
    if mode != "states" and accept_truncation:
        raise ToolError("TRUNCATION_MODE", "--accept-truncation applies to reviewed states only.")
    if recipe and ini:
        raise ToolError("RECIPE_INI", "Set the source INI in the recipe when using --recipe.")
    changes = load_object(patch) if patch else {}
    metadata = changes.setdefault("package", {})
    for k, v in (("name", package_name), ("package_id", package_id), ("author", author), ("version", package_version)):
        if v is not None:
            need(k not in metadata or metadata[k] == v, f"PACKAGE: conflicting {k}")
            metadata[k] = v
    if "game_baseline" in changes:
        need(game_baseline is None, "BASELINE: pass a baseline once")
        values = bem_project.baseline(changes.pop("game_baseline"))
        game_baseline = ",".join(f"{key}={v}" for key, v in values.items())
    try:
        with tempfile.TemporaryDirectory(prefix="bem-source-") as temp:
            scratch = Path(temp)
            if mode == "states":
                candidate, evidence = assemble_states(source, scratch, root, ini, accept_truncation, game_baseline)
            else:
                candidate = scratch / "conversion.bem"
                options = []
                for key, value in (("--recipe", recipe), ("--ini", ini), ("--deformations", deformations),
                                   ("--game-baseline", game_baseline)):
                    if value is not None:
                        options.extend((key, value))
                report = run_cli(cli, "convert", source, "-o", candidate, *options)
                evidence = dict(mode="recipe" if recipe else "default", issues=report.get("issues", []))
                if not recipe:
                    evidence["scope"] = "Converter default selection only. Compare reachable source states separately."
            result = bem_project.apply(candidate, changes, output, draw=draw, cli_path=cli[-1])
    except (ValueError, OSError, bem_repair.Refused) as exc:
        if not peer_root or not source.is_dir():
            raise
        needs = bem_peer.missing_from_target(source)
        if not needs:
            raise
        raise ToolError("MISSING_ASSETS", str(exc), peers=bem_peer.search(needs, Path(peer_root), source),
                        hint="Check each candidate and its consumer. No files were borrowed.") from exc
    result.update(success=True, source=str(source), conversion=evidence, render_verified=False,
                  package_id=result["package"]["package_id"], name=result["package"]["name"],
                  output_bytes=output.stat().st_size)
    if mode == "states":
        result.update(appearances=len(evidence["states"]), character=evidence["character"],
                      ib_repairs=evidence["ib_repairs"])
    return result


def main(argv=None):
    parser = bem_project.Parser(description=__doc__)
    parser.add_argument("source_path", type=Path, help="source directory or CLI-supported archive")
    parser.add_argument("-o", "--output", dest="output_bem", type=Path, required=True)
    parser.add_argument("--mode", choices=("auto", "states", "default"), default="auto",
                        help="auto uses directory state assembly when source modules are present, "
                             "otherwise the converter's default selection or the supplied recipe")
    parser.add_argument("--cli", dest="cli_path")
    parser.add_argument("--ini")
    parser.add_argument("--recipe", type=Path)
    parser.add_argument("--deformations", type=Path)
    parser.add_argument("--name", dest="package_name")
    parser.add_argument("--package-id", help="reuse the published ID for an update")
    parser.add_argument("--author")
    parser.add_argument("--package-version")
    parser.add_argument("--game-baseline")
    parser.add_argument("--patch", type=Path, help="optional bem_project.py patch")
    parser.add_argument("--draw", type=int, nargs=2, metavar=("MESH", "DRAW"))
    parser.add_argument("--accept-truncation", action="store_true", help="accept reviewed whole-triangle IB tail loss")
    parser.add_argument("--peer-root", type=Path, help="report candidates for missing files on failure")
    try:
        result = assemble_source(**vars(parser.parse_args(argv)))
    except bem_repair.Refused as exc:
        result = exc.as_dict()
    except (ValueError, OSError, TypeError, AttributeError, SyntaxError, ArithmeticError,
            RecursionError, ImportError, KeyError, IndexError) as exc:
        result = bem_project.failure(exc)
    print(json.dumps(result, ensure_ascii=False, allow_nan=False))
    return 0 if result["ok"] else 2


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
    sys.exit(main())
