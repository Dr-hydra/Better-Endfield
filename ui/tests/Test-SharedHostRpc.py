import json
import base64
import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import uuid
import zipfile


skipped = []


def skip(reason):
    print("SKIP", reason)
    skipped.append(reason)


class RpcClient:
    def __init__(self, name):
        for _ in range(60):
            try:
                self.pipe = open(r"\\.\pipe" + "\\" + name, "r+b", buffering=0)
                break
            except OSError:
                time.sleep(0.1)
        else:
            raise RuntimeError("Host pipe did not become available")
        self.request_id = 0
        self.events = []

    def read(self, length):
        data = bytearray()
        while len(data) < length:
            part = self.pipe.read(length - len(data))
            if not part:
                raise EOFError("Host closed the pipe")
            data.extend(part)
        return data

    def call(self, method, **params):
        self.request_id += 1
        data = json.dumps({"jsonrpc": "2.0", "id": self.request_id, "method": method, "params": params}).encode()
        self.pipe.write(struct.pack("<I", len(data)) + data)
        while True:
            size, = struct.unpack("<I", self.read(4))
            message = json.loads(self.read(size))
            if "id" in message:
                assert message["id"] == self.request_id, (method, message)
                assert "error" not in message, (method, message)
                return message["result"]
            assert message["method"].startswith("event."), message
            self.events.append(message)

    def error(self, method, **params):
        try:
            self.call(method, **params)
        except AssertionError as exc:
            name, response = exc.args[0]
            assert name == method and response["id"] == self.request_id
            return response["error"]
        raise AssertionError(f"{method} unexpectedly succeeded")


def check_schemas(client):
    for module, code in {
        "camera": "CAM", "display": "DSP", "settings": "SYS", "ui": "UI",
        "voice": "VOX", "music": "BGM", "actions": "ACT", "model": "TTL",
        "media-screen": "MED", "weapon-appearance": "WPN", "gacha": "GCH",
        "combat": "CMB", "workshop": "WKS", "custom-model": "BEM", "about": "ABT",
    }.items():
        result = client.call("schema.getPage", moduleId=module)
        assert result["moduleId"] == module and result["moduleCode"] == f"BE-{code}", result
        assert result["title"] and any(tab["sections"] for tab in result["tabs"]), module
    assert client.error("schema.getPage", moduleId="missing")["code"] == -32602
    caps = client.call("system.getCapabilities")
    assert "xinput.install" in caps["actionRun"] and "steam.launch" in caps["desktopActions"]


def check_configuration_safety(client, root):
    profile = root / "profile"
    settings, display = profile / "ui-settings.json", profile / "display-settings.json"
    ini = profile / "BetterEndfieldNext.ini"
    for path, key, value in ((settings, "app.Language", "en-US"), (display, "display.Enabled", True)):
        path.write_bytes(b'{"broken":')
        assert client.error("config.patch", key=key, value=value)["code"] == -32000
        assert path.read_bytes() == b'{"broken":'
        path.write_text('{"Extension":{"unknown":7}}', encoding="utf-8")
        client.call("config.patch", key=key, value=value)
        assert json.loads(path.read_bytes())["Extension"] == {"unknown": 7}
    assert "Language=en_US" in ini.read_text(encoding="utf-16")
    good = settings.read_bytes()
    settings.write_bytes(b'{"broken":')
    client.call("config.patch", key="mod.HideUidEnabled", value=False)
    assert settings.read_bytes() == b'{"broken":' and "Language=en_US" in ini.read_text(encoding="utf-16")
    settings.write_bytes(good)
    original = ("[betterendfieldnext.camera]\n"
                "mmd_face_file=表情.vmd\nmmd_music_file=test.wav\nmmd_audio_offset=-0.123456789\n"
                "vmd_outline=true\nvmd_outline_width=8\n"
                "[ betterendfieldnext.ui ] ; annotated\nmouse_to_touch_enabled=false\nHIDE_UID_ENABLED=true\nbroken\n"
                "; owned by a different component\n[extension]\ncustom=value\n"
                "[Host]\nmodules_root=previous\n[Loader]\ninstall_root=previous\n")
    ini.write_bytes(original.encode("utf-8"))
    client.call("config.get")
    assert ini.read_bytes() == original.encode("utf-8")
    injector = root / "install/loaders/BetterEndfieldNext.Injector.exe"
    moved = injector.with_suffix(".off")
    injector.rename(moved)
    try:
        client.call("config.patch", key="mod.LogoThemeEnabled", value=True)
        generated = ini.read_text(encoding="utf-16")
        assert "logo_theme_enabled=true" in generated and "model_path_hash=" not in generated
        assert "modules_root=previous" in generated and "install_root=previous" in generated
        assert "vmd_outline" not in generated
        assert client.error("config.patch", key="mod.ModelReplacementEnabled", value=True)["code"] == -32602
    finally:
        moved.rename(injector)
    client.call("config.patch", key="mod.LogoThemeEnabled", value=False)
    client.call("config.patch", key="mod.FreeCameraMovementSpeed", value=5)
    generated = ini.read_text(encoding="utf-16")
    for entry in original.splitlines()[1:4]:
        assert entry in generated.splitlines()
    assert "Language=en_US" in generated
    assert "mouse_to_touch_enabled=false" in generated and "; broken" in generated
    assert "hide_uid_enabled=true" in generated and "HIDE_UID_ENABLED" not in generated
    assert generated.count("[ betterendfieldnext.ui ]") == 1 and "[betterendfieldnext.ui]" not in generated
    assert "; owned by a different component\n[extension]\ncustom=value" in generated
    # Force failure in the second file of a linked gacha setting. A language /
    # theme preference still writes successfully while native INI is unavailable.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateFileW.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.CreateFileW(str(ini), 0x80000000, 1, None, 3, 0, None)
    assert handle != wintypes.HANDLE(-1).value
    try:
        before = settings.read_bytes()
        assert client.error("config.patch", key="app.GachaEnabled", value=True)["code"] == -32000
        assert settings.read_bytes() == before
        client.call("config.patch", key="app.Theme", value="Dark")
        assert json.loads(settings.read_bytes())["Theme"] == "Dark"
        result = client.call("config.patch", key="app.Language", value="zh-CN")
        assert result["ok"] and result["warning"] == "language_sync_pending"
    finally:
        kernel.CloseHandle(handle)
    assert ini.read_text(encoding="utf-16") == generated
    assert "warning" not in client.call("config.patch", key="app.Language", value="en-US")
    assert not list(profile.glob("*.tmp")) and not list(profile.glob("*.bak"))
    client.call("config.patch", key="app.LoaderMode", value=None)
    assert client.call("config.get")["app"]["loaderMode"] == "none"
    assert client.error("config.patch", key="app.LoaderMode", value="unknown")["code"] == -32602
    client.call("config.patch", key="mod.VoiceLanguageRules", value="*=JP, *=GLOBAL")
    client.call("config.patch", key="mod.VoiceRouterEnabled", value=True)
    assert "voice_language_rules=*:FollowGlobal" in ini.read_text(encoding="utf-16")
    rules = "OldSpeaker=kr,Missing:Future,broken,ALIAS=en,alias=DEFAULT,*=GLOBAL"
    ini.write_text(ini.read_text(encoding="utf-16").replace("voice_language_rules=*:FollowGlobal",
                   "voice_language_rules=" + rules), encoding="utf-16")
    # Only one speaker is changed. An unmapped older speaker cannot invalidate
    # the other rows or force preparation of a catalog with a guessed ID.
    def edit_voice(**change):
        return client.call("config.patch", key="mod.VoiceLanguageRules", value=change)
    patched = edit_voice(speaker="*", language="FollowGlobal")
    assert patched["voiceLanguageRules"].splitlines() == ["OldSpeaker=kr", "ALIAS=en", "alias=DEFAULT", "*:FollowGlobal"]
    assert patched["unrecognizedVoiceRules"].splitlines() == ["Missing:Future", "broken"]
    assert client.call("config.get")["mod"]["unrecognizedVoiceRules"] == patched["unrecognizedVoiceRules"]
    persisted = ini.read_text(encoding="utf-16")
    assert "voice_language_rules=OldSpeaker=kr,ALIAS=en,alias=DEFAULT,*:FollowGlobal" in persisted
    assert "unrecognized_voice_rules=Missing:Future,broken" in persisted
    for bad in ("*=Future", {"speaker": "*", "language": "CN,*=EN"}, {"speaker": "unlisted", "language": "EN"}):
        assert client.error("config.patch", key="mod.VoiceLanguageRules", value=bad)["code"] == -32602
    assert ini.read_text(encoding="utf-16") == persisted
    assert edit_voice(speaker="aLiAs", language=None)["voiceLanguageRules"].splitlines() == ["OldSpeaker=kr", "*:FollowGlobal"]
    assert edit_voice(removeRaw="broken")["unrecognizedVoiceRules"] == "Missing:Future"
    assert not edit_voice(removeRaw="Missing:Future")["unrecognizedVoiceRules"]
    client.call("config.patch", key="mod.VoiceRouterEnabled", value=False)
    client.call("config.patch", key="mod.VoiceLanguageRules", value="")
    for source, mmd, enabled, local in (("video", False, True, True), ("window", False, True, False),
                                        ("image", True, True, True), ("image", False, False, False)):
        client.call("config.patch", key="mod.MediaScreen.Source", value=source)
        client.call("config.patch", key="mod.MediaScreen.Enabled", value=True)
        client.call("config.patch", key="mod.FreeCameraExtras.MmdEnabled", value=mmd)
        client.call("config.patch", key="mod.MusicReplacementEnabled", value=True)
        for _ in range(2):
            client.call("omnimix.unregister")
            music = ini.read_text(encoding="utf-16").split("[betterendfieldnext.music]")[1].split("[")[0].splitlines()
            assert {f"enabled={str(enabled).lower()}", "music_replacement_enabled=false",
                    f"local_playback_enabled={str(local).lower()}"} <= set(music), music
    client.call("config.patch", key="mod.MediaScreen.Enabled", value=False)
    client.call("config.patch", key="mod.MediaScreen.Width", value=3840)
    assert client.error("config.patch", key="mod.MediaScreen.Height", value=3840)["code"] == -32602
    images = [f"C:/{'a' * 140}/{i}.png" for i in range(257)]
    client.call("config.patch", key="mod.MediaScreen.ImagePaths", value="\r\n".join(images[:256]))
    assert client.error("config.patch", key="mod.MediaScreen.ImagePaths", value="|".join(images))["code"] == -32602
    assert client.call("config.get")["mod"]["mediaScreen"]["imagePaths"] == "|".join(images[:256])
    client.call("config.patch", key="mod.MediaScreen.ImagePaths", value="")
    oversized = "|".join(f"C:/{'p' * 8192}/{index}.png" for index in range(130))
    assert client.error("config.patch", key="mod.MediaScreen.ImagePaths", value=oversized)["code"] == -32602
    hand_edited = ini.read_text(encoding="utf-16").replace("image_paths=", "inspect_receivers=true\nimage_paths=" + oversized)
    ini.write_text(hand_edited, encoding="utf-16")
    client.call("config.patch", key="mod.MediaScreen.Enabled", value=False)
    client.call("config.patch", key="mod.FreeCameraMovementSpeed", value=6)
    assert oversized in ini.read_text(encoding="utf-16")
    assert client.error("config.patch", key="mod.MediaScreen.Enabled", value=True)["code"] == -32602
    client.call("config.patch", key="mod.MediaScreen.ImagePaths", value="")
    assert "inspect_receivers=true" in ini.read_text(encoding="utf-16")
    client.call("config.patch", key="mod.MediaScreen.Hotkey", value="SHIFT+CTRL+0")
    client.call("config.patch", key="mod.MediaScreen.Source", value="video")
    client.call("config.patch", key="mod.MediaScreen.Enabled", value=True)
    client.call("config.patch", key="mod.MediaScreen.ControlHotkey", value="CONTROL+SHIFT+0")
    assert client.error("config.patch", key="mod.MediaScreen.PauseHotkey", value="CTRL+SHIFT+0")["code"] == -32602
    client.call("config.patch", key="mod.MediaScreen.Enabled", value=False)
    client.call("config.patch", key="mod.MediaScreen.ControlHotkey", value="ALT+-")
    client.call("config.patch", key="mod.MediaScreen.Hotkey", value="-")
    client.call("config.patch", key="mod.MediaScreen.Resolution", value={"width": 128, "height": 128})
    for key, value in (("Fps", 10), ("SlideInterval", 300), ("Gain", 0.25)):
        client.call("config.patch", key="mod.MediaScreen." + key, value=value)
    current = client.call("config.get")["mod"]["mediaScreen"]
    assert [current[k] for k in ("width", "height", "fps", "slideInterval", "gain")] == [128,128,10,300,0.25]
    for key, value in (("Fps", -1), ("SlideInterval", 3601), ("Gain", 3)):
        client.call("config.patch", key="mod.MediaScreen." + key, value=value)
    on_disk = ini.read_text(encoding="utf-16").split("[betterendfieldnext.media_screen]")[1].split("[")[0].splitlines()
    assert {"fps=1", "slide_interval=3600", "gain=2"} <= set(on_disk)


