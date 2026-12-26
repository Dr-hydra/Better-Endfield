"""End-to-end checks for the portable creator workflow, using the toolchain fixtures."""
from __future__ import annotations

import copy
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1] / "tools/CustomModel"
sys.path[:0] = [str(TOOLS / "skills/bem-creator/scripts"), str(TOOLS)]

import bem_assemble
import bem_assets
import bem_audit
import bem_project
import bem_projects
import bem_repair
import bem_state_probe
import bem_v1
import component_auto
import test_component_auto
from test_bem_v1 import fixture
from test_bem_v16 import fixture_module


class CreatorWorkflow(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_creator_references_follow_the_packaged_documents(self):
        from package_toolchain import CREATOR_DOCUMENTS
        repo = TOOLS.parents[1]
        docs = json.loads((repo / "config/documents.json").read_text(encoding="utf-8-sig"))["documents"]
        refs = TOOLS / "skills/bem-creator/references"
        for name in CREATOR_DOCUMENTS:
            with self.subTest(name=name):
                self.assertEqual((refs / name).read_text(encoding="utf-8-sig"),
                                 (repo / docs[name]).read_text(encoding="utf-8-sig"))

    def test_selective_15_edit_preserves_fixed_looks_indices_and_panel(self):
        initial = fixture()
        page = {"index.html": b"<main>test</main>", "view.js": b"// test"}
        bem_assets.attach(initial.m, initial.payloads, {"ui": bem_assets.encode_ui(page)})
        model, output = self.root / "fixed.bem", self.root / "changed.zip"
        initial.write(model)
        change = {
            "parameters": [dict(id="finish", name="Gloss", min=0, max=100, default=10, neutral=0, step=5)],
            "draws": [dict(match={"material_slot": 0, "material_name": "material1"}, expect=1,
                           material_overrides={"floats": {"_Cutoff": 0.1}, "render_queue": 2450},
                           material_parameter_bindings={"floats": {
                               "_Gloss": {"parameter": "finish", "range": [1, 0]}}})],
            "drivers": [dict(id="pulse", name="Pulse", waveform="sine", bindings=[
                dict(type="material_float", component=0, material_slot=0, property="_Glow", range=[0, 1])])],
        }
        result = bem_project.apply(model, change, output, cli_path=TOOLS)
        self.assertEqual(result["format_version"], "1.5")
        self.assertTrue(result["validated"] and result["readback"]["assets"] == 2)
        self.assertEqual(result["materials"]["draws"], [{"mesh": 0, "draw": 1}])
        data = bem_projects.read_zip_package(output)
        m, raw = data["manifest"], data["payloads"]
        self.assertEqual(bem_audit.selection_space(m), (2, True))
        self.assertEqual(m["option_groups"][0]["default"], "default")
        self.assertEqual([c["operation"] for c in m["component_rules"][0]["candidates"]], ["replace", "hide"])
        first, second = m["meshes"][0]["draws"]
        self.assertNotIn("material_overrides", first)
        self.assertEqual(raw[first["indices"]] + raw[second["indices"]], struct.pack("<6H", 0, 1, 2, 2, 1, 0))
        self.assertNotIn("root-offset-v1", m["required_capabilities"])
        audit = bem_project.run(bem_project.arguments(["audit", str(output)]))
        self.assertTrue(audit["assets"]["ui"])
        self.assertEqual(audit["features"]["drivers"], 1)
        project = self.root / "panel"
        bem_projects.unpack(output, project)
        data = bem_project.Project(project / "project.json")
        exported = bem_project.export_patch(data, "materials")
        self.assertEqual(exported["draws"][0]["match"]["material_slot"], 0)
        self.assertFalse(bem_project.apply(project, exported, draft=True)["materials"]["changed"])
        with self.assertRaisesRegex(ValueError, "outside the original UI"):
            bem_project.apply(project, {}, project / "ui/test.bem", cli_path=TOOLS)
        self.assertEqual(bem_v1.package_minor(model), 0)
        with self.assertRaisesRegex(ValueError, "matched 0"):
            bem_project.apply(model, {"draws": [dict(change["draws"][0], match={"mesh": 9})]},
                              self.root / "missing.bem", cli_path=TOOLS)
        self.assertFalse((self.root / "missing.bem").exists())

    def test_migrate_all_resources_once_preserving_native_bindings(self):
        initial = fixture_module.fixture()
        initial.m["required_capabilities"].append("root-offset-v1")
        initial.m["root_offset"] = dict(path="Root", translation=[0, 0.04, 0])
        model, out = self.root / "old.bem", self.root / "migrated.bem"
        initial.write(model)
        self.assertEqual(bem_v1.package_minor(model), 5)
        identity = [[int(i == j) for j in range(4)] for i in range(4)]
        pose = [0, 0, 0, 0, 0, 0, 1, 1, 1, 1]
        resources = {}
        for i, rid in enumerate(("body", "ultimate")):
            resources[rid] = dict(
                nodes=[dict(path="Root", parent=None, source_path="Root", driver={"mode": "identity"})],
                source_rest={"Root": pose}, target_rest={"Root": pose},
                root_translation=dict(path="Root", position=[0, 0.04 if i == 0 else 0, 0]),
                palettes={str(i): dict(bone_paths=["Root"], bone_world=[identity], renderer_world=identity)})
        change = dict(expect={"target_id": initial.m["target"]["id"]}, migrate_legacy_root=True,
                      rig=dict(resources=resources))
        incomplete = copy.deepcopy(change)
        del incomplete["rig"]["resources"]["ultimate"]["root_translation"]
        with self.assertRaisesRegex(ValueError, "each skeleton"):
            bem_project.apply(model, incomplete, out, cli_path=TOOLS)
        self.assertFalse(out.exists())
        result = bem_project.apply(model, change, out, cli_path=TOOLS)
        self.assertTrue(result["legacy_placement_migrated"])
        self.assertEqual(result["format_version"], "1.6")
        m, raw = bem_v1.read_package(out)
        self.assertNotIn("root-offset-v1", m["required_capabilities"])
        self.assertNotIn("root_offset", m)
        for rid, expected, mode in (("body", .04, "retarget_source"), ("ultimate", 0, "identity")):
            skeleton = m["target"]["skeletons"][rid]
            poses = skeleton["rest_poses"]
            self.assertEqual(raw[poses["source_payload"]], struct.pack("<10f", *pose))
            self.assertAlmostEqual(struct.unpack_from("<f", raw[poses["target_payload"]], 4)[0], expected)
            self.assertEqual(skeleton["nodes"][0]["driver"]["mode"], mode)
        repeat = bem_project.apply(out, change, cli_path=TOOLS)
        self.assertEqual(repeat["rig"]["changes"], [])
        self.assertEqual(repeat["retired_payloads"], 0)
        snapshot = self.root / "rig.json"
        bem_project.run(bem_project.arguments(["export", str(out), "--cli", str(TOOLS), "-o", str(snapshot)]))
        replay = bem_project.apply(out, bem_project.load_object(snapshot), cli_path=TOOLS, draft=True)
        self.assertEqual(replay["rig"]["changes"], [])
        with self.assertRaisesRegex(ValueError, "read-only"):
            bem_project.apply(out, {"root_offset": initial.m["root_offset"]}, cli_path=TOOLS)

    def test_source_states_follow_linked_keys_and_bound_index_ranges(self):
        src = test_component_auto.AutoTests()
        src.setUp()
        self.addCleanup(src.doCleanups)
        ini = src.ini.replace("R16_UINT", "R32_UINT").replace("ib = ResourceIndex", "ib = ref ResourceIndex")
        ini = ini.replace("drawindexed = 3, 0, 0", "drawindexed = 6, 3, 0")
        ini = ini.replace("[Constants]", "[Constants]\nglobal persist $color = 1")
        ini += "\n[KeyStyle]\ntype = cycle\nkey = J\ncondition = $mod_enabled\n$choice = 0,1\n$color = 1,0\n"
        (src.root / "source.ini").write_text(ini, encoding="utf-8")
        (src.root / "arbitrary-index.buf").write_bytes(struct.pack("<6I", 2, 2, 2, 0, 1, 2))
        states = bem_state_probe.probe(src.root)
        self.assertEqual(states["state_method"], "integer-cycles")
        self.assertEqual(states["state_count"], 2)
        out = self.root / "checked.bem"
        with patch.object(component_auto, "catalogs", return_value=[src.catalog]):
            with self.assertRaises(bem_repair.Refused) as refused:
                bem_assemble.assemble_source(src.root, out, cli_path=TOOLS)
            self.assertEqual(refused.exception.code, "IB_TRUNCATION_NOT_ACCEPTED")
            self.assertFalse(out.exists())
            result = bem_assemble.assemble_source(src.root, out, cli_path=TOOLS, accept_truncation=True)
        self.assertEqual(result["appearances"], 2)
        fix, = result["ib_repairs"]
        self.assertEqual((fix["stride"], fix["first"], fix["clamped_indices"]), (4, 3, 3))
        self.assertEqual((src.root / "source.ini").read_text(encoding="utf-8"), ini)

    def test_effective_selections_count_hidden_groups_once_and_respect_constraints(self):
        groups = [dict(id=key, choices=[{"id": "on"}, {"id": "off"}]) for key in ("a", "b", "c")]
        groups[1]["available_when"] = {"eq": ["a", "on"]}
        m = dict(option_groups=groups, selection_constraints=[
            {"not": {"all": [{"eq": ["b", "on"]}, {"eq": ["c", "on"]}]}}])
        self.assertEqual(bem_audit.selection_space(m), (5, True))
        self.assertEqual(bem_audit.selection_space({"option_groups": []}), (1, True))


if __name__ == "__main__":
    unittest.main()
