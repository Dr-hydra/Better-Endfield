"""Pure fixture/mocked-process regressions for the registry's execution boundaries.

These checks never execute an existing suite, compiler, game, device or binary.
"""
from __future__ import annotations

import copy
import json
import re
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_workspace_tests as runner
from run_python_suite import ValidatorLoader, summarize
from workspace_config import load_workspace


class FixtureWorkspace:
    def __init__(self, root):
        self.root = root.resolve()
        self.values = {"paths": {name: name for name in ("build", "temp", "inputs", "research", "releases", "toolchains", "generated")},
                       "legacy": {"root": "../retained-legacy"}, "test": {"be_install_dir": None, "android_serial": None},
                       "tools": {"python": sys.executable}, "game": {"version": "1.5.3", "snapshot": "fixture"}}

    def get(self, key, default=None):
        value = self.values
        for segment in key.split("."):
            if not isinstance(value, dict) or segment not in value:
                return default
            value = value[segment]
        return value

    def path(self, key, *parts, required=True):
        value = self.get(key)
        if not value:
            if required:
                raise ValueError(key)
            return None
        return (self.root / value).joinpath(*parts).resolve()

    def command(self, key):
        return self.get(key, sys.executable)

    def env(self):
        raise AssertionError("Pure simulations must not prepare or launch real suites")


def suite(entry=None, **changes):
    item = {"id": "fixture.sample", "module": "workspace", "kind": "simulation", "platform": ["any"], "game_version": ["any"],
            "input": {"id": "synthetic", "type": "synthetic"}, "prerequisite": [], "status": "active", "replaced_by": None,
            "purpose": "Boundary fixture", "entry": entry or {"type": "python_unittest", "cwd": ".", "modules": ["fixture"]}}
    item.update(changes)
    return item