def check_desktop_settings(client, root):
    preset = client.call("actions.listPresets")[-1]
    action = preset["actions"][-1]
    client.call("actions.selectPreset", characterId=preset["id"], actionId=action["id"],
                enableReplacement=True, resetLoop=True)
    ini = root / "profile/BetterEndfieldNext.ini"
    client.call("config.patch", key="mod.Scale", value=0.25)
    client.call("config.patch", key="mod.UseCrossfade", value=True)
    region = {"loopStart": 4.0, "loopEnd": 4.5, "crossfadeDuration": 0.8}
    result = client.call("config.patch", key="mod.LoopRegion", value=region)
    assert result["crossfadeDuration"] == 0.25
    saved = ini.read_bytes()
    for key, value in (("mod.LoopStart", 4.6), ("mod.LoopEnd", 4.04), ("mod.Scale", 11),
                       ("mod.LoopRegion", dict(region, loopStart=5.0))):
        assert client.error("config.patch", key=key, value=value)["code"] == -32602
    assert ini.read_bytes() == saved
    client.call("config.patch", key="mod.LoopEnd", value=4.1)
    loop = client.call("config.get")["mod"]
    assert loop["loopStart"] == 4 and loop["loopEnd"] == 4.1 and loop["crossfadeDuration"] == 0.05
    assert loop["scale"] == 0.25
    client.call("config.patch", key="mod.UseCrossfade", value=False)
    client.call("config.patch", key="mod.LoopStart", value=6)
    assert client.error("config.patch", key="mod.UseCrossfade", value=True)["code"] == -32602
    client.call("config.patch", key="mod.LoopEnd", value=7)
    original = ini.read_text(encoding="utf-16")
    client.call("config.patch", key="mod.Logging.Level", value="warn")
    client.call("config.patch", key="mod.Logging.Modules.music", value="debug")
    assert client.error("config.patch", key="mod.Logging.Level", value="invalid")["code"] == -32602
    assert client.error("config.patch", key="mod.Logging.Modules.fake", value="info")["code"] == -32602
    after = ini.read_text(encoding="utf-16")
    assert original.split("[betterendfieldnext.model]")[-1] == after.split("[betterendfieldnext.model]")[-1]
    client.call("config.patch", key="mod.HideUidEnabled", value=True)
    client.call("config.patch", key="display.Backend", value="Fsr31")
    snapshot = client.call("config.get")
    assert snapshot["displayBackendName"] == "Fsr31"
    mod = snapshot["mod"]
    assert mod["modelReplacementEnabled"] and mod["logging"]["level"] == "warn"
    assert mod["logging"]["modules"]["music"] == "debug"
    client.call("config.patch", key="mod.Logging.Modules.music", value="inherit")
    client.call("config.patch", key="mod.Logging.Level", value="info")
    assert "music" not in client.call("config.get")["mod"]["logging"]["modules"]
    assert mod["modelPath"] == preset["model"]["path"] and mod["finalPath"] == action["path"]
    assert mod["finalLoop"] == mod["finalNativeLoop"] == action["nativeLoop"]
    # The stock screens use a launch preference, leaving the custom preset intact.
    ini = root / "profile/BetterEndfieldNext.ini"
    for gender in (1, 2, 0):
        client.call("config.patch", key="mod.OriginalTitleGender", value=gender)
        stock = client.call("config.get")["mod"]
        assert stock["modelReplacementEnabled"] and stock["originalTitleGender"] == gender
        assert (stock["character"], stock["finalAction"]) == (preset["id"], action["id"])
        model = ini.read_text(encoding="utf-16").split("[betterendfieldnext.model]")[1].split("[")[0].splitlines()
        assert {"enabled=false", "model_replacement_enabled=false", "original_title_enabled=true"} <= set(model)
    client.call("config.patch", key="mod.ModelReplacementEnabled", value=False)
    assert "original_title_enabled=false" in ini.read_text(encoding="utf-16")
    assert client.call("config.get")["mod"]["originalTitleGender"] == 0
    client.call("actions.selectPreset", characterId=preset["id"], actionId=action["id"], enableReplacement=True)
    assert client.call("config.get")["mod"]["originalTitleGender"] == -1
    assert "model_replacement_enabled=true" in ini.read_text(encoding="utf-16")
    for enabled in (True, False):
        client.call("model.setSetting", key="forceApply", value=enabled)
        assert client.call("model.listPackages")["settings"]["forceApply"] == enabled

    client.call("config.patch", key="mod.MediaScreen.Resolution", value={"width": 1536, "height": 864})
    client.call("config.patch", key="mod.MediaScreen.Window", value={"handle": 4294967297, "pid": 123})
    client.call("config.patch", key="mod.MediaScreen.ImagePaths", value="a.png|b.jpg")
    media = client.call("config.get")["mod"]["mediaScreen"]
    assert (media["width"], media["height"]) == (1536, 864)
    assert (media["windowHandle"], media["windowPid"]) == (4294967297, 123)
    assert media["imagePaths"] == "a.png|b.jpg"

    pack = root / "test.bevoice"
    with zipfile.ZipFile(pack, "w") as archive:
        archive.writestr("manifest.json", json.dumps({
            "schemaVersion": 1, "kind": "betterendfield-voice-pack", "id": "test", "name": "Test",
            "version": "1", "entries": [{"characterId": "chr_test", "voiceId": "test",
                                         "file": "audio/test.wav", "durationSeconds": 1}]}))
        archive.writestr("audio/test.wav", bytes(128))
    client.call("voice.importPack", path=str(pack))
    assert client.call("voice.listPacks")["packs"][0]["id"] == "test"
    catalog = root / "profile/catalog/voice.custom.becat"
    assert catalog.read_bytes().startswith(b"BEVCAT01\x03\x00")
    assert client.call("config.get")["mod"]["voiceCustomReplacementsEnabled"]
    def update(voices, pack_id="test", marker=b"test", seconds=1.25):
        with zipfile.ZipFile(pack, "w") as archive:
            archive.writestr("manifest.json", json.dumps({
                "schemaVersion": 1, "kind": "betterendfield-voice-pack", "id": pack_id, "name": pack_id,
                "version": "2", "entries": [{"characterId": "chr_test", "voiceId": v,
                    "file": f"audio/{v}.wem", "durationSeconds": seconds} for v in voices]}))
            for voice in voices:
                archive.writestr(f"audio/{voice}.wem", b"RIFF\x08\0\0\0WAVE" + marker)
        client.call("voice.importPack", path=str(pack))
        return catalog.read_bytes() if catalog.exists() else None

    single = update(["chr_test_mono"])
    assert struct.unpack_from("<HHI", single, 8) == (4, 65535, 0)
    mixed = update(["chr_test_mono", "test"])
    assert struct.unpack_from("<HHI", mixed, 8) == (4, 65535, 1)
    assert b"v1d0/characters/chr_test/chr_test_mono.wem" in mixed
    assert mixed.endswith(struct.pack("<iIIQI", -123, 4, 0, 64, 16))
    try:
        update(["chr_test_mono", "au_dlg_story"])
    except AssertionError as exc:
        assert "au_dlg_story" in str(exc)
    else:
        raise AssertionError("unlisted story line accepted")
    assert catalog.read_bytes() == mixed
    def states():
        return [(p["id"], p["enabled"], p["effectiveCount"], p["entryCount"])
                for p in client.call("voice.listPacks")["packs"]]

    extra = update(["chr_test_mono"], "zextra", b"more", 2.5)
    assert states() == [("zextra", True, 1, 1), ("test", True, 1, 2)]
    assert b"WAVEmore" in extra and b"WAVEtest" in extra
    assert b"chr_test_mono" + struct.pack("<f", 2.5) in extra
    client.call("voice.movePack", id="test", shift=-1)
    assert states() == [("test", True, 2, 2), ("zextra", True, 0, 1)]
    assert catalog.read_bytes() == mixed
    client.call("voice.setPackEnabled", id="test", enabled=False)
    assert states() == [("test", False, 0, 2), ("zextra", True, 1, 1)]
    assert b"WAVEtest" not in catalog.read_bytes()
    order = root / "profile/voice-pack-order.json"
    original = order.read_bytes()
    active_catalog = catalog.read_bytes()
    order.write_bytes(b"broken")
    assert states() == [("test", False, 0, 2), ("zextra", True, 1, 1)]
    order.unlink()
    assert states() == [("test", False, 0, 2), ("zextra", True, 1, 1)]
    order.with_name(order.name + ".last-good").unlink()
    assert all(p["needsRecovery"] and not p["enabled"] for p in client.call("voice.listPacks")["packs"])
    assert catalog.read_bytes() == active_catalog
    order.write_bytes(original)
    client.call("voice.setPackEnabled", id="zextra", enabled=False)
    assert not catalog.exists() and not client.call("config.get")["mod"]["voiceCustomReplacementsEnabled"]
    assert update(["chr_test_mono"], "zextra", b"edit", 3.0) is None
    assert states() == [("test", False, 0, 2), ("zextra", False, 0, 1)]
    for name in ("test", "zextra"):
        client.call("voice.setPackEnabled", id=name, enabled=True)
    assert catalog.read_bytes() == mixed
    client.call("voice.movePack", id="test", shift=1)
    assert b"WAVEedit" in catalog.read_bytes()
    client.call("voice.removePack", id="zextra")
    assert catalog.read_bytes() == mixed
    client.call("voice.removePack", id="test")
    assert not catalog.exists() and not client.call("config.get")["mod"]["voiceCustomReplacementsEnabled"]


