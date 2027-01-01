"""Offline resource-chain regressions; no game, network or compiled tools."""
from __future__ import annotations

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "tools/CombatDataExporter"))
import RefreshEndfieldResourceInputs as refresh
import UpdateCombatAvatars as avatars
import ScanCharacterAssets as scanner
import GenerateModCharacterPresets as presets
import BuildVoiceCatalog as voice_catalog
import GenerateCustomVoices as voices
import export_combat_data as combat
from workspace_config import load_workspace, producer_key, write_if_changed


class ResourceWorkspaceTests(unittest.TestCase):
    def setUp(self):
        temp = load_workspace().ensure("paths.temp")
        self.temporary = tempfile.TemporaryDirectory(prefix=self._testMethodName[:34] + "-", dir=temp)
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.config = self.root / "workspace.json"
        self.config.write_text(json.dumps({
            "game": {"install_dir": None},
            "paths": {name: str(self.root / name) for name in
                      ("temp", "build", "cache", "inputs", "toolchains")},
            "resource_update": {
                "input_root": str(self.root / "inputs"),
                "catalog_root": str(self.root / "catalog"),
                "outputs": {"character_presets": str(self.root / "presets.json")},
            },
        }), encoding="utf-8")
        self.ws = load_workspace(self.config)
        self.ws.env()

    def quiet(self):
        return contextlib.redirect_stdout(io.StringIO())

    def test_config_and_explicit_cli_precedence_without_game(self):
        explicit = self.root / "explicit.json"
        with patch.object(sys, "argv", ["presets", "--workspace-config", str(self.config),
                                        "--output", str(explicit)]):
            args = presets.parse_args()
        self.assertEqual(args.output, explicit)
        self.assertEqual(args.catalog, self.root / "catalog/characters.json")
        configured_lookup = self.ws.path

        def without_game(key, *parts, **options):
            return None if key == "game.install_dir" else configured_lookup(key, *parts, **options)

        with patch.dict(os.environ, {"BE_WORKSPACE_CONFIG": str(self.config)}), \
                patch.object(sys, "argv", ["refresh"]), \
                patch.object(refresh, "load_workspace", return_value=self.ws), \
                patch.object(self.ws, "path", side_effect=without_game):
            args = refresh.parse_args()
        self.assertIsNone(args.game_path)
        self.assertEqual(args.output, self.root / "inputs")

    def test_check_reports_missing_tools_without_requiring_game(self):
        configured = json.loads(self.config.read_text(encoding="utf-8"))
        configured["tools"] = {"resconv": str(self.root / "missing/ResConv.exe"),
                               "endfield_unpacker_root": str(self.root / "missing/unpacker")}
        self.config.write_text(json.dumps(configured), encoding="utf-8")
        output = io.StringIO()
        with patch.object(sys, "argv", ["refresh", "--workspace-config", str(self.config), "--check"]), \
                patch.object(refresh, "load_module", side_effect=AssertionError("check must not load unpacker")), \
                contextlib.redirect_stdout(output):
            self.assertEqual(refresh.main(), 0)
        report = json.loads(output.getvalue())
        self.assertFalse(report["refreshPerformed"])
        self.assertTrue(all(item["status"] == "missing" for item in report["prerequisites"]))

    def test_identity_does_not_reuse_missing_files_or_new_parameters(self):
        output = self.root / "snapshot"
        write_if_changed(output / "record.json", "{}")
        key = producer_key([{"vfsId": "A"}], "tool-1", {"platform": "Windows"})
        metadata = {"producerKey": key, "files": [{"path": "record.json", "size": 2}]}
        self.assertTrue(refresh.snapshot_complete(output, metadata, key))
        changed = producer_key([{"vfsId": "A"}], "tool-2", {"platform": "Windows"})
        self.assertFalse(refresh.snapshot_complete(output, metadata, changed))
        (output / "record.json").unlink()
        self.assertFalse(refresh.snapshot_complete(output, metadata, key))

    def test_publication_reuses_equal_files_and_retains_overrides(self):
        output, staging = self.root / "output", self.root / "staging"
        write_if_changed(output / "same.json", "{}")
        write_if_changed(output / "manual-override.json", '{"manual":true}')
        stamp = (output / "same.json").stat().st_mtime_ns
        write_if_changed(staging / "same.json", "{}")
        refresh.publish_snapshot(staging, output, self.ws.path("paths.temp"))
        self.assertEqual((output / "same.json").stat().st_mtime_ns, stamp)
        self.assertTrue((output / "manual-override.json").is_file())

    def test_publish_failure_restores_current_snapshot(self):
        output, staging = self.root / "output", self.root / "staging"
        for name in ("a.json", "b.json", "input-snapshot.json"):
            write_if_changed(output / name, "old")
            write_if_changed(staging / name, "new")
        original = refresh.write_if_changed
        failed = False

        def fail_once(path, content):
            nonlocal failed
            if Path(path) == output / "b.json" and not failed:
                failed = True
                raise OSError("simulated disk failure")
            return original(path, content)

        with patch.object(refresh, "write_if_changed", side_effect=fail_once):
            with self.assertRaises(OSError):
                refresh.publish_snapshot(staging, output, self.ws.path("paths.temp"))
        for name in ("a.json", "b.json", "input-snapshot.json"):
            self.assertEqual((output / name).read_text(), "old")

        # A later destination is a directory, so installing its file fails.
        # Restoring the earlier delete and write cannot depend on removing it.
        blocked = output / "blocked"
        blocked.mkdir()
        temp = self.ws.path("paths.temp")
        changes = [(output / "a.json", None), (output / "b.json", b"new"), (blocked, b"bad")]
        with self.assertRaises(OSError):
            refresh.publish_changes(changes, temp)
        self.assertTrue(blocked.is_dir())
        self.assertEqual((output / "a.json").read_bytes(), b"old")
        self.assertEqual((output / "b.json").read_bytes(), b"old")
        self.assertFalse(list(temp.glob("resource-rollback-*")))

        def failed_restore(path, content):
            if path == output / "b.json" and content == b"old":
                raise OSError("simulated recovery failure")
            return original(path, content)

        with patch.object(refresh, "write_if_changed", side_effect=failed_restore):
            with self.assertRaisesRegex(RuntimeError, "recovery failure"):
                refresh.publish_changes(changes, temp)
        self.assertEqual((output / "a.json").read_bytes(), b"old")
        self.assertEqual((output / "b.json").read_bytes(), b"new")
        self.assertTrue(blocked.is_dir())
        recovery, = temp.glob("resource-rollback-*")
        self.assertEqual((recovery / "1").read_bytes(), b"old")

    def test_native_table_cache_missing_file_tool_and_vfs_changes(self):
        game = self.root / "fake-game"
        blc = game / "Endfield_Data/StreamingAssets/VFS/Table/Table.blc"
        write_if_changed(blc, "vfs-A")
        extractor = self.root / "extractor.exe"
        write_if_changed(extractor, b"fake-tool")
        output = self.root / "tables/Table"
        calls = []

        def extract(command, **kwargs):
            calls.append(command)
            self.assertEqual(kwargs["env"]["TEMP"], str(self.ws.path("paths.temp")))
            self.assertTrue(self.ws.path("paths.temp") in Path(command[command.index("--out") + 1]).parents)
            staged = Path(command[command.index("--out") + 1]) / "Table"
            for name in ("CharacterTable", "CharGrowthTable", "I18nTextTable_CN", "ItemTable",
                         "WeaponBasicTable", "EquipTable", "EquipSuitTable", "DungeonTable"):
                write_if_changed(staged / (name + ".json"), "{}")

        with patch.object(combat.subprocess, "run", side_effect=extract), self.quiet():
            first = combat.refresh_game_tables(game, extractor, output, 2, self.ws)
            write_if_changed(output / "manual-override.json", "{}")
            stamp = (output / "ItemTable.json").stat().st_mtime_ns
            self.assertEqual(combat.refresh_game_tables(game, extractor, output, 2, self.ws), first)
            self.assertEqual(len(calls), 1)
            self.assertEqual((output / "ItemTable.json").stat().st_mtime_ns, stamp)
            (output / "ItemTable.json").unlink()
            combat.refresh_game_tables(game, extractor, output, 2, self.ws)
            self.assertEqual(len(calls), 2)
            self.assertTrue((output / "ItemTable.json").is_file())
            write_if_changed(blc, "vfs-B")
            combat.refresh_game_tables(game, extractor, output, 2, self.ws)
            self.assertEqual(len(calls), 3)
            write_if_changed(extractor, b"fake-tool-new")
            combat.refresh_game_tables(game, extractor, output, 2, self.ws)
            self.assertEqual(len(calls), 4)
            self.assertTrue((output / "manual-override.json").is_file())
        metadata = (output.parent / "source-metadata.json").read_bytes()
        write_if_changed(blc, "vfs-C")
        with patch.object(combat.subprocess, "run", side_effect=subprocess.CalledProcessError(1, "fake")):
            with self.assertRaises(subprocess.CalledProcessError):
                combat.refresh_game_tables(game, extractor, output, 2, self.ws)
        self.assertEqual((output.parent / "source-metadata.json").read_bytes(), metadata)
        self.assertEqual((output / "ItemTable.json").read_text(), "{}")

    def test_scanner_repeat_run_keeps_timestamp_and_repairs_missing_output(self):
        inputs = self.root / "inputs"
        manifest = inputs / "Bundles/Windows/manifest.json"
        write_if_changed(manifest, json.dumps({"Version": 1, "Hash": "fake", "Bundles": [], "Assets": []}))
        prefabs = inputs / "Json_decrypted/NPC/PrefabInfo"
        write_if_changed(prefabs / "npc_chr_0001_fake.json", json.dumps({
            "correspondingCharId": "chr_0001_fake",
            "cpuAnimationTempletName": "NPC/AnimationConfig/Humanoid/m/fake",
            "partNameIdList": [],
        }))
        output = self.root / "catalog"
        argv = ["scanner", "--workspace-config", str(self.config)]
        with patch.object(sys, "argv", argv), self.quiet():
            scanner.main()
            before = {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in output.iterdir() if p.is_file()}
            scanner.main()
            after = {p.name: (p.read_bytes(), p.stat().st_mtime_ns) for p in output.iterdir() if p.is_file()}
            self.assertEqual(before, after)
            (output / "selection-options.json").unlink()
            scanner.main()
            self.assertEqual((output / "characters.json").stat().st_mtime_ns, before["characters.json"][1])
            self.assertTrue((output / "selection-options.json").is_file())

    def test_custom_voices_follow_profile_order_and_resolve_shared_media(self):
        char = "chr_0001_demo"
        entries = [{"charId": char, "voId": char + "_" + line, "voiceIndex": num,
                    "voiceTitle": {"id": num}} for line, num in [("intro", 1), ("mono", 7)]]
        audio = {str(e["voiceIndex"]): {"path": f"v1d0/Characters/{char}/{e['voId']}.wem",
                    "codec": 4, "speakerChannel": char} for e in entries}
        audio["2"] = {"path": f"v1d0/Characters/{char}/{char}_extra.wem"}
        audio["3"] = {"path": "v1d0/Narrating/Main/au_dlg_example.wem"}
        short = [char + "_jump_sv", char + "_throw_sv"]
        for name in short:
            key = voices.wwise_id(name)
            audio[str(key if key < 2**31 else key - 2**32)] = {
                "path": name, "codec": 4, "speakerChannel": char}
        for table, data in {"AudioDialog": audio, "CharacterTable": {char: {"profileVoice": entries}},
                            "AudioDialogConfigs": {"defaultWwiseEvent": "vo_external_3D"},
                            "I18nTextTable_CN": {"7": "交谈"}}.items():
            (self.root / (table + ".json")).write_text(json.dumps(data), encoding="utf-8")
        catalog = {"catalogs": [{"characterId": char, "routes": [0, 11, 12],
                                 "voiceSources": {short[0]: [12], short[1]: [12], "-2": [12]}}]}
        lines = voices.build(self.root, "1.7.2", catalog)["characters"][char]
        self.assertEqual(list(lines), [e["voId"] for e in entries] + short)
        self.assertEqual(lines[char + "_mono"]["title"], "交谈")
        self.assertTrue(all(lines[name]["externalEventId"] == voices.wwise_id("vo_external_3D")
                            for name in short))

        # A matching game version does not imply a matching Android hotfix.
        device = self.root / "android"
        (device / "Table").mkdir(parents=True)
        snapshot = device / "input-snapshot.json"
        snapshot.write_text(json.dumps({"platform": "Android", "gameVersion": "1.7.2"}))
        catalog_file = device / "voice-catalog-index.json"
        catalog_file.write_text(json.dumps(catalog))
        audio["-42"] = audio.pop("7") | {"path": f"v1d4/Characters/{char}/{char}_mono.wem"}
        (device / "Table/AudioDialog.json").write_text(json.dumps(audio))
        (device / "Table/AudioDialogConfigs.json").write_text(json.dumps({"defaultWwiseEvent": "mobile"}))
        self.ws.values["resource_update"]["table_root"] = str(self.root)
        self.ws.values["game"].update(version="1.7.2", platform="Windows")
        result = voices.for_core(self.ws, "android", "1.7.2", {"inputSnapshot": str(snapshot)}, catalog_file)
        self.assertEqual(result, device / voices.FILE)
        mobile = voices.read(result)["characters"][char]
        self.assertEqual(mobile[char + "_mono"]["title"], "交谈")
        self.assertEqual(mobile[char + "_mono"]["audioDialogKey"], -42)
        self.assertTrue(mobile[char + "_mono"]["path"].startswith("v1d4/"))
        self.assertEqual(mobile[short[0]]["externalEventId"], voices.wwise_id("mobile"))

    def test_voice_catalog_cache_repairs_missing_binary_and_failed_read_keeps_output(self):
        package = self.root / ("A" * 32 + ".chk")
        write_if_changed(package, b"fake package")
        manifest = self.root / "voice-manifest.json"
        write_if_changed(manifest, json.dumps({
            "kind": "endfield-voice-event-media-manifest",
            "pckPackages": [{"mappingLanguage": "English", "source": str(package)}],
            "voices": [{"characterId": "chr_fake", "voiceId": "voice_fake",
                        "languageMappings": [{"language": "English",
                                             "soundSlots": [{"soundObjectId": 1, "mediaId": 42}]}]}],
        }))
        args = types.SimpleNamespace(manifest=manifest, language="English", character_id="chr_fake",
                                     package_path=None, game_path=None, output=self.root / "voice.bevcat",
                                     workspace=self.ws)
        index = types.SimpleNamespace(header_sha256="header", size=package.stat().st_size,
                                      media=[types.SimpleNamespace(file_id=42)])
        calls = []

        def payload(*_):
            calls.append(True)
            return b"fake audio payload"

        generator = types.SimpleNamespace(parse_pck=lambda *_: index, read_pck_payload=payload)
        with patch.object(voice_catalog, "load_generator", return_value=generator):
            report = voice_catalog.build_catalog(args)
            stamp = args.output.stat().st_mtime_ns
            self.assertEqual(voice_catalog.build_catalog(args), report)
            self.assertEqual(len(calls), 1)
            self.assertEqual(args.output.stat().st_mtime_ns, stamp)
            args.output.unlink()
            voice_catalog.build_catalog(args)
            self.assertEqual(len(calls), 2)
            previous = args.output.read_bytes()
            write_if_changed(manifest, manifest.read_text() + "\n")
            generator.read_pck_payload = lambda *_: (_ for _ in ()).throw(OSError("simulated read failure"))
            with self.assertRaises(OSError):
                voice_catalog.build_catalog(args)
            self.assertEqual(args.output.read_bytes(), previous)

    def test_combat_offline_repeat_preserves_registry_overrides_and_outputs(self):
        tables, json_root = self.root / "tables", self.root / "json"
        write_if_changed(tables / "I18nTextTable_CN.json", "{}")
        for directory in ("SkillData", "BuffData"):
            (json_root / directory).mkdir(parents=True)
        output = self.root / "combat/dictionary.json"
        registry = self.root / "id-registry.json"
        write_if_changed(registry, '{"version":1,"ids":["manual_keep"]}')
        write_if_changed(output, '{"manualOverrides":{"manual_keep":{"name":"Manual"}}}')
        argv = ["combat", "--workspace-config", str(self.config), "--verify", "--no-refresh-tables",
                "--no-refresh-json-data", "--table-dir", str(tables), "--json-data-dir", str(json_root),
                "--output", str(output), "--min-output", str(self.root / "web/dict.min.json"),
                "--buff-source-output", str(self.root / "combat/buff-sources.bemap"),
                "--id-registry", str(registry), "--stage-output", str(self.root / "web/stages.json"),
                "--stage-map-output", str(self.root / "web/stage-map.json")]
        with patch.object(sys, "argv", argv), patch.object(combat, "export_web_icons", return_value={"missing": {}}), self.quiet():
            combat.main()
            files = [output, registry, self.root / "web/dict.min.json", self.root / "web/combat-ids.min.json",
                     self.root / "web/stages.json", self.root / "web/stage-map.json", self.root / "combat/buff-sources.bemap"]
            before = [(p.read_bytes(), p.stat().st_mtime_ns) for p in files]
            combat.main()
            self.assertEqual(before, [(p.read_bytes(), p.stat().st_mtime_ns) for p in files])
        self.assertEqual(json.loads(output.read_text(encoding="utf-8"))["manualOverrides"], {"manual_keep": {"name": "Manual"}})
        self.assertIn("manual_keep", json.loads(registry.read_text(encoding="utf-8"))["ids"])

    def test_dictionary_validation_follows_snapshot_and_rejects_missing_ids(self):
        tables = self.root / "tables"
        write_if_changed(tables / "I18nTextTable_CN.json", '{"1":"Name"}')
        write_if_changed(tables / "CharacterTable.json", '{"chr":{"name":1},"internal":{"name":0}}')
        reader = combat.GameTableReader(tables)
        chars = combat.extract_characters(reader)
        combat.verify_dictionary(reader, chars, {}, {})
        with self.assertRaisesRegex(ValueError, "WeaponBasicTable"):
            combat.verify_dictionary(reader, chars, {}, {}, full=True)
        write_if_changed(tables / "WeaponBasicTable.json", '{"wpn":{}}')
        write_if_changed(tables / "DungeonTable.json", '{"stage":{}}')
        weapons = combat.extract_weapons(reader)
        stages, _ = combat.extract_dungeons_and_series(reader)
        previous = {"metadata": {"counts": {"characters": 45}}}
        with self.quiet() as log:
            combat.verify_dictionary(reader, chars, weapons, stages, full=True, previous=previous)
        self.assertIn("45 -> 1", log.getvalue())
        with self.assertRaisesRegex(ValueError, "missing=.*stage"):
            combat.verify_dictionary(reader, chars, weapons, {}, full=True)

    def test_refresh_tries_the_alternate_interpreter_at_most_once(self):
        unpacker = self.root / "tools" / "unpacker"
        resconv = self.root / "tools" / "resconv.exe"
        self.ws.values["tools"].update(endfield_unpacker_root=str(unpacker), resconv=str(resconv))
        bundled = unpacker / ".venv/Scripts/python.exe"
        for name in ("decrypt_vfs.py", "decode_sparkbuffer.py", "decode_json_other.py"):
            write_if_changed(unpacker / name, "# mock tool")
        write_if_changed(bundled, b"fixture")
        write_if_changed(resconv, b"fixture")
        argv = ["refresh", "--game-path", str(self.root)]
        with patch.object(sys, "argv", argv), patch.dict(sys.modules, {"Crypto": None}), \
                patch.object(refresh, "load_workspace", return_value=self.ws), \
                patch.object(refresh.subprocess, "run", return_value=types.SimpleNamespace(returncode=5)) as launch:
            with patch.dict(os.environ, {"BE_REFRESH_PYTHON_RETRIED": ""}):
                self.assertEqual(refresh.main(), 5)
            self.assertEqual(launch.call_args.args[0][0], str(bundled))
            child = launch.call_args.kwargs["env"]
            self.assertEqual(child["BE_REFRESH_PYTHON_RETRIED"], "1")
            with patch.dict(os.environ, child), self.assertRaisesRegex(RuntimeError, "pycryptodome"):
                refresh.main()
            with patch.object(sys, "executable", str(bundled)), self.assertRaisesRegex(RuntimeError, "pycryptodome"):
                refresh.main()
            launch.assert_called_once()

    def test_partial_avatar_index_preserves_old_images_and_provenance(self):
        directory, overlay = self.root / "portraits", self.root / "overlay"
        rows = [dict(id="chr_one", name="One", source="/images/characters/old.png",
                     sourceUrl="https://example.invalid/old.png", sourceSha256="old", resourceId=1050),
                dict(id="chr_two", name="Two", source="/images/characters/two.png", resourceId=1051)]
        for row in rows:
            write_if_changed(directory / (row["id"] + ".png"), b"existing")
        manifest = self.root / "characters.json"
        write_if_changed(manifest, json.dumps({"characters": rows}))
        page = b'href="/zh-CN/wiki/characters/chr_one" data-testid="rarity-frame-image" src="/images/characters/new.png" <h3>One</h3>'
        args = types.SimpleNamespace(output=directory, overlay_output=overlay, index_url="https://example.invalid/",
                                     missing_only=False, workspace=self.ws)
        with patch.object(avatars, "parse_args", return_value=args), self.quiet(), \
                patch.object(avatars, "download", side_effect=[page,b"not decodable"]) as download:
            avatars.main()
        self.assertEqual(download.call_count, 2)
        output = json.loads(manifest.read_text(encoding="utf-8"))["characters"]
        self.assertEqual([row["resourceId"] for row in output], [1050, 1051])
        for key in ("source", "sourceUrl", "sourceSha256"):
            self.assertEqual(output[0][key], rows[0][key])
        self.assertEqual((directory / "chr_one.png").read_bytes(), b"existing")
        self.assertNotIn(", 1000}", (overlay / "character_assets.generated.h").read_text(encoding="utf-8"))

    def test_web_icon_retirement_requires_complete_and_successful_export(self):
        from PIL import Image
        source, output = self.root / "icons", self.root / "web"
        source.mkdir()
        for name in ("old", "skill", "item", "suit", "char"):
            Image.new("RGB", (1,1)).save(source / (name + ".png"))
        data = {"skills":{"s":{"iconId":"old"}}, "weapons":{"w":{"iconId":"item"}},
                "suits":{"u":{"logoName":"suit"}}, "characters":{"char":{}}}
        old, manual = output / "skills/old.png", output / "skills/manual.png"
        with self.quiet():
            combat.export_web_icons(data, source, source, output)
            write_if_changed(manual, b"manual")
            changed = output / "items/item.png"
            modified = b"m" * changed.stat().st_size
            write_if_changed(changed, modified)
            future = changed.stat().st_mtime_ns + 2_000_000_000
            os.utime(changed, ns=(future, future))
            combat.export_web_icons({}, source, source, output)
            data["weapons"]["w"]["iconId"] = "skill"
            self.assertTrue(old.exists())
            data["skills"]["s"]["iconId"] = "skill"
            combat.export_web_icons(data, source, source, output)
            self.assertTrue(old.exists())
            data["skills"]["s"]["iconId"] = "missing"
            combat.export_web_icons(data, source, source, output, complete_snapshot=True)
            self.assertTrue(old.exists())
            data["skills"]["s"]["iconId"] = "skill"
            write_if_changed(source / "char.png", b"broken")
            with self.assertRaises(OSError):
                combat.export_web_icons(data, source, source, output, refresh_existing=True, complete_snapshot=True)
            self.assertTrue(old.exists())
            Image.new("RGB", (1,1)).save(source / "char.png")
            combat.export_web_icons(data, source, source, output, complete_snapshot=True)
            self.assertFalse(old.exists())
            self.assertEqual(manual.read_bytes(), b"manual")
            self.assertEqual(changed.read_bytes(), modified)

    def test_small_valid_prefab_input_is_usable(self):
        for filename in ("Bundles/Windows/manifest.hgmmap","TableCfg/AudioDialog.bytes",
                         "Json/NPC/PrefabInfo/npc_chr_0001_a.json","resconv"):
            write_if_changed(self.root / filename, b"fixture")
        write_if_changed(self.root/"Bundles/Windows/manifest.json",'{"Assets":[1],"Bundles":[1]}')
        spark = types.SimpleNamespace(parse_sparkbuffer=lambda _: ("AudioDialog",{"one":{}}))
        decoder = types.SimpleNamespace(decode_file=lambda _: ('{"correspondingCharId":"chr_0001_a"}',None))
        with patch.object(refresh.subprocess,"run"),patch.object(refresh,"load_module",side_effect=[spark,decoder]):
            counts,excluded = refresh.convert_inputs(self.root,self.root/"resconv",self.root,"Windows")
        self.assertEqual(counts["prefabInfoCount"],1)
        self.assertFalse(excluded)

    def test_input_refresh_cache_and_conversion_failure_keep_valid_snapshot(self):
        game = self.root / "fake-game"
        (game / "Endfield_Data/StreamingAssets/VFS").mkdir(parents=True)
        unpacker = self.root / "unpacker"
        for name in ("decrypt_vfs.py", "decode_sparkbuffer.py", "decode_json_other.py"):
            write_if_changed(unpacker / name, "# mock tool")
        resconv = self.root / "ResConv.exe"
        write_if_changed(resconv, b"mock tool")
        record = refresh.VfsRecord("TableCfg/AudioDialog.bytes", "StreamingAssets", "Table",
                                   "A" * 32, 0, 1, False, 0, "B" * 32, "C" * 32)
        selected = [record]
        output = self.root / "inputs"
        calls = []

        def extract(_unpacker, _roots, staging, _pattern, records):
            calls.append(True)
            write_if_changed(staging / "TableCfg/AudioDialog.bytes", b"x")
            return records

        def convert(_root, _tool, staging, _platform, _env):
            if len(selected) == 1:
                write_if_changed(staging / "Json_decrypted/NPC/PrefabInfo/npc_chr_0001_a.json", "{}")
            write_if_changed(staging / "Json_decrypted/NPC/PrefabInfo/npc_chr_0002_b.json", "{}")
            write_if_changed(staging / "Table/AudioDialog.json", "{}")
            write_if_changed(staging / "Bundles/Windows/manifest.json", "{}")
            return {"prefabInfoCount": 30, "audioDialogRows": 1, "manifestAssets": 1}, set()

        argv = ["refresh", "--workspace-config", str(self.config), "--game-path", str(game), "--resconv", str(resconv)]
        configured = json.loads(self.config.read_text(encoding="utf-8"))
        configured["tools"] = {"endfield_unpacker_root": str(unpacker)}
        self.config.write_text(json.dumps(configured), encoding="utf-8")
        with patch.object(sys, "argv", argv), patch.object(sys, "path", list(sys.path)), \
                patch.dict(sys.modules, {"Crypto": types.ModuleType("Crypto")}), \
                patch.object(refresh, "load_module", return_value=types.SimpleNamespace()), \
                patch.object(refresh, "select_overlay", return_value=selected), \
                patch.object(refresh, "extract_overlay", side_effect=extract), \
                patch.object(refresh, "convert_inputs", side_effect=convert) as conversion, self.quiet():
            refresh.main()
            stamp = (output / "input-snapshot.json").stat().st_mtime_ns
            refresh.main()
            self.assertEqual(len(calls), 1)
            self.assertEqual((output / "input-snapshot.json").stat().st_mtime_ns, stamp)
            (output / "Table/AudioDialog.json").unlink()
            refresh.main()
            self.assertEqual(len(calls), 2)
            before = (output / "input-snapshot.json").read_bytes()
            selected.append(refresh.VfsRecord("TableCfg/other.bytes", "Persistent", "Table",
                                             "D" * 32, 0, 1, False, 0))
            with self.assertRaisesRegex(ValueError, "separate --output"):
                refresh.main()
            self.assertEqual((output / "input-snapshot.json").read_bytes(), before)
            self.assertTrue((output / "Json_decrypted/NPC/PrefabInfo/npc_chr_0001_a.json").is_file())
            conversion.side_effect = ValueError("simulated conversion failure")
            with self.assertRaises(ValueError):
                refresh.main()
            self.assertEqual((output / "input-snapshot.json").read_bytes(), before)
            self.assertEqual((output / "Table/AudioDialog.json").read_text(), "{}")

            # A new patch may legitimately drop an old character. Allow the
            # refresh and keep the exact former snapshot outside the active tree.
            configured["game"]["snapshot"] = "next-patch"
            self.config.write_text(json.dumps(configured), encoding="utf-8")
            write_if_changed(output / "manual.json", "local")
            conversion.side_effect = convert
            refresh.main()
            archive, = output.parent.glob("inputs.previous-*")
            self.assertEqual((archive / "input-snapshot.json").read_bytes(), before)
            missing = "Json_decrypted/NPC/PrefabInfo/npc_chr_0001_a.json"
            self.assertEqual((archive / missing).read_text(), "{}")
            self.assertFalse((output / missing).exists())
            self.assertEqual((archive / "TableCfg/AudioDialog.bytes").read_bytes(), b"x")
            self.assertFalse((archive / "manual.json").exists())
            self.assertEqual((output / "manual.json").read_text(), "local")
            self.assertEqual(json.loads((output / "input-snapshot.json").read_text())["resourceSnapshot"], "next-patch")

    def test_icon_cache_reuses_selection_and_extracts_only_missing_file(self):
        streaming = self.root / "fake-game/Endfield_Data/StreamingAssets"
        write_if_changed(streaming / "VFS/Bundles/Bundles.blc", "vfs-A")
        extractor = self.root / "extractor.exe"
        write_if_changed(extractor, b"mock tool")
        cache = self.root / "icon-cache"
        calls = []

        def extract(command, **_):
            calls.append(command)
            pattern = command[command.index("--asset-name") + 1]
            output = Path(command[command.index("--out") + 1])
            for name in ("icon_a", "icon_b"):
                if name in pattern:
                    write_if_changed(output / f"{name}.png", b"mock PNG")

        with patch.object(combat.subprocess, "run", side_effect=extract):
            combat.extract_named_icons({"icon_a", "icon_b"}, streaming, None, extractor, cache, 2, self.ws)
            stamp = (cache / "icon_a.png").stat().st_mtime_ns
            combat.extract_named_icons({"icon_a", "icon_b"}, streaming, None, extractor, cache, 2, self.ws)
            self.assertEqual(len(calls), 1)
            (cache / "icon_b.png").unlink()
            combat.extract_named_icons({"icon_a", "icon_b"}, streaming, None, extractor, cache, 2, self.ws)
            self.assertEqual(len(calls), 2)
            self.assertNotIn("icon_a", calls[-1][calls[-1].index("--asset-name") + 1])
            self.assertEqual((cache / "icon_a.png").stat().st_mtime_ns, stamp)

    def test_scan_character_assets_deduplicates_shared_codename_variants(self):
        prefabs = self.root / "prefabs"
        for cid, part in (
            ("chr_0037_minghe", "chr_0037_minghe_postmodel"),
            ("chr_0037_minghe02", "chr_0037_minghe02_postmodel"),
            ("chr_0037_minghe03", "chr_0037_minghe03_postmodel"),
            ("chr_0038_purrche", "chr_0038_purrche_postmodel"),
        ):
            codename = "purrchena" if cid == "chr_0038_purrche" else "minghe"
            rig = "Female" if cid == "chr_0038_purrche" else "Tallmale"
            write_if_changed(
                prefabs / f"npc_{cid}.json",
                json.dumps({
                    "id": f"npc_{cid}",
                    "correspondingCharId": None,
                    "cpuAnimationTempletName": f"NPC/AnimationConfig/Humanoid/{rig}/{codename}",
                    "partNameIdList": [part],
                }),
            )
        available = {
            "assets/beyond/dynamicassets/gameplay/actors/postmodels/characters/chr_0037_minghe_postmodel.prefab",
            "assets/beyond/dynamicassets/gameplay/actors/postmodels/characters/chr_0037_minghe02_postmodel.prefab",
            "assets/beyond/dynamicassets/gameplay/actors/postmodels/characters/chr_0037_minghe03_postmodel.prefab",
            "assets/beyond/dynamicassets/gameplay/actors/postmodels/characters/chr_0038_purrche_postmodel.prefab",
            "assets/beyond/dynamicassets/gameplay/prefabs/uimodels/chr_0037_minghe_uimodel.prefab",
        }
        selected, deduped = scanner.select_canonical_prefab_records(prefabs, available)
        self.assertEqual([item[2] for item in selected], ["chr_0037_minghe", "chr_0038_purrche"])
        self.assertEqual([item["characterId"] for item in deduped], ["chr_0037_minghe02", "chr_0037_minghe03"])


if __name__ == "__main__":
    unittest.main()