class RegistryBoundaryTests(unittest.TestCase):
    def setUp(self):
        workspace = load_workspace()
        area = runner.safe_output(workspace, workspace.path("paths.temp", "workspace-tests", "registry-fixtures"), "paths.temp")
        area.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(prefix="registry-", dir=area)
        self.addCleanup(self.temporary.cleanup)
        fixture_root = Path(self.temporary.name) / "repo"
        fixture_root.mkdir()
        self.ws = FixtureWorkspace(fixture_root)
        self.source = {"commit": "fixture-commit", "code_revision": "fixture-dirty-revision"}
        self.entry = {"type": "native", "cwd": ".", "receipt": "tests/receipts/fixture.json", "artifacts": ["native/fixture.exe"],
                      "executable": "native/fixture.exe", "configuration": "Release"}

    def make_receipt(self):
        binary = self.ws.path("paths.build", "native/fixture.exe")
        binary.parent.mkdir(parents=True)
        binary.write_bytes(b"fixture data, deliberately not an executable")
        stat = binary.stat()
        value = {"schema_version": 1, "suite_id": "fixture.sample", "source_commit": self.source["commit"],
                 "code_revision": self.source["code_revision"], "build_succeeded": True, "configuration": "Release",
                 "tool_revision": "fixture compiler", "build_command": ["fixture-only"], "built_at": "fixture-time",
                 "artifacts": [{"path": "native/fixture.exe", "size": stat.st_size, "mtime_ns": stat.st_mtime_ns}]}
        path = self.ws.path("paths.build", self.entry["receipt"])
        path.parent.mkdir(parents=True)
        path.write_text(json.dumps(value), encoding="utf-8")
        return path, value, binary

    def test_catalog_is_unique_and_all_original_creator_modules_are_registered(self):
        data = json.loads((ROOT / "config/test-suites.json").read_text(encoding="utf-8"))
        items = runner.validate_registry(data, ROOT)
        registered = set()
        for item in items:
            entry = item["entry"]
            if entry["type"] == "python_unittest":
                discovered = {(Path(entry["cwd"]) / (name.replace(".", "/") + ".py")).as_posix()
                              for name in entry["modules"]}
                self.assertEqual(discovered, {p for p in entry["sources"] if Path(p).name.startswith("test_")
                                              or p.endswith("_test.py")}, item["id"])
                self.assertTrue(all((ROOT / path).is_file() for path in discovered))
                if not entry.get("validator_only"):
                    self.assertFalse(discovered & registered, item["id"])
                    registered.update(discovered)
            if entry.get("receipt"):
                self.assertTrue(entry.get("project") or entry.get("cmake_source"), item["id"])
                self.assertTrue(entry.get("configuration"), item["id"])
        for folder in ("tools/CustomModel", "scripts/tests"):
            original = {path.relative_to(ROOT).as_posix() for path in (ROOT / folder).glob("test_*.py")}
            self.assertTrue(original)
            self.assertEqual(original - registered, set())
        for relationship in data.get("validation_catalog", []):
            self.assertTrue(set(relationship["replaced_by"]).issubset({item["id"] for item in items}))

    def test_camera_registry_matches_windows_ctest_targets(self):
        catalog = json.loads((ROOT / "config/test-suites.json").read_text(encoding="utf-8"))
        entry = next(s["entry"] for s in catalog["suites"] if s["id"] == "camera.playback")
        cmake = (ROOT / entry["cmake_source"] / "CMakeLists.txt").read_text(encoding="utf-8")
        names = re.findall(r"(?:set\(|list\(APPEND )camera_test_names\s+([^)]+)\)", cmake)
        windows = {"camera_" + name for row in names for name in row.split()}
        self.assertTrue(windows)
        self.assertEqual(windows, {Path(p).stem.removesuffix("_tests") for p in entry["artifacts"]})
        for name in windows:
            self.assertRegex(name, entry["test_regex"])

    def test_build_revision_tracks_inline_sources_and_root_props_without_script_noise(self):
        entry = {**self.entry, "cmake_source": "native"}
        def revision(name):
            source = {**self.source, "revision_scheme": "test", "changes": [{"path": name, "sha256": "x"}]}
            return runner.build_revision(suite(entry), source)
        baseline = revision("scripts/helper.py")
        for name in ("native/shared/body.inc", "native/host/helper.inl", "Directory.Build.props",
                     "android/app/src/main/cpp/modules/runtime.cpp"):
            self.assertNotEqual(revision(name), baseline)
            self.assertIn(Path(name).suffix, runner.SOURCE_SUFFIXES)
        self.assertIn(".kt", runner.SOURCE_SUFFIXES)
        self.assertEqual(revision("scripts/tests/test_other.py"), baseline)

    def test_validator_filter_does_not_repeat_unrelated_methods(self):
        class Checks(unittest.TestCase):
            def test_format(self): pass
            def test_cross_check(self): pass
            test_cross_check.uses_bem_validator = True
        self.assertEqual(ValidatorLoader().getTestCaseNames(Checks), ["test_cross_check"])
        self.assertEqual(unittest.TestLoader().loadTestsFromTestCase(Checks).countTestCases(), 2)

    def test_duplicate_id_and_replacement_cycle_are_rejected(self):
        a = suite()
        with self.assertRaisesRegex(ValueError, "duplicate"):
            runner.validate_registry({"schema_version": 1, "suites": [a, copy.deepcopy(a)]}, self.ws.root)
        a.update(status="replaced", replaced_by="fixture.other")
        b = suite(id="fixture.other", status="replaced", replaced_by="fixture.sample")
        with self.assertRaisesRegex(ValueError, "cyclic"):
            runner.validate_registry({"schema_version": 1, "suites": [a, b]}, self.ws.root)

    def test_source_and_receipt_paths_cannot_escape(self):
        with self.assertRaisesRegex(ValueError, "escapes"):
            runner.source_path(self.ws.root, "../retained-legacy/script.py")
        entry = {**self.entry, "receipt": "../retained-legacy/receipt.json"}
        with self.assertRaisesRegex(ValueError, "relative to paths.build"):
            runner.validate_registry({"schema_version": 1, "suites": [suite(entry)]}, self.ws.root)

    def test_game_and_device_gate_precedes_any_process_preparation(self):
        with patch.object(runner.subprocess, "run", side_effect=AssertionError("No process may start")):
            for kind in ("game", "device"):
                item = runner.plan_suite(self.ws, suite(kind=kind), self.source)
                self.assertEqual(item["status"], "blocked")
                self.assertIn("--allow-game", item["reason"])
                self.assertFalse(item["command"])
                result = runner.execute_suite(self.ws, suite(kind=kind), item, self.ws.path("paths.build", "fixture-run"), self.source)
                self.assertEqual(result["status"], "blocked")

    def test_device_only_needs_explicit_serial_both_targets_check_install(self):
        target = suite(kind="device", platform=["Android"])
        item = runner.plan_suite(self.ws, target, self.source, allow_game=True)
        self.assertIn("test.android_serial", item["reason"])
        self.ws.values["test"]["android_serial"] = "fixture-device"
        item = runner.plan_suite(self.ws, target, self.source, allow_game=True)
        self.assertEqual(item["android_serial"], "fixture-device")
        self.assertNotIn("game_target", item)
        self.assertTrue(item["ready"])
        target["target"] = "both"
        item = runner.plan_suite(self.ws, target, self.source, allow_game=True)
        self.assertIn("test.be_install_dir", item["reason"])
        install = self.ws.root.parent / "fixture-install"
        install.mkdir()
        self.ws.values["test"]["be_install_dir"] = str(install)
        item = runner.plan_suite(self.ws, target, self.source, allow_game=True)
        self.assertEqual(item["game_target"], str(install))
        self.assertEqual(item["android_serial"], "fixture-device")
        self.assertEqual(item["status"], "not_run")

    def test_unconnected_suites_and_version_limits_are_not_default_failures(self):
        target = suite({"type": "catalog_only", "blocked_reason": "manual"})
        self.assertTrue(runner.catalog_only(target))
        self.assertEqual(runner.plan_suite(self.ws, target, self.source, explicit=False)["status"], "not_run")
        self.assertEqual(runner.plan_suite(self.ws, target, self.source)["status"], "blocked")
        target.update(status="version_limited", game_version=["older"])
        self.assertEqual(runner.plan_suite(self.ws, target, self.source, explicit=False)["status"], "skipped")
        self.assertIn("game.version", runner.plan_suite(self.ws, target, self.source)["reason"])
        missing = suite(self.entry)
        self.assertEqual(runner.plan_suite(self.ws, missing, self.source, explicit=False)["status"], "blocked")

    def test_game_target_cannot_be_source_or_legacy(self):
        for value in (str(self.ws.root), str(self.ws.path("legacy.root"))):
            self.ws.values["test"]["be_install_dir"] = value
            item = runner.plan_suite(self.ws, suite(kind="game"), self.source, allow_game=True)
            self.assertEqual(item["status"], "blocked")
            self.assertIn("overlaps", item["reason"])

    def test_opt_in_does_not_bypass_unadapted_legacy_scripts(self):
        self.ws.values["test"].update(be_install_dir=str(self.ws.root.parent / "fixture-install"), android_serial="fixture-device")
        (self.ws.root.parent / "fixture-install").mkdir()
        entry = {"type": "catalog_only", "cwd": ".", "blocked_reason": "Output adapter missing"}
        item = runner.plan_suite(self.ws, suite(entry, kind="device", platform=["Android"]), self.source, allow_game=True)
        self.assertEqual(item["status"], "blocked")
        self.assertEqual(item["reason"], "Output adapter missing")

    def test_existing_native_file_without_receipt_is_blocked(self):
        binary = self.ws.path("paths.build", "native/fixture.exe")
        binary.parent.mkdir(parents=True)
        binary.write_bytes(b"old binary")
        _, error = runner.receipt_check(self.ws, suite(self.entry), self.source)
        self.assertIn("Missing build receipt", error)

    def test_system_temp_is_explicit_and_does_not_redirect_results_or_device_work(self):
        target = suite()
        run_dir = self.ws.path("paths.build", "tests", "run")
        run_dir.mkdir(parents=True)
        self.assertFalse(runner.plan_suite(self.ws, target, self.source)["system_temp"])
        item = runner.plan_suite(self.ws, target, self.source, system_temp=True, result_dir=run_dir)
        def check_launch(command, **kwargs):
            env = kwargs["env"]
            self.assertTrue(Path(env["TEMP"]).is_dir())
            self.assertEqual(env["TEMP"], env["TMPDIR"])
            self.assertEqual(env["TEMP"], item["temporary_directory"])
            self.assertEqual(Path(item["case_result"]).parent, run_dir)
            Path(item["case_result"]).write_text('{"status":"passed","tests_run":1}')
            return runner.subprocess.CompletedProcess(command, 0)
        with patch.object(self.ws, "env", return_value={}), patch.object(runner.subprocess, "run", side_effect=check_launch):
            result = runner.execute_suite(self.ws, target, item, run_dir, self.source)
        self.assertEqual(result["status"], "passed")
        self.assertFalse(Path(result["temporary_directory"]).exists())
        self.ws.values["test"]["android_serial"] = "fixture"
        device = runner.plan_suite(self.ws, suite(kind="device"), self.source, system_temp=True, allow_game=True)
        self.assertFalse(device["system_temp"])

    def test_offline_local_build_is_explicit_and_cannot_enable_a_device(self):
        target = suite(self.entry)
        item = runner.plan_suite(self.ws, target, self.source, local_build=True)
        self.assertIn("Missing local artifact", item["reason"])
        binary = self.ws.path("paths.build", "native/fixture.exe")
        binary.parent.mkdir(parents=True)
        binary.touch()
        ready = runner.plan_suite(self.ws, target, self.source, local_build=True)
        self.assertTrue(ready["ready"])
        self.assertTrue(ready["local_build"])
        self.assertIsNone(ready["receipt"])
        target["kind"] = "device"
        self.ws.values["test"]["android_serial"] = "fixture"
        result = runner.plan_suite(self.ws, target, self.source, local_build=True, allow_game=True)
        self.assertIn("Missing build receipt", result["reason"])

    def test_native_receipt_requires_exact_commit_dirty_revision_and_artifacts(self):
        path, receipt, _ = self.make_receipt()
        evidence, error = runner.receipt_check(self.ws, suite(self.entry), self.source)
        self.assertIsNone(error)
        self.assertTrue(evidence["sha256"])
        for field, invalid in (("source_commit", "old-commit"), ("code_revision", "clean-but-stale"), ("suite_id", "other.suite"),
                               ("build_succeeded", False), ("artifacts", []), ("configuration", "Debug")):
            changed = {**receipt, field: invalid}
            path.write_text(json.dumps(changed), encoding="utf-8")
            with self.subTest(field=field):
                _, error = runner.receipt_check(self.ws, suite(self.entry), self.source)
                self.assertIsNotNone(error)

    def test_receipted_binary_changed_after_build_is_blocked_without_large_hash(self):
        _, _, binary = self.make_receipt()
        binary.write_bytes(b"different-sized replacement")
        _, error = runner.receipt_check(self.ws, suite(self.entry), self.source)
        self.assertIn("changed after", error)

    def test_native_revision_changed_after_plan_never_launches(self):
        self.make_receipt()
        target = suite(self.entry)
        item = runner.plan_suite(self.ws, target, self.source)
        self.assertTrue(item["ready"])
        with patch.object(runner, "source_record", return_value={**self.source, "code_revision": "changed-after-plan"}), \
                patch.object(runner.subprocess, "run", side_effect=AssertionError("Stale native test cannot launch")):
            result = runner.execute_suite(self.ws, target, item, self.ws.path("paths.build", "fixture-run"), self.source)
        self.assertEqual(result["status"], "blocked")

    def test_build_output_cannot_overlap_inputs_source_install_or_legacy(self):
        for value in ("inputs", "scripts", str(self.ws.path("legacy.root")), "."):
            self.ws.values["paths"]["build"] = value
            with self.subTest(value=value), self.assertRaises(ValueError):
                runner.safe_output(self.ws, self.ws.path("paths.build", "results.json"))
        self.ws.values["paths"]["build"] = "build"
        self.ws.values["test"]["be_install_dir"] = str(self.ws.path("paths.build"))
        with self.assertRaisesRegex(ValueError, "retained"):
            runner.safe_output(self.ws, self.ws.path("paths.build", "results.json"))

    def test_output_escape_and_overlapping_temp_are_rejected(self):
        with self.assertRaises(ValueError):
            runner.safe_output(self.ws, self.ws.root / "results.json")
        self.ws.values["paths"]["temp"] = "build/tmp"
        with self.assertRaisesRegex(ValueError, "distinct"):
            runner.safe_output(self.ws, self.ws.path("paths.build", "tests/results.json"))

    def test_plan_is_not_a_passing_test_and_incompatible_hosts_are_skipped(self):
        with patch.object(runner.subprocess, "run", side_effect=AssertionError("Plan cannot launch")):
            planned = runner.plan_suite(self.ws, suite(), self.source)
            self.assertTrue(planned["ready"])
            self.assertEqual(planned["status"], "not_run")
            skipped = runner.plan_suite(self.ws, suite(host_platform=["Linux"]), self.source, host="Windows")
            self.assertEqual(skipped["status"], "skipped")

    def test_ctest_cannot_discover_old_or_unreceipted_binaries(self):
        binary = self.ws.path("paths.build", "native/fixture.exe")
        runner.validate_ctest_discovery({"tests": [{"command": [str(binary)]}]}, [binary])
        for tests in ([], [{"command": [str(self.ws.root.parent / "old.exe")]}],
                      [{"command": [str(binary), "--unregistered-argument"]}]):
            with self.subTest(tests=tests), self.assertRaises(ValueError):
                runner.validate_ctest_discovery({"tests": tests}, [binary])

    def test_ctest_arguments_must_use_the_approved_fixture_paths(self):
        binary = self.ws.path("paths.build", "native/fixture.exe")
        fixture = self.ws.path("paths.build", "native/fixture")
        document = {"tests": [{"command": [str(binary), str(fixture)]}]}
        runner.validate_ctest_discovery(document, [binary], [fixture])
        with self.assertRaises(ValueError):
            runner.validate_ctest_discovery(document, [binary], [fixture.parent / "other"])

    def test_current_and_old_game_versions_are_distinct_from_bem_formats(self):
        item = runner.plan_suite(self.ws, suite(status="version_limited", game_version=["pre-1.5.3"]), self.source)
        self.assertEqual(item["status"], "blocked")
        self.ws.values["game"]["version"] = "pre-1.5.3"
        item = runner.plan_suite(self.ws, suite(status="version_limited", game_version=["pre-1.5.3"]), self.source)
        self.assertEqual(item["status"], "not_run")
        self.assertEqual(item["input"]["game_version"], "pre-1.5.3")
        generic = runner.plan_suite(self.ws, suite(game_version=["any"]), self.source)
        self.assertEqual(generic["status"], "not_run")

    def test_empty_skipped_failed_and_partial_unittest_results_are_distinct(self):
        from collections import Counter
        for states, expected in [((), 2), (("not_run",), 2), (("skipped", "not_run"), 2),
                                 (("passed", "skipped"), 0), (("passed", "blocked"), 2),
                                 (("failed", "blocked"), 1)]:
            self.assertEqual(runner.result_code("run", Counter(states), []), expected)
        self.assertEqual(runner.result_code("run", Counter(passed=1), ["missing"]), 2)
        for mode in ("list", "plan"):
            self.assertEqual(runner.result_code(mode, Counter(not_run=2, blocked=1), []), 0)

        class Empty(unittest.TestCase):
            def runTest(self):
                pass
        case = Empty()
        result = unittest.TestResult()
        self.assertEqual(summarize(result)["status"], "blocked")
        result.testsRun = 1
        result.addSkip(case, "dependency absent")
        self.assertEqual(summarize(result)["status"], "skipped")
        result.testsRun = 2
        report = summarize(result)
        self.assertEqual(report["status"], "passed")
        self.assertEqual(report["skipped"], 1)
        result.unexpectedSuccesses.append(case)
        self.assertEqual(summarize(result)["status"], "failed")


if __name__ == "__main__":
    unittest.main()