def check_author_panel(client, install):
    # Reuse the converter's valid 1.3 package with a dependent group and slider.
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/CustomModel"))
    from test_bem_v13 import fixture
    from bem_assets import encode_ui
    model = fixture()
    model.m["package_id"] = "fixture.author"
    model.m["target"]["character_id"] = "chr_0000_fixture"
    model.m["option_groups"].append(dict(id="extra", name="Extra", default="off",
                                         choices=[dict(id="off", name="Off"), dict(id="on", name="On")]))
    model.m["selection_constraints"] = [{"not": {"all": [{"eq": ["outfit", "b"]}, {"eq": ["extra", "on"]}]}}]
    model.m["parameters"][0].update(step=10, available_when={"eq": ["outfit", "b"]})
    entry = b"<title>Fixture</title>"
    model.m["ui"] = model.payload(encode_ui({"index.html": entry}))
    source = install / "models" / "Renamed model.bem"
    model.write(source)
    sys.path.pop(0)
    folder = source.parent / "assets" / source.stem
    (folder / "ui").mkdir(parents=True)
    (folder / ".bem-owner").write_text(model.m["package_id"])
    page = folder / "ui" / "index.html"
    page.write_bytes(entry)

    package = next(p for p in client.call("model.listPackages")["packages"] if p["id"] == model.m["package_id"])
    session = dict(id=package["id"], stamp=package["authorStamp"])
    def apply(**patch):
        return client.call("model.authorApply", **session, operation="apply", args=patch)
    initial = client.call("model.authorState", **session)["snapshot"]
    assert set(initial["info"]) == {"name", "author", "version", "targetId"}
    assert initial["state"]["availableGroups"] == ["outfit", "extra"] and initial["state"]["availableParameters"] == []
    assert initial["state"]["availableChoices"]["part"] == []
    for invalid in ({"parameters": {"body": 10}}, {"options": {"outfit": "b"}, "parameters": {"body": 13}},
                    {"options": {"outfit": "b", "extra": "on"}}, {"options": {"outfit": "b"}, "enabled": True}):
        try:
            apply(**invalid)
        except AssertionError as error:
            method, message = error.args[0]
            assert method == "model.authorApply" and "error" in message
        else:
            raise AssertionError("Invalid web patch accepted")
        assert client.call("model.authorState", **session)["snapshot"] == initial
    state = apply(options={"part": "off", "outfit": "b"}, parameters={"body": 650})["snapshot"]["state"]
    assert state["availableParameters"] == ["body"] and state["parameters"]["body"] == 650
    assert state["availableChoices"]["extra"] == ["off"]
    hidden = apply(options={"outfit": "a"})["snapshot"]["state"]
    assert hidden["options"]["part"] == "off" and hidden["parameters"]["body"] == 650
    assert client.call("model.authorApply", **session, operation="reset", args={})["snapshot"] == initial
    page.write_bytes(entry + b" ")
    assert apply(options={"outfit": "b"}) == {"stale": True}


