#!/usr/bin/env python3
"""Audit the three-way agreement between ledger, report and artifact.

Accept a task list or an object with a tasks array. Compare the available evidence:

* declared appearance counts that cannot be true
* disclosure fields (``excluded_features``, ``limitations``) that are silently absent
* ledger names/ids that no longer match the artifact on disk
* artifacts that vanished or were moved

Reads BEM manifests with the standard library only: the manifest block is stored
uncompressed, so no zstd is needed to inspect metadata. Payload verification is out
of scope here; run the tool's own validator for that.

Usage:
    python bem_audit.py --tasks tasks.json --reports reports --json
    python bem_audit.py --package model.bem --json
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import sys
import zipfile
import zlib
from pathlib import Path

HEADER = struct.Struct("<8sHHIQQII")
MAGIC = b"BEM\x00PKG\x00"
SUPPORTED_MINOR = tuple(range(7))
DISCLOSURE = ("excluded_features", "limitations")
READ_ERRORS = (ValueError, OSError, TypeError, KeyError, AttributeError, IndexError, ArithmeticError,
               RuntimeError, zipfile.BadZipFile, zlib.error, EOFError, struct.error)


def unique_fields(pairs):
    row = {}
    for key, value in pairs:
        if key in row:
            raise ValueError(f"Duplicate JSON key: {key}")
        row[key] = value
    return row


def parse_json(raw: bytes) -> dict:
    def nonfinite(value):
        raise ValueError(f"Non-finite JSON value: {value}")
    def finite(text):
        value = float(text)
        return value if math.isfinite(value) else nonfinite(text)
    result = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique_fields,
                        parse_constant=nonfinite, parse_float=finite)
    if not isinstance(result, dict):
        raise ValueError("Expected a JSON object")
    return result


def _zip_manifest(path: Path, assets: dict | None = None) -> tuple[dict, int | None]:
    with zipfile.ZipFile(path) as archive:
        entries = [item for item in archive.infolist() if not item.is_dir()]
        names = [item.filename.replace("\\", "/") for item in entries]
        roots = {name.split("/", 1)[0] for name in names if "/" in name}
        name = "manifest.json"
        if name not in names and len(roots) == 1:
            name = next(iter(roots)) + "/manifest.json"
        if names.count(name) != 1:
            if name not in names and any(n.lower().endswith(".bem") for n in names):
                raise ValueError("ZIP_COLLECTION: unpack the collection and select a .bem member")
            raise ValueError("Expected one BEM manifest.json at the root or inside one folder")
        if any(n.lower().endswith(".bem") and not n.startswith(name.removesuffix("manifest.json") + "ui/") for n in names):
            raise ValueError("ZIP_COLLECTION: do not mix single-model and collection layouts")
        if assets is not None:
            prefix = name.removesuffix("manifest.json")
            for key, file in (("preview", "preview.png"), ("ui", "ui/index.html")):
                if prefix + file in names:
                    assets[key] = prefix + file
        item = entries[names.index(name)]
        if not 0 < item.file_size <= 4 * 1024**2:
            raise ValueError("Invalid ZIP manifest size")
        m = parse_json(archive.read(item))
    if "package_id" not in m or "target" not in m:
        raise ValueError("Not a BEM package manifest")
    version = m.get("format_version")
    if version is None:
        # No binary header. Never infer a minor from option_groups or the filename.
        return m, None
    if version not in [f"1.{v}" for v in SUPPORTED_MINOR]:
        raise ValueError(f"Unsupported ZIP format_version: {version!r}")
    return m, int(version[-1])


def read_manifest(path: Path, *, assets: dict | None = None) -> tuple[dict, int | None]:
    """Header + JSON only. A ZIP may lack an explicit format_version."""
    with path.open("rb") as stream:
        head = stream.read(HEADER.size)
        if head.startswith(b"PK\x03\x04"):
            return _zip_manifest(path, assets)
        if len(head) != HEADER.size:
            raise ValueError("truncated BEM header")
        magic, major, minor, header_size, file_size, manifest_size, count, flags = HEADER.unpack(head)
        if magic != MAGIC or major != 1 or minor not in SUPPORTED_MINOR:
            raise ValueError(f"unsupported container magic/version ({magic!r}, {major}.{minor})")
        if header_size != HEADER.size or flags:
            raise ValueError("unexpected header size or flags")
        if file_size != path.stat().st_size:
            raise ValueError(f"header file_size {file_size} != on-disk {path.stat().st_size}")
        if not 0 < manifest_size <= 4 * 1024**2 or header_size + manifest_size + count * 32 > file_size:
            raise ValueError("implausible manifest or directory size")
        manifest = parse_json(stream.read(manifest_size))
        if ("option_groups" in manifest) != (minor >= 1):
            raise ValueError("manifest/version mismatch on option_groups")
        if assets is not None:
            assets.update({k: manifest[k] for k in ("preview", "ui") if k in manifest})
        return manifest, minor


def selection_space(manifest: dict) -> tuple[int | None, bool]:
    """Count distinct effective selections. Hidden groups contribute one null choice.

    Keep only assignments still needed by later predicates. Independent groups
    share a suffix even for very large products. An expensive dependent case
    returns unknown, never a guessed count or a ledger mismatch.
    """
    if "option_groups" not in manifest:
        return len(manifest["appearances"]), True
    groups = manifest["option_groups"]
    positions = {}
    choices = []
    checks = [[] for _ in range(len(groups) + 1)]
    last_use = {}

    def refs(node):
        if isinstance(node, bool):
            return set()
        if not isinstance(node, dict) or len(node) != 1:
            raise ValueError("Invalid selection predicate")
        op, args = next(iter(node.items()))
        if op == "eq":
            key, choice = args
            if key not in positions or choice not in choices[positions[key]]:
                raise ValueError(f"Unresolved choice: {key} / {choice}")
            return {key}
        if op == "not":
            return refs(args)
        if op not in ("all", "any") or not isinstance(args, list) or not args:
            raise ValueError(f"Invalid selection predicate {op}")
        return set().union(*(refs(a) for a in args))

    for index, group in enumerate(groups):
        for name in refs(group.get("available_when", True)):
            last_use[name] = index
        key = group["id"]
        values = tuple(c["id"] for c in group.get("choices", group.get("options", [])))
        if key in positions or not values or len(set(values)) != len(values):
            raise ValueError(f"Invalid option group {key}")
        positions[key] = index
        choices.append(values)
    for node in manifest.get("selection_constraints", []):
        names = refs(node)
        at = 1 + max((positions[g] for g in names), default=-1)
        for name in names:
            last_use[name] = max(last_use.get(name, 0), at)
        checks[at].append(node)
    carry = [tuple(key for key, end in last_use.items() if positions[key] < i <= end)
             for i in range(len(groups) + 1)]

    def evaluate(node, state):
        if isinstance(node, bool):
            return node
        op, arg = next(iter(node.items()))
        if op == "eq":
            return state[arg[0]] == arg[1]
        if op == "not":
            return not evaluate(arg, state)
        return (all if op == "all" else any)(evaluate(a, state) for a in arg)

    states = {(): 1}
    work = 0
    for i in range(len(groups) + 1):
        pending = {}
        for values, count in states.items():
            state = dict(zip(carry[i], values))
            if not all(evaluate(rule, state) for rule in checks[i]):
                continue
            if i == len(groups):
                pending[()] = pending.get((), 0) + count
                continue
            group = groups[i]
            domain = choices[i] if evaluate(group.get("available_when", True), state) else (None,)
            work += len(domain)
            if work > 250000:
                return None, False
            for value in domain:
                state[group["id"]] = value
                suffix = tuple(state[key] for key in carry[i + 1])
                pending[suffix] = pending.get(suffix, 0) + count
        states = pending
    return states.get((), 0), True


def saved_assignments(manifest: dict) -> int:
    """Fixed appearance records. Composable packages store rules and choices instead."""
    return len(manifest.get("appearances") or [])


def audit_package(path: Path, expected: dict | None = None, report: dict | None = None) -> list[dict]:
    issues: list[dict] = []
    if not path.is_file():
        return [{"code": "ARTIFACT_MISSING", "file": str(path),
                 "detail": "Ledger points at a file that is not on disk."}]
    try:
        manifest, minor = read_manifest(path)
        count, exact = selection_space(manifest)
    except READ_ERRORS as exc:
        return [{"code": "ARTIFACT_UNREADABLE", "file": str(path), "detail": str(exc)}]

    if expected:
        if "package_id" in expected and manifest.get("package_id") != expected["package_id"]:
            issues.append({"code": "PACKAGE_ID_DRIFT", "file": str(path),
                           "detail": f"{manifest.get('package_id')} != ledger {expected.get('package_id')}"})
        if "name" in expected and manifest.get("name") != expected["name"]:
            issues.append({"code": "PACKAGE_NAME_DRIFT", "file": str(path),
                           "detail": f"{manifest.get('name')!r} != ledger {expected.get('name')!r}"})
        declared = expected.get("format_version")
        if declared and minor is not None and declared != f"1.{minor}":
            issues.append({"code": "FORMAT_VERSION_DRIFT", "file": str(path),
                           "detail": f"manifest 1.{minor} != ledger {declared}"})
        recorded = expected.get("appearance_count")
        stored = saved_assignments(manifest)
        if exact and type(recorded) is int and recorded != count:
            issues.append({
                "code": "APPEARANCE_COUNT_MISMATCH", "file": str(path),
                "detail": f"ledger {recorded} != manifest {count} (stored appearances: {stored})",
            })

    if report is not None:
        for field in DISCLOSURE:
            if field not in report:
                issues.append({
                    "code": "DISCLOSURE_ABSENT", "file": str(path), "field": field,
                    "detail": f"Report omits '{field}'. Nothing forces it, so a reader cannot "
                              f"tell whether the package hides something or simply forgot to say.",
                })
        for field in ("offline_validated", "appearance_review_complete"):
            if report.get(field) is not True:
                issues.append({"code": "CLAIM_NOT_TRUE", "file": str(path), "field": field,
                               "detail": f"Report does not assert {field}=true."})
    return issues


def audit_ledger(tasks_path: Path, reports_dir: Path | None) -> dict:
    state = json.loads(tasks_path.read_text(encoding="utf-8-sig"))
    tasks = state.get("tasks") if isinstance(state, dict) else state
    if not isinstance(tasks, list) or not all(isinstance(row, dict) for row in tasks):
        raise ValueError("Expected a task list or an object with a tasks array")

    def resolve(name):
        path = Path(name)
        if path.is_absolute():
            return path
        local = tasks_path.parent / path
        return local if local.exists() or not path.exists() else path

    summary = {"tasks": len(tasks), "success": 0, "failure": 0, "other": 0,
               "artifacts_checked": 0, "issues": []}
    by_code: dict[str, int] = {}

    for task in tasks:
        status = {"success": "成功", "failed": "失败", "failure": "失败"}.get(task.get("status"), task.get("status"))
        if status == "成功":
            summary["success"] += 1
        elif status == "失败":
            summary["failure"] += 1
        else:
            summary["other"] += 1
            continue
        if status != "成功":
            continue
        output = task.get("output_path")
        if not output:
            summary["issues"].append({"code": "LEDGER_NO_OUTPUT", "task_id": task.get("id"),
                                      "detail": "Successful task without an output path."})
            continue
        report = None
        report_path = resolve(task["report_path"]) if task.get("report_path") else None
        if reports_dir is not None and (report_path is None or not report_path.is_file()):
            name = f"{task.get('id')}.final-result.json"
            if Path(name).name != name:
                raise ValueError("Invalid report ID")
            report_path = reports_dir / name
        if report_path is not None:
            try:
                report = parse_json(report_path.read_bytes())
            except READ_ERRORS as exc:
                summary["issues"].append({"code": "REPORT_UNREADABLE", "task_id": task.get("id"),
                                          "file": str(report_path), "detail": str(exc)})
        for issue in audit_package(resolve(output), task, report):
            issue["task_id"] = task.get("id")
            summary["issues"].append(issue)
        summary["artifacts_checked"] += 1

    for issue in summary["issues"]:
        by_code[issue["code"]] = by_code.get(issue["code"], 0) + 1
    summary["issues_by_code"] = dict(sorted(by_code.items(), key=lambda item: -item[1]))
    summary["clean"] = not summary["issues"]
    return summary


def render(summary: dict) -> str:
    lines = [
        f"tasks         : {summary['tasks']} "
        f"({summary['success']} success, {summary['failure']} failure, {summary['other']} open)",
        f"artifacts     : {summary['artifacts_checked']} checked",
        f"issues        : {len(summary['issues'])}",
    ]
    if summary["issues_by_code"]:
        lines.append("")
        lines.append("BY CODE")
        for code, count in summary["issues_by_code"].items():
            lines.append(f"  {count:4d}  {code}")
    if summary["issues"]:
        lines.append("")
        lines.append("DETAIL (first 40)")
        for issue in summary["issues"][:40]:
            tag = issue.get("task_id") or "-"
            lines.append(f"  [{tag}] {issue['code']}: {str(issue.get('detail'))[:150]}")
        if len(summary["issues"]) > 40:
            lines.append(f"  ... {len(summary['issues']) - 40} more")
    else:
        lines.append("")
        lines.append("No discrepancies in the supplied evidence.")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Audit ledger/report/artifact agreement.")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--tasks", help="path to tasks.json")
    parser.add_argument("--reports", help="directory holding <task-id>.final-result.json")
    mode.add_argument("--package", help="audit a single .bem or single-model ZIP")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    if args.package:
        try:
            manifest, minor = read_manifest(Path(args.package))
            count, exact = selection_space(manifest)
        except READ_ERRORS as error:
            print(json.dumps({"error": "ARTIFACT_UNREADABLE", "detail": str(error)}, ensure_ascii=False)
                  if args.json else str(error))
            return 2
        payload = {
            "file": args.package,
            "format_version": f"1.{minor}" if minor is not None else None,
            "scope": "manifest",
            "package_id": manifest.get("package_id"),
            "name": manifest.get("name"),
            "appearances_stored": saved_assignments(manifest),
            "option_groups": len(manifest.get("option_groups") or []),
            "selection_space": count,
            "selection_exact": exact,
            "capabilities": manifest.get("required_capabilities"),
        }
        print(json.dumps(payload, ensure_ascii=False, indent=2) if args.json else
              "\n".join(f"{key:20s}: {value}" for key, value in payload.items()))
        return 0

    try:
        summary = audit_ledger(Path(args.tasks), Path(args.reports) if args.reports else None)
    except READ_ERRORS as error:
        print(json.dumps({"error": "LEDGER_UNREADABLE", "detail": str(error)}, ensure_ascii=False)
              if args.json else str(error))
        return 2
    if args.json:
        print(json.dumps(summary, ensure_ascii=False, indent=2))
    else:
        print(render(summary))
    return 0 if summary["clean"] else 1


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    raise SystemExit(main())
