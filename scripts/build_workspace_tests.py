#!/usr/bin/env python3
"""Explicitly build registered offline Windows tests. Never build or deploy a release."""
from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import platform
import subprocess
import sys

sys.dont_write_bytecode = True
from run_workspace_tests import (build_revision, safe_output, source_path, source_record,
                                 utc_now, validate_registry)
from workspace_config import load_workspace, write_if_changed


def output(ws, name):
    return safe_output(ws, ws.path("paths.build", name))


def cmake_targets(build, configuration, expected):
    """Map the requested executables and support DLLs to actual generated targets."""
    replies = build / ".cmake/api/v1/reply"
    index = max(replies.glob("index-*.json"), key=lambda path: path.stat().st_mtime_ns)
    def document(path):
        return path.read_text(encoding="utf-8")
    model = json.loads(document(index))["reply"]["codemodel-v2"]
    configs = json.loads(document(replies / model["jsonFile"]))["configurations"]
    config = next((item for item in configs if item["name"] == configuration), None)
    if config is None:
        raise ValueError(f"Missing CMake configuration {configuration} in {build}")
    targets = set()
    actual = {}
    names = {path.name for path in expected}
    for target in config["targets"]:
        record = json.loads(document(replies / target["jsonFile"]))
        for artifact in record.get("artifacts", []):
            path = (build / artifact["path"]).resolve()
            if path.name in names:
                actual[path.name] = path
            if path in expected:
                targets.add(target["name"])
    for path in expected:
        if actual.get(path.name) != path:
            raise ValueError(f"Catalog expects {path}, CMake reports {actual.get(path.name, 'no target')}")
    return sorted(targets)


def build_cmake(ws, suites, env):
    entry = suites[0]["entry"]
    build = output(ws, entry["build_dir"])
    config = entry["configuration"]
    cmake = ws.command("tools.cmake")
    query = safe_output(ws, build / ".cmake/api/v1/query/codemodel-v2")
    query.parent.mkdir(parents=True, exist_ok=True)
    query.touch()
    configure = [cmake, "-S", str(source_path(ws.root, entry["cmake_source"])),
                 "-B", str(build), f"-DCMAKE_BUILD_TYPE={config}"]
    subprocess.run(configure, cwd=ws.root, env=env, check=True)
    expected = {output(ws, path) for suite in suites for path in suite["entry"]["artifacts"]}
    targets = cmake_targets(build, config, expected)
    command = [cmake, "--build", str(build), "--config", config, "--parallel", "--target", *targets]
    subprocess.run(command, cwd=ws.root, env=env, check=True)
    return command


def build_dotnet(ws, entry, env):
    # ActionIniPreservation retains its original explicit next/ root.
    build = output(ws, "next") if entry["executable"].startswith("next/") else ws.path("paths.build")
    args = [str(source_path(ws.root, entry["project"])), f"-p:Configuration={entry['configuration']}",
            "-p:Platform=AnyCPU", f"-p:BEWorkspaceBuildRoot={build}", "--nologo"]
    dotnet = ws.command("tools.dotnet")
    command = [dotnet, "build", *args]
    subprocess.run(command, cwd=ws.root, env=env, check=True)
    dll = subprocess.check_output([dotnet, "msbuild", *args, "-getProperty:TargetPath"],
                                  cwd=ws.root, env=env, text=True).strip()
    expected = output(ws, entry["executable"])
    if Path(dll).resolve().with_suffix(".exe") != expected:
        raise ValueError(f"Catalog expects {expected}, MSBuild reports {dll}")
    return command


def build_group(ws, suites):
    entry = suites[0]["entry"]
    env = ws.env()
    source = source_record(ws.root)
    if not source.get("code_revision"):
        raise ValueError(source.get("error", "Current source revision unavailable"))
    for suite in suites:
        receipt = output(ws, suite["entry"]["receipt"])
        write_if_changed(receipt, json.dumps({"suite_id": suite["id"], "build_succeeded": False}) + "\n")
    command = build_dotnet(ws, entry, env) if entry.get("project") else build_cmake(ws, suites, env)
    version = subprocess.check_output([command[0], "--version"], cwd=ws.root, text=True, env=env).strip()
    after = source_record(ws.root)
    for suite in suites:
        entry = suite["entry"]
        revision = build_revision(suite, source)
        if build_revision(suite, after) != revision:
            raise ValueError(f"{suite['id']}: sources changed during build, rebuild before formal verification")
        artifacts = []
        for name in entry["artifacts"]:
            artifact = output(ws, name)
            if not artifact.is_file():
                raise ValueError(f"Missing build output {artifact}")
            stat = artifact.stat()
            artifacts.append({"path": name, "size": stat.st_size, "mtime_ns": stat.st_mtime_ns})
        receipt = dict(schema_version=1, suite_id=suite["id"], source_commit=source["commit"],
                       code_revision=revision, build_succeeded=True, configuration=entry["configuration"],
                       tool_revision=version, build_command=command, built_at=utc_now(), artifacts=artifacts)
        write_if_changed(output(ws, entry["receipt"]), json.dumps(receipt, indent=2) + "\n")
        print("Built", suite["id"], flush=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace-config", type=Path)
    parser.add_argument("--suite", action="append")
    parser.add_argument("--module", action="append")
    args = parser.parse_args(argv)
    ws = load_workspace(args.workspace_config)
    catalog = json.loads((ws.root / "config/test-suites.json").read_text(encoding="utf-8-sig"))
    groups = defaultdict(list)
    for suite in validate_registry(catalog, ws.root):
        entry = suite["entry"]
        if not entry.get("receipt") or suite["kind"] in {"game", "device"}:
            continue
        if args.suite and suite["id"] not in args.suite or args.module and suite["module"] not in args.module:
            continue
        if platform.system() not in suite.get("host_platform", [platform.system()]):
            continue
        # Optional generated fixtures must never block the standalone host tests.
        key = (entry.get("project") or entry["cmake_source"], entry.get("build_dir"),
               entry["configuration"], bool(entry.get("ctest_args")))
        groups[key].append(suite)
    missing = set(args.suite or []) - {s["id"] for group in groups.values() for s in group}
    if not groups or missing:
        parser.error(f"No matching build targets on {platform.system()} for {sorted(missing) or args.module}")
    failures = []
    for suites in groups.values():
        try:
            build_group(ws, suites)
        except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
            failures.extend(suite["id"] for suite in suites)
            print(f"Build for {suites[0]['id']} failed: {error}", file=sys.stderr)
    if failures:
        print("Missing successful builds: " + ", ".join(failures), file=sys.stderr)
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())