def check_display_files(client, root):
    game = root / "game"
    game.mkdir()
    exe = game / "Endfield.exe"
    exe.touch()
    client.call("config.patch", key="app.GameExecutablePath", value=str(exe))
    opt = game / "OptiScaler.ini"
    original = b"\xef\xbb\xbf[Menu]\r\nShortcutKey = 0x7b ; menu\r\n[Other]\r\nShortcutKey=0x20\r\n"
    opt.write_bytes(original)
    (game / "OptiScaler.dll").touch()
    (game / "dxgi.dll").write_bytes(b"unrelated")
    args = dict(directory=str(game), component="OptiScaler")
    state = client.call("display.files")
    assert state["optiScaler"]["settings"] == {"Menu.ShortcutKey": "0x7b"}
    assert [dll["name"] for dll in state["optiScaler"]["files"]] == ["OptiScaler.dll"]
    client.call("display.setOptions", **args, changes=[dict(key="Menu.ShortcutKey", value="0x2D", previous="0x7b")])
    assert opt.read_bytes() == original.replace(b"0x7b", b"0x2D")
    client.call("display.setOptions", **args, changes=[dict(key="Plugins.LoadReshade", value="true")])
    assert opt.read_bytes().endswith(b"[Plugins]\r\nLoadReshade=true\r\n")
    for before, after in [("OptiScaler.dll", "OptiScaler.dll.bak"), ("OptiScaler.dll.bak", "OptiScaler.dll")]:
        state = client.call("display.rename", **args, **{"from": before, "to": after})
        assert state["optiScaler"]["files"][0]["name"] == after and not (game / before).exists()
    try:
        client.call("display.rename", **args, **{"from": "OptiScaler.dll", "to": "dxgi.dll"})
    except AssertionError as error:
        assert "目标文件名已被占用" in str(error)
    else:
        raise AssertionError("Overwrote another component")
    assert (game / "dxgi.dll").read_bytes() == b"unrelated"
    ini = game / "ReShade.ini"
    ini.write_bytes(b"[GENERAL]\nPerformanceMode=0\n; preserve\n")
    client.call("display.setOptions", directory=str(game), component="ReShade",
                changes=[dict(key="GENERAL.PerformanceMode", previous="0", value="1")])
    assert ini.read_bytes() == b"[GENERAL]\nPerformanceMode=1\n; preserve\n"


def check_game_preview(client, install, root, profile):
    # The GLB has one triangle and an embedded two-key translation track.
    game = root / "game"
    target = "chr_0000_fixture"
    body = struct.pack("<17f", 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0)
    meta = json.dumps({
        "asset": {"version": "2.0"}, "nodes": [{"name": "mesh0", "mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 2}}]}],
        "buffers": [{"byteLength": len(body)}],
        "bufferViews": [{"buffer": 0, "byteLength": 8}, {"buffer": 0, "byteOffset": 8, "byteLength": 24},
                        {"buffer": 0, "byteOffset": 32, "byteLength": 36}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0], "max": [1]},
                      {"bufferView": 1, "componentType": 5126, "count": 2, "type": "VEC3"},
                      {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0,0,0], "max": [1,1,0]}],
        "animations": [{"samplers": [{"input": 0, "output": 1}],
                        "channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}]}],
    }).encode()
    meta += b" " * (-len(meta) % 4)
    glb = (struct.pack("<4sIIII", b"glTF", 2, 28 + len(meta) + len(body), len(meta), 0x4E4F534A) +
           meta + struct.pack("<II", len(body), 0x004E4942) + body)

    def preview():
        output = root / "preview" / "data" / uuid.uuid4().hex
        result = client.call("model.previewPackage", packageId="fixture.author", resource="",
                             outputDirectory=str(output), textureCache=str(root / "preview" / "texture-cache"),
                             gpu=json.dumps({"gameRoot": str(game), "localAssets": str(game),
                                             "gameAssets": str(game), "nativeAssets": str(game),
                                             "bc7": False, "maxTextureSize": 2048}))
        scene = json.loads((output / "scene.json").read_text(encoding="utf-8"))
        assert scene["meshes"] and result["selection"] == scene["selection"]
        assert result["parameters"] == scene["parameters"]
        assert not {"gameRoot", "localAssets", "nativeAssets"} & result.keys()
        assert not {"gameRoot", "localAssets", "nativeAssets", "gameAssets", "textureCache"} & scene.keys()
        return output, result["gameAssets"], scene

    # Neither a page-provided path nor a model in the game or package tree is a valid source.
    for base in (game, install / "models" / "assets"):
        (base / "models").mkdir(parents=True)
        (base / "models" / (target + ".glb")).write_bytes(glb)
    output, assets, _ = preview()
    assert not assets and not (output / "local-files.json").exists()

    # A broken extractor still permits the package-only scene. Populate its isolated cache for the next request.
    helper = install / "tools/BemPreview/NativePreview/BetterEndfield.NativePreview.exe"
    helper.parent.mkdir(parents=True, exist_ok=True)
    helper.touch()
    (game / "Endfield_Data").mkdir()
    output, assets, _ = preview()
    assert not assets and not (output / "local-files.json").exists()
    cache, = (profile / "NativePreview" / "Models").glob(f"windows-*-{target}")
    (cache / "models" / (target + ".glb")).write_bytes(glb)
    output, assets, scene = preview()
    assert Path(assets) == cache, assets
    mapping = json.loads((output / "local-files.json").read_text(encoding="utf-8"))
    assert mapping == {"game-0.bin": {"root": "gameAssets", "path": f"models/{target}.glb", "size": len(glb)}}
    assert scene["local"]["model"]["blob"] == "game-0.bin"
    assert not (output / "game-0.bin").exists()
    print("Installed BEM preview and isolated extracted game model mapping passed.")


def check_native_combat_record(client, directory):
    source = os.environ.get("BE_NATIVE_COMBAT_RECORD")
    if not source:
        skip("Optional native combat writer fixture not provided (BE_NATIVE_COMBAT_RECORD).")
        return
    path = directory / "combat-writer.json"
    shutil.copyfile(source, path)
    try:
        for rdps in (False, True):
            detail = client.call("combat.analyze", id=path.name, useRdps=rdps)
            assert detail["usesRdps"] is rdps and detail["hasRdpsData"]
            assert detail["totalDamage"] == 200 and detail["durationSeconds"] == 10
            assert detail["hitCount"] == 2 and detail["dps"] == 20
            completeness = detail["completeness"]
            assert completeness["queued"] == completeness["dropped"] == completeness["omittedDamage"] == 1
            assert completeness["partialDetails"] and completeness["partialTotals"]
            actors = {actor["id"]: actor for actor in detail["characters"]}
            if rdps:
                assert {key: actor["damage"] for key, actor in actors.items()} == {"chr_main": 70, "chr_assist": 30}
            else:
                assert actors["chr_main"]["damageByCategory"] == [0, 0, 100, 0, 0, 0]
        print("Native combat writer fixture passed for direct damage and rDPS.")
    finally:
        path.unlink()


def check_damage_categories(client, directory):
    # Distinct amounts expose a wrong classification even if two events swap.
    attack, skill, ultimate, combo, talent = (1 << bit for bit in (7, 8, 9, 13, 29))
    cases = [
        ("chr_test_combo_skill_ult", attack, 3), ("chr_test_attack1_ult", attack, 2),
        ("chr_test_ultimate", combo, 2), ("chr_test_talent_1", combo, 4), ("passive", attack, 4),
        ("opaque_skill", (1 << 63) | combo | ultimate, 3), ("opaque_skill", ultimate | skill, 2),
        ("opaque_skill", skill | attack, 1), ("opaque_skill", attack | talent, 0), ("other", talent, 4),
        ("chr_test_normal_skill_ult", 0, 1), ("chr_test_attack1", 0, 0), ("chr_test_plunging_attack", 0, 0),
        ("opaque_skill", 0, 4), ("unknown", 0, 5),
    ]
    expected = [0] * 6
    effects = []
    for index, (origin, mask, category) in enumerate(cases):
        expected[category] += 1 << index
        effects.append({"type": "damage", "sourceId": "chr_test", "skillId": origin,
                        "value": 1 << index, "decorateMask": mask})
    effects.append(dict(effects[0], category="other", value=1 << len(cases)))
    expected[5] += 1 << len(cases)
    path = directory / "combat-categories.json"
    path.write_text(json.dumps({"schemaVersion": 15, "battle": {"durationSeconds": 10},
                                "actions": [], "summary": {}, "effects": effects}))
    row, = client.call("combat.list")
    assert row["characters"][0]["damageByCategory"] == expected
    assert client.call("combat.analyze", id=path.name)["characters"][0]["damageByCategory"] == expected
    client.call("combat.remove", id=path.name)


def check_resource_refresh(client, observer, core, root):
    # Warm both a hit and a miss, then change resource generations in this Host.
    assert len(observer.call("actions.listPresets")) > 1
    assert len(observer.call("voice.listCharacters")["characters"]) > 2
    assert not observer.call("assets.getIcon", id="chr_test").get("pngBase64")
    manifest = json.loads((core / "manifest.json").read_bytes())
    files = {name: (core / name).read_bytes() for name in manifest["files"]}
    catalog = json.loads(files["model/character-presets.json"])
    catalog["characters"] = [dict(catalog["characters"][0], id="chr_test")]
    files["model/character-presets.json"] = json.dumps(catalog).encode()
    files["model/character-names.json"] = json.dumps({"chr_test": "测试角色"}).encode()
    files["model/character-names-en.json"] = json.dumps({"chr_test": "Fixture"}).encode()
    files["icons/avatars/chr_test.png"] = icon = b"fixture-icon"
    manifest.update(gameVersion="1.0.0", version="1.0.0.1", files={name: len(data) for name, data in files.items()})
    package = root / "core.zip"
    with zipfile.ZipFile(package, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("manifest.json", json.dumps(manifest))
        for name, data in files.items():
            archive.writestr(name, data)
    observer.events.clear()
    client.call("resources.import", path=str(package))
    assert observer.call("resources.getStatus")["coreVersion"] == manifest["version"]
    assert any(event["method"] == "event.resourcesChanged" for event in observer.events)
    preset, = observer.call("actions.listPresets")
    assert preset["id"] == "chr_test" and preset["displayName"] == "Fixture"
    character, fallback = observer.call("voice.listCharacters")["characters"]
    assert character["id"] == "chr_test" and character["displayName"] == "Fixture" and fallback["speaker"] == "*"
    client.call("config.patch", key="app.Language", value="zh-CN")
    assert observer.call("actions.listPresets")[0]["displayName"] == "测试角色"
    assert base64.b64decode(observer.call("assets.getIcon", id="chr_test")["pngBase64"]) == icon


def check_no_injection(client):
    if client.call("game.getStatus")["running"]:
        skip("No-injection launch warnings because the game is already running.")
        return
    client.call("config.patch", key="app.LoaderMode", value="none")
    client.call("config.patch", key="mod.FreeCameraEnabled", value=True)
    # Force a later, independent validation error before any process could
    # start or any Steam launcher configuration could be written.
    client.call("config.patch", key="app.GameLaunchArguments", value="--steam-command")
    for method, expected in (("game.launch", "启动参数无效"), ("steam.launch", "invalid_launch_arguments")):
        client.events.clear()
        assert expected in client.error(method)["message"]
        assert any(event["method"] == "event.launchWarning" for event in client.events)
        assert client.call("config.get")["app"]["loaderMode"] == "none"
    client.call("config.patch", key="app.GameLaunchArguments", value="")


def check_xinput_launch_blocked(client, state):
    status = client.call("loader.sync")
    assert status["loaderMode"] == "xinput" and status["xinput"]["state"] == state
    assert status["xinput"]["canInstall"]
    if client.call("game.getStatus")["running"]:
        skip(f"{state} normal and Steam launch guards because the game is already running.")
        return
    for method in ("game.launch", "steam.launch"):
        error = client.error(method)
        assert error["code"] == -32000 and error["message"] and error.get("data") == "xinput_not_ready", error


def main():
    host = str(Path(sys.argv[1]).resolve(strict=True))
    name = os.environ.get("BE_TEST_PIPE_NAME") or f"BetterEndfield.RpcTest.{uuid.uuid4().hex}"
    with tempfile.TemporaryDirectory() as work:
        # Windows runners can expose TEMP through an 8.3 alias such as RUNNER~1.
        # Use the long path throughout the fixture, as Path.GetFullPath does in Host.
        root = Path(work).resolve(strict=True)
        profile = root / "profile"
        profile.mkdir()
        install = root / "install"
        for directory in ("runtime", "modules", "loaders", "models"):
            (install / directory).mkdir(parents=True)
        core = install / "resources/core/windows/1.0.0.0"
        (core / "voice").mkdir(parents=True)
        (core / "model").mkdir()
        (core / "combat").mkdir()
        (core / "combat/combat-dictionary.json").write_text(json.dumps({
            "skills": {"opaque": {"category": "passive", "skillIds": ["opaque_skill", "chr_test_attack1"]}}}))
        assets = Path(__file__).resolve().parents[1] / "BetterEndfieldNext.Core/Assets/model"
        for filename in ("character-presets.json", "character-names.json"):
            shutil.copy2(assets / filename, core / "model")
        (core / "voice/voice-catalog-index.json").write_text(json.dumps({
            "schemaVersion": 2, "kind": "betterendfield-voice-catalog-index",
            "catalogs": [{"characterId": "chr_test", "language": 0, "routes": [0, 1, 2],
                          "voiceSources": {"test": [2]}}]}))
        (core / "voice/custom-voices.json").write_text(json.dumps({
            "schemaVersion": 1, "kind": "betterendfield-custom-voices",
            "characters": {"chr_test": {"chr_test_mono": {"audioDialogKey": -123, "codec": 4,
                "path": "v1d0/characters/chr_test/chr_test_mono.wem"}}}}))
        (core / "manifest.json").write_text(json.dumps({
            "schemaVersion": 1, "kind": "betterendfield-resource-pack", "packageType": "core",
            "platform": "windows", "version": core.name,
            "files": {p.relative_to(core).as_posix(): p.stat().st_size for p in core.rglob("*.json")}}))
        if len(sys.argv) > 2:
            installed = Path(sys.argv[2])
            shutil.copy2(installed / "runtime" / "BetterEndfieldNext.Host.dll", install / "runtime")
            shutil.copy2(installed / "loaders" / "BetterEndfieldNext.Injector.exe", install / "loaders")
            package = next((installed / "models").glob("*.bem"))
            shutil.copy2(package, install / "models")
        else:
            # Configuration saves check for the installation layout. No application is launched.
            (install / "runtime/BetterEndfieldNext.Host.dll").touch()
            (install / "loaders/BetterEndfieldNext.Injector.exe").touch()
        env = dict(os.environ, BE_HUD_SETTINGS_ROOT=str(profile), BE_HUD_INSTALL_ROOT=str(install),
                   BE_PREVIEW_ANDROID="0", BE_PREVIEW_ADB="", BE_NATIVE_PREVIEW="")
        process = subprocess.Popen([host, "--pipe", name], env=env, creationflags=subprocess.CREATE_NO_WINDOW)
        clients = []
        try:
            hud = RpcClient(name)
            clients.append(hud)
            desktop = RpcClient(name)
            clients.append(desktop)
            assert hud.call("system.ping")["pid"] == desktop.call("system.ping")["pid"]
            assert desktop.call("system.getCapabilities")["multipleClients"]
            prefs = profile / "ui-settings.json"
            first = desktop.call("app.bootstrap")
            assert first["autoUpdateResources"] and first["loaderMode"] == "none"
            for mode in ("injector", "xinput"):
                prefs.write_text(json.dumps({"LoaderMode": mode, "OfficialLauncherHistory": None,
                                             "SteamIntegration": {"Extra": "legacy", "LibraryPath": None}}))
                desktop.call("config.patch", key="app.Theme", value="Dark")
                hud.call("config.patch", key="app.LoaderMode", value=None)
                assert desktop.call("app.bootstrap")["loaderMode"] == mode
                saved = json.loads(prefs.read_bytes())
                assert saved["LoaderMode"] == mode and saved["SteamIntegration"]["Extra"] == "legacy"
            prefs.write_text('{"AutoCheckUpdates":false}', encoding="utf-8")
            assert not desktop.call("app.bootstrap")["autoUpdateResources"]
            desktop.call("config.patch", key="app.AutoCheckUpdates", value=True)
            startup = hud.call("app.bootstrap")
            assert startup["autoCheckUpdates"] and not startup["autoUpdateResources"]
            desktop.call("config.patch", key="app.AutoUpdateResources", value=True)
            assert hud.call("app.bootstrap")["autoUpdateResources"]
            desktop.call("config.patch", key="app.Theme", value="Dark")
            assert hud.call("config.get")["app"]["theme"] == "Dark"
            assert any(event.get("method") == "event.configChanged" for event in hud.events)
            check_schemas(desktop)
            check_configuration_safety(desktop, root)
            check_desktop_settings(desktop, root)

            slot_key = "ui.OutlineActiveSlot"
            hud.call("config.patch", key=slot_key, value="1")
            desktop.call("config.patch", key=slot_key, value="2")
            for client, expected in [(hud, "1"), (desktop, "2")]:
                page = client.call("schema.getPage", moduleId="camera")
                slot = next(field["value"] for tab in page["tabs"] for section in tab["sections"]
                            for field in section["fields"] if field["key"] == slot_key)
                assert slot == expected

            combat = profile / "combat-sessions"
            combat.mkdir()
            (combat / "combat-test.json").write_text(json.dumps({
                "schemaVersion": 15, "battle": {"durationSeconds": 60, "dungeonName": "Test stage"},
                "summary": {"rdps": 20}, "actions": [],
                "squad": [{"charId": "chr_0013_aglina"}, {"charId": "chr_0004_pelica"}],
                "effects": [{"type": "damage", "sourceId": "chr_0013_aglina_7", "value": 1200,
                             "critical": True, "rdpsShares": [{"sourceId": "chr_0004_pelica",
                                                              "fraction": 0.25, "contributionType": 2}]}]
            }), encoding="utf-8")
            recovery = profile / "combat-recovery"
            recovery.mkdir()
            saved = combat / "combat-test.json"
            original = saved.read_bytes()
            saved.rename(recovery / saved.name)
            (recovery / "combat-incomplete.json.tmp").write_bytes(b"incomplete")
            assert [r["id"] for r in desktop.call("combat.list")] == [saved.name]
            assert saved.read_bytes() == original and (recovery / "combat-incomplete.json.tmp").exists()
            (recovery / saved.name).write_bytes(original + b" ")
            assert len(desktop.call("combat.list")) == 2
            collision = combat / "combat-test.recovered.json"
            assert saved.read_bytes() == original and collision.read_bytes() == original + b" "
            desktop.call("combat.remove", id=collision.name)
            assert desktop.call("combat.get", id="combat-test.json")["schemaVersion"] == 15
            for rdps in (False, True):
                row, = desktop.call("combat.list", useRdps=rdps)
                assert row["id"] == "combat-test.json" and row["usesRdps"] is rdps
                assert row["dungeonName"] == "Test stage" and row["squad"] == ["chr_0013_aglina", "chr_0004_pelica"]
                assert row["totalDamage"] == 1200 and row["dps"] == 20
                detail = desktop.call("combat.analyze", id=row["id"], useRdps=rdps)
                assert detail["durationSeconds"] == row["durationSeconds"] == 60
                assert [c["damage"] for c in row["characters"]] == ([900, 300] if rdps else [1200])
                assert row["characters"][0]["criticalHits"] == 1
                for member, full in zip(row["characters"], detail["characters"], strict=True):
                    assert all(full[key] == value for key, value in member.items())
                if rdps:
                    assert row["characters"][1]["damageByCategory"][2] == 300
            partial = combat / "combat-partial.json"
            partial.write_text(json.dumps({
                "schemaVersion": 15, "battle": {"durationSeconds": 10}, "actions": [],
                "summary": {"totalDamage": 700, "hitCount": 5, "criticalCount": 2},
                "completeness": {"dropped": 1, "omittedDamage": 3, "truncatedAttribution": 1},
                "effects": [{"type": "damage", "sourceId": "chr_0013_aglina", "value": 400, "category": "skill"},
                            {"type": "statusApply", "statusInstanceId": "test", "statusId": "buff", "time": 1},
                            {"type": "statusRefresh", "statusInstanceId": "test", "time": 3},
                            {"type": "statusRemove", "statusInstanceId": "test", "time": 5}],
            }), encoding="utf-8")
            (combat / "combat-old.json").write_text('{"schemaVersion":14}')
            (combat / "combat-corrupt.json").write_text("bad")
            first = desktop.call("combat.listPage", useRdps=True, limit=1)
            assert first["unsupported"] == first["invalid"] == 1 and first["unreadable"] == 0
            assert hud.error("combat.listPage", cursor=first["cursor"])["code"] == -32602
            next_page = desktop.call("combat.listPage", cursor=first["cursor"])
            assert next_page["cursor"] is None
            rows = first["entries"] + next_page["entries"]
            assert {item["id"] for item in rows} == {"combat-test.json", partial.name}
            detail = desktop.call("combat.analyze", id=partial.name, useRdps=True)
            assert detail["totalDamage"] == 700 and detail["hitCount"] == 5 and detail["criticalCount"] == 2
            assert detail["dps"] == 70 and not detail["usesRdps"] and not detail["hasRdpsData"]
            assert detail["characters"][0]["damageByCategory"][1] == 400
            assert detail["completeness"]["partialDetails"] and detail["completeness"]["partialTotals"]
            interval, = detail["buffIntervals"]
            assert (interval["startTime"], interval["endTime"]) == (1, 5)
            partial.write_bytes(partial.read_bytes() + b" " * (1024 * 1024))
            chunk = desktop.call("combat.readChunk", id=partial.name)
            assert chunk["nextOffset"] < chunk["length"]
            tail = desktop.call("combat.readChunk", id=partial.name, offset=chunk["nextOffset"], version=chunk["version"])
            assert base64.b64decode(chunk["chunk"]) + base64.b64decode(tail["chunk"]) == partial.read_bytes()
            assert desktop.error("combat.readChunk", id=partial.name, offset=100, version="stale")["code"] == -32602
            desktop.call("combat.remove", id=partial.name)
            desktop.call("combat.remove", id="combat-test.json")
            assert desktop.call("combat.list") == []
            check_damage_categories(desktop, combat)
            check_native_combat_record(desktop, combat)

            exported = Path(desktop.call("gacha.export")["path"])
            assert exported.is_file()
            assert desktop.call("gacha.import", path=str(exported))["totalCount"] == 0
            assert desktop.call("gacha.getRecords") == {"records": [], "pools": {}}
            # Old exports may lack pool metadata. A weapon banner must not reset limited pity.
            limited = {"poolType": "E_CharacterGachaPoolType_Special", "poolId": "special_1_0_3"}
            pulls = [
                {"poolId": "special_1_0_1", "seqId": "0", "rarity": 6,
                 "charId": "chr_0013_aglina", "charName": "Angelina"},
                {**limited, "poolId": "special_1_0_1", "seqId": "1", "rarity": 4},
                {"poolType": "weapon", "poolId": "weponbox_1_0_2", "seqId": "2", "rarity": 6,
                 "weaponName": "Weapon", "weaponId": "wpn_sword_0006"},
                {**limited, "seqId": "3", "rarity": 4, "isFree": True},
                {**limited, "seqId": "4", "rarity": 6, "charId": "chr_0013_aglina", "charName": "Angelina"},
                {**limited, "seqId": "5", "rarity": 4},
            ]
            exported.write_text(json.dumps({"records": pulls + pulls[:1]}), encoding="utf-8")
            assert desktop.call("gacha.import", path=str(exported))["totalCount"] == len(pulls)
            snapshot = desktop.call("gacha.webSnapshot")
            assert [c["id"] for c in snapshot["categories"]] == ["limited", "weapon"]
            summary = snapshot["categories"][0]
            assert summary["upCount"] == summary["offRateCount"] == 1 and summary["upAveragePaidPulls"] == 4
            latest = snapshot["pools"][0]
            assert latest["poolName"] == "轻飘飘的信使" and latest["currentPity"] == 1
            assert latest["freePulls"] == 1 and latest["freeSixStars"] == []
            star, = latest["sixStars"]
            assert star["isUp"] and star["pity"] == 2 and star["carryPity"] == 1
            schema = desktop.call("schema.getPage", moduleId="gacha")
            section = next(row for row in schema["tabs"][0]["sections"] if row["title"] == latest["poolName"])
            assert next(field["value"] for field in section["fields"] if field["label"] == "当前垫抽") == latest["currentPity"]
            assert next(field["value"] for field in section["fields"] if field["type"] == "bar") == star["pity"]
            assert all(not r.get("poolName") for r in desktop.call("gacha.getRecords")["records"])
            vmd = root / "fixture.vmd"
            vmd.write_bytes(b"Vocaloid Motion Data 0002".ljust(30, b"\0") + bytes(44))
            work = desktop.call("mmd.import", name="RPC fixture", motionPath=str(vmd),
                                extraMotionPaths=["", str(vmd), ""], extraFacePaths=["", str(vmd), ""])
            camera = desktop.call("mmd.import", name="", cameraPath=str(vmd), audioOffset=-0.125)
            assert camera["name"] == vmd.stem and camera["camera"] and not camera["motion"]
            assert desktop.call("config.get")["mod"]["freeCameraExtras"]["mmdWork"] == work["folder"]
            set_file = install / "mmd" / work["folder"] / "set.ini"
            previous = set_file.read_bytes() + b"; custom\r\nextension=keep\r\n"
            set_file.write_bytes(previous)
            assert desktop.error("mmd.setAudioOffset", folder=work["folder"], audioOffset=601)["code"] == -32602
            assert set_file.read_bytes() == previous
            desktop.call("mmd.setAudioOffset", folder=work["folder"], audioOffset=1.25)
            assert set_file.read_bytes() == previous.replace(b"audio_offset=0\r\n", b"audio_offset=1.25\r\n")
            for label in ("demo.importing", "𠀀" * 119 + "终末地"):
                added = desktop.call("mmd.import", name=label, motionPath=str(vmd))
                assert added["name"] == label[:120] and added["folder"] in {item["folder"] for item in desktop.call("mmd.list")}
                desktop.call("mmd.remove", folder=added["folder"])
            assert desktop.error("mmd.import", name="overflow", motionPath=str(vmd),
                                 extraMotionPaths=["", "", "", str(vmd)])["code"] == -32602
            works = {item["folder"]: item for item in desktop.call("mmd.list")}
            saved = works[work["folder"]]
            assert saved["audioOffset"] == 1.25 and works[camera["folder"]]["audioOffset"] == -0.125
            assert saved["extraMotions"] == ["", "motion3.vmd", ""]
            assert saved["extraFaces"] == ["", "face3.vmd", ""]
            desktop.call("mmd.remove", folder=camera["folder"])
            # A blocked write to the default selection must not destroy the work.
            kernel = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel.CreateFileW.restype = wintypes.HANDLE
            kernel.CloseHandle.argtypes = [wintypes.HANDLE]
            handle = kernel.CreateFileW(str(profile / "BetterEndfieldNext.ini"), 0x80000000, 1, None, 3, 0, None)
            assert handle != wintypes.HANDLE(-1).value
            try:
                assert desktop.error("mmd.remove", folder=work["folder"])["code"] == -32000
                assert set_file.exists() and desktop.call("mmd.list")[0]["folder"] == work["folder"]
            finally:
                kernel.CloseHandle(handle)
            desktop.call("mmd.remove", folder=work["folder"])
            assert desktop.call("mmd.list") == []
            assert desktop.call("config.get")["mod"]["freeCameraExtras"]["mmdWork"] == ""
            resources = desktop.call("resources.getStatus")
            assert resources["coreVersion"] == core.name and not resources["corePinned"]
            assert not any(key.startswith("preview") for key in resources)
            try:
                desktop.call("resources.update", packageType="preview")
            except AssertionError as error:
                assert error.args[0][1]["error"]["code"] == -32602
            else:
                raise AssertionError("The retired resource download was still accepted")
            desktop.call("resources.setPinned", packageType="core", version=core.name, pinned=True)
            assert hud.call("resources.getStatus")["corePinned"]
            assert desktop.call("resources.update")["packages"][0]["status"] == "pinned"
            assert not hud.call("resources.cancelUpdate")["cancelled"]
            desktop.call("resources.setPinned", packageType="core", version=core.name, pinned=False)
            assert not hud.call("resources.getStatus")["corePinned"]
            deployment = desktop.call("deployment.getStatus")
            for component in ("xinput", "optiScaler"):
                assert deployment[component]["state"] == "Unavailable"
            for method in ("game.getStatus", "mmd.list",
                           "model.listPackages", "omnimix.getStatus", "steam.getStatus",
                           "actions.listPresets"):
                desktop.call(method)
            collection = profile / "catalog/custom-model/collection.json"
            collection.parent.mkdir(parents=True, exist_ok=True)
            broken = b'{"favorites":["keep"],"groups":'
            collection.write_bytes(broken)
            assert not desktop.call("model.listPackages")["groups"] and collection.read_bytes() == broken
            desktop.call("model.editGroup", original="", name="After recovery", ids=[])
            assert [p.read_bytes() for p in collection.parent.glob("collection.json.*.bak")] == [broken]
            desktop.call("model.editGroup", original="After recovery", name="", ids=[])
            assert not desktop.call("model.listPackages")["groups"]
            assert len(list(collection.parent.glob("collection.json.*.bak"))) == 1
            if len(sys.argv) > 2:
                packages = desktop.call("model.listPackages")["packages"]
                assert len(packages) == 1
                desktop.call("model.setSetting", key="hotSwitch", value=True)
                assert desktop.call("model.listPackages")["settings"]["hotSwitch"]
                desktop.call("model.setPackageEnabled", id=packages[0]["id"], enabled=True)
                assert desktop.call("model.listPackages")["packages"][0]["enabled"]
                package_id = packages[0]["id"]
                package = packages[0]
                selection = ("&".join(f"{key}:{value}" for key, value in package["selectedOptions"].items())
                             if package["isComposable"] else package["selectedAppearance"])
                desktop.call("model.savePreview", packageId=package_id, selection=selection, parameters="")
                desktop.call("model.setFavorite", id=package_id, favorite=True)
                desktop.call("model.editGroup", original="", name="A", ids=[package_id])
                library = desktop.call("model.listPackages")
                assert library["packages"][0]["favorite"] and library["groups"] == [{"name":"A", "ids":[package_id]}]
                desktop.call("model.setPackagesEnabled", ids=[package_id], enabled=False, replace=[])
                assert not desktop.call("model.listPackages")["packages"][0]["enabled"]
                desktop.call("model.editGroup", original="A", name="", ids=[])
                assert not desktop.call("model.listPackages")["groups"]
                desktop.call("model.setPackagesEnabled", ids=[package_id], enabled=True, replace=[])
                desktop.call("model.disableAll")
                assert not desktop.call("model.listPackages")["packages"][0]["enabled"]

            else:
                skip("Optional installed BEM package fixture not provided.")
            check_author_panel(desktop, install)
            steam = root / "Steam"
            (steam / "steamapps").mkdir(parents=True)
            (steam / "steam.exe").touch()
            desktop.call("config.patch", key="app.SteamIntegration.SteamExecutablePath", value=str(steam / "steam.exe"))
            desktop.call("config.patch", key="app.SteamIntegration.AutoUpdateMetadata", value=False)
            metadata = root / "metadata.json"
            metadata.write_text(json.dumps({"BuildId": "12345", "InstallDirectory": "Sample",
                                            "Executable": "Game.exe", "Depots": [{"Id": "60001", "Manifest": "123"}]}))
            desktop.call("steam.importMetadata", path=str(metadata))
            status = desktop.call("steam.getStatus")
            assert status["cache"]["Metadata"]["BuildId"] == "12345"
            assert status["libraries"] == [str(steam)], (status["libraries"], str(steam))
            assert not status["autoUpdateMetadata"] and not status["updatePending"]
            assert "12345" in desktop.call("steam.previewAcf")["acf"]
            desktop.call("steam.updateAcf")
            assert not list((steam / "steamapps").iterdir())
            check_display_files(desktop, root)
            # A full desktop build has the standalone read-only preview executable.
            if (Path(host).parent / "tools/BemPreview/BetterEndfieldNext.BemPreview.exe").is_file():
                check_game_preview(desktop, install, root, profile)
            else:
                skip("Optional installed preview tool unavailable.")
            # Discover two installations without changing the active game.
            current = root / "game/Endfield.exe"
            other = steam / "steamapps/common/Arknights Endfield/Endfield.exe"
            other.parent.mkdir(parents=True)
            other.touch()
            scan = desktop.call("action.run", actionId="paths.scan")["paths"]
            assert scan["gameExecutablePath"] == str(current)
            assert str(other) in scan["discoveredGameExecutables"] and str(current) not in scan["discoveredGameExecutables"]
            assert str(other) not in desktop.call("config.get")["app"]["gameExecutableHistory"]
            desktop.call("config.patch", key="app.GameExecutablePath", value=str(other))
            desktop.call("config.patch", key="app.GameExecutablePath", value=str(other).upper())
            desktop.call("action.run", actionId="paths.removeGame", path=str(other))
            assert desktop.call("app.bootstrap")["gameExecutablePath"] == str(other).upper()
            history = desktop.call("config.get")["app"]["gameExecutableHistory"]
            assert sum(path.lower() == str(other).lower() for path in history) == 1
            desktop.call("config.patch", key="app.GameExecutablePath", value=str(current))
            desktop.call("action.run", actionId="paths.removeGame", path=str(current))
            app = desktop.call("config.get")["app"]
            assert not app["gameExecutablePath"] and str(current) not in app["gameExecutableHistory"] and current.exists()
            assert str(other) in desktop.call("paths.discover")["discoveredGameExecutables"]
            desktop.call("config.patch", key="app.GameExecutablePath", value=str(current))
            launcher = str(root / "launcher.exe")
            desktop.call("config.patch", key="app.OfficialLauncherPath", value=launcher)
            desktop.call("action.run", actionId="paths.removeLauncher", path=launcher)
            assert launcher not in desktop.call("paths.info")["officialLauncherHistory"]
            # A recognized XInput proxy owns the loading mode only in its own game directory.
            payload = install / "payloads/xinput1_4.dll"
            payload.parent.mkdir(exist_ok=True)
            payload.write_bytes(b"proxy fixture")
            (install / "loaders/BetterEndfieldNext.Launcher.exe").touch()
            receipt = profile / "steam/installed.json"
            previous = dict(status["cache"]["Metadata"], BuildId="12344")
            receipt.write_text(json.dumps({"LibraryPath": str(steam), "Metadata": previous}), encoding="utf-8")
            check_no_injection(desktop)
            desktop.call("config.patch", key="app.LoaderMode", value="injector")
            desktop.call("action.run", actionId="xinput.install")
            assert hud.call("app.bootstrap")["loaderMode"] == "xinput"
            assert desktop.call("loader.sync")["xinput"]["state"] == "Installed"
            payload.write_bytes(b"updated proxy fixture")
            check_xinput_launch_blocked(desktop, "UpdateAvailable")
            for mode in ("none", "injector"):
                try:
                    hud.call("config.patch", key="app.LoaderMode", value=mode)
                except AssertionError as exc:
                    assert "请先卸载 XInput 自启动" in str(exc)
                else:
                    raise AssertionError(f"installed XInput accepted {mode}")
            desktop.call("config.patch", key="app.GameExecutablePath", value=str(other))
            (other.parent / "xinput1_4.dll").write_bytes(b"foreign file")
            assert not desktop.call("loader.sync")["xinput"]["locksLoaderMode"]
            desktop.call("config.patch", key="app.LoaderMode", value="none")
            desktop.call("config.patch", key="app.GameExecutablePath", value=str(current))
            assert desktop.call("loader.sync")["loaderMode"] == "xinput"
            assert hud.call("config.get")["app"]["loaderMode"] == "xinput"
            desktop.call("action.run", actionId="xinput.uninstall")
            assert not desktop.call("loader.sync")["xinput"]["locksLoaderMode"]
            check_xinput_launch_blocked(desktop, "NotInstalled")
            if not desktop.call("game.getStatus")["running"]:
                offline = payload.with_suffix(".offline")
                payload.rename(offline)
                try:
                    assert desktop.call("loader.sync")["xinput"]["state"] == "Unavailable"
                    error = desktop.error("game.launch")
                    assert error["code"] == -32000 and error["message"] and error.get("data") is None
                finally:
                    offline.rename(payload)
            desktop.call("config.patch", key="app.LoaderMode", value="injector")
            assert hud.call("app.bootstrap")["loaderMode"] == "injector"
            assert desktop.call("steam.getStatus")["updatePending"]
            desktop.call("config.patch", key="app.SteamIntegration.AutoUpdateMetadata", value=True)
            desktop.call("steam.updateAcf")
            assert not desktop.call("steam.getStatus")["updatePending"]
            assert "12345" in (steam / "steamapps/appmanifest_4732690.acf").read_text()
            assert not (profile / "steam/launch-options.json").exists()
            (profile / "steam/metadata.json").write_text('{"Metadata":{"AppId":"wrong"}}')
            (steam / "steamapps/libraryfolders.vdf").write_text('"libraryfolders" {')
            failed_status = desktop.call("steam.getStatus")
            assert failed_status["invalidCache"] and not failed_status["invalidReceipt"]
            assert failed_status["incompleteLibraries"] and failed_status["libraries"] == [str(steam)]
            assert "12345" in desktop.call("steam.previewAcf")["acf"]
            (profile / "steam/metadata.json").unlink()
            assert "12345" in desktop.call("steam.previewAcf")["acf"]
            check_resource_refresh(desktop, hud, core, root)
            hud.pipe.close()
            reconnected = RpcClient(name)
            clients.append(reconnected)
            assert reconnected.call("system.ping")["pid"] == desktop.call("system.ping")["pid"]
            assert reconnected.call("actions.listPresets")[0]["id"] == "chr_test"
            assert desktop.call("system.ping")["pong"]
            assert desktop.call("system.shutdown")["ok"]
            assert process.wait(timeout=8) == 0
            print(f"Shared Host RPC passed, skipped groups={len(skipped)}. Two concurrent clients, config events and slot isolation, combat and gacha storage, BEM author panels, Steam metadata, display files, runtime paths, XInput mode locking and desktop queries passed.")
        finally:
            for client in clients:
                client.pipe.close()
            if process.poll() is None:
                process.kill()
                process.wait()


if __name__ == "__main__":
    main()
