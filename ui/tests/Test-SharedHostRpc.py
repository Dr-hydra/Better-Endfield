import json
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
            if message.get("id") == self.request_id:
                assert "error" not in message, (method, message)
                return message["result"]
            self.events.append(message)


def check_desktop_settings(client, root):
    preset = client.call("actions.listPresets")[-1]
    action = preset["actions"][-1]
    client.call("actions.selectPreset", characterId=preset["id"], actionId=action["id"],
                enableReplacement=True, resetLoop=True)
    client.call("config.patch", key="mod.MusicDiagnostics", value=False)
    client.call("config.patch", key="mod.HideUidEnabled", value=True)
    client.call("config.patch", key="display.Backend", value="Fsr31")
    snapshot = client.call("config.get")
    assert snapshot["displayBackendName"] == "Fsr31"
    mod = snapshot["mod"]
    assert mod["modelReplacementEnabled"] and not mod["musicDiagnostics"]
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
    settings = client.call("model.listPackages")["settings"]
    assert "autoStack" not in settings
    assert not settings["compatibilityMode"]
    for enabled in (True, False):
        client.call("model.setSetting", key="compatibilityMode", value=enabled)
        settings = client.call("model.listPackages")["settings"]
        assert settings["compatibilityMode"] == enabled
    assert settings["probeLevel"] == 0 and settings["probeHotkey"] == "CTRL+SHIFT+F9"
    assert not settings["splitUpload"] and settings["fastLoading"]
    client.call("model.setSetting", key="splitUpload", value=True)
    settings = client.call("model.listPackages")["settings"]
    assert settings["splitUpload"] and not settings["fastLoading"]
    client.call("model.setSetting", key="fastLoading", value=True)
    assert not client.call("model.listPackages")["settings"]["splitUpload"]
    client.call("model.setSetting", key="probeLevel", value=2)
    client.call("model.setSetting", key="probeHotkey", value="ctrl+shift+F10")
    probe = client.call("model.listPackages")
    assert probe["settings"]["probeLevel"] == 2 and probe["settings"]["probeHotkey"] == "CTRL+SHIFT+F10"
    assert Path(probe["probeDirectory"]) == root / "profile/catalog/custom-model/scene-probes"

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
    assert initial["info"] == dict(name=model.m["name"], author=model.m["author"], version=model.m["version"],
        targetId=model.m["target"]["character_id"], targetKind="character", formatVersion="1.3",
        platform="windows-x64", requiredCapabilities=model.m["required_capabilities"],
        hostCapabilities=dict(options=True, parameters=True, liveDrivers=False))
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


def check_prefab_selection(client, install, profile):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/CustomModel"))
    from test_bem_v1 import fixture
    from bem_v1 import write_package
    from bem_assets import encode_ui
    sys.path.pop(0)
    base = fixture()
    folder = install / "models"
    target = dict(character_id="chr_demo", world_resource="chr_demo_postmodel", ui_resource="chr_demo_uimodel")
    base.m["target"].update(target)
    base.m.update(schema=2, package_id="demo.base", name="Z")
    write_package(folder / "base.bem", base.m, base.payloads)
    for key, label in (("one", "B"), ("two", "A"), ("events", "0 - events"), ("compiled", "C")):
        entry = dict(id="extra", target="world", nodes=[dict(id=key, name=label)])
        plan = dict(version=1, entries=[entry])
        if key == "one":
            plan["scope"] = "global"
            entry["nodes"].append(dict(id="tip", parent=key, name="Tip", position=[0, -0.1, 0]))
            entry["cloth"] = [dict(id="chain", roots=[key])]
        if key == "two": entry["scope"] = "global"
        if key == "events":
            entry.pop("nodes")
            entry["events"] = dict(rules=[dict(on="enter", actions=[dict(op="active", path="Lamp", value=True)])])
        if key == "compiled":
            entry["bundle"] = dict(asset_path="assets/test.prefab", platform="windows-x64", payload=0)
        manifest = dict(schema=2, package_id="demo." + key, name=label, author="fixture", version="1",
                        target=target, prefab_plan=plan)
        payloads = [b"binary"] if key == "compiled" else []
        if key == "events":
            manifest.update(ui=0, required_capabilities=["prefab-assembly-v1"])
            page = folder / "assets" / key / "ui" / "index.html"
            page.parent.mkdir(parents=True)
            page.write_bytes(b"<title>Events</title>")
            (page.parent.parent / ".bem-owner").write_text(manifest["package_id"])
            payloads.append(encode_ui({"index.html": page.read_bytes()}))
        write_package(folder / (key + ".bem"), manifest, payloads)

    def packages():
        return {p["id"]: p for p in client.call("model.listPackages")["packages"] if p["id"].startswith("demo.")}

    active = ["demo.events", "demo.two", "demo.one", "demo.base", "demo.compiled"]
    items = packages()
    event = client.call("model.authorState", id="demo.events", stamp=items["demo.events"]["authorStamp"])["snapshot"]
    assert event["info"]["formatVersion"] == "2.0" and event["info"]["version"] == "1"
    assert event["info"]["requiredCapabilities"] == ["prefab-assembly-v1"]
    assert not event["schema"]["groups"] and event["state"]["options"] == {} and not event["state"]["availableGroups"]
    assert all("isAttachment" not in p and "stackPaused" not in p for p in items.values())
    assert all(items[p]["hasGlobalScope"] for p in active[1:3]) and not items["demo.events"]["hasGlobalScope"]
    assert all(set(items[p]["conflicts"]) == set(active) - {p} for p in active)
    try:
        client.call("model.setPackagesEnabled", ids=active[:2], enabled=True, replace=[])
    except AssertionError as error:
        assert "error" in str(error)
    else:
        raise AssertionError("Conflicting packages were enabled together")
    assert not any(p["enabled"] for p in packages().values())
    client.call("model.setPackageEnabled", id="demo.one", enabled=True)
    notice = packages()["demo.one"]["prefabNotice"]
    assert notice and client.call("model.listPackages")["notices"].count(notice) == 1
    client.call("model.setPackagesEnabled", ids=["demo.base"], enabled=True, replace=["demo.one"])
    client.call("model.setAppearance", id="demo.base", appearanceId="hidden")
    ini = profile / "catalog/custom-model/runtime.ini"
    text = ini.read_text(encoding="utf-8")
    assert "stack_order=" not in text and "auto_stack=" not in text
    # Simulate an older profile carrying simultaneous choices and a different sort order.
    before, after = text.split("[Mod.demo.one]", 1)
    old = before + "[Mod.demo.one]" + after.replace("enabled=false", "enabled=true", 1)
    old = old.replace("[CustomModel]", "[CustomModel]\nauto_stack=true\nstack_order=demo.one,demo.base")
    ini.write_text(old, encoding="utf-8")
    items = packages()
    assert items["demo.base"]["enabled"] and not items["demo.one"]["enabled"]
    assert not items["demo.base"].get("prefabNotice") and not items["demo.one"].get("prefabNotice")
    client.call("model.setPackagesEnabled", ids=["demo.events"], enabled=True, replace=["demo.base"])
    assert [k for k, p in packages().items() if p["enabled"]] == ["demo.events"]
    ini.write_text(old, encoding="utf-8")
    client.call("model.setPackageEnabled", id="demo.base", enabled=False)
    assert not any(p["enabled"] for p in packages().values())
    for current in active:
        client.call("model.setPackageEnabled", id=current, enabled=True)
        assert [k for k, p in packages().items() if p["enabled"]] == [current]
    items = packages()
    assert items["demo.base"]["selectedAppearance"] == "hidden"
    text = ini.read_text(encoding="utf-8")
    assert "stack_order=" not in text and "auto_stack=" not in text
    ini.write_text(old, encoding="utf-8")
    client.call("model.removePackage", id="demo.base")
    remaining = packages()
    assert "demo.base" not in remaining and not any(p["enabled"] for p in remaining.values())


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


def check_xinput_launch_blocked(client, state):
    status = client.call("loader.sync")
    assert status["loaderMode"] == "xinput" and status["xinput"]["state"] == state
    assert status["xinput"]["canInstall"]
    if client.call("game.getStatus")["running"]:
        print(f"Skipping {state} launch checks because the game is already running.")
        return
    for method in ("game.launch", "steam.launch"):
        try:
            client.call(method)
        except AssertionError as error:
            assert "XInput 尚未安装或需要更新" in str(error), error
        else:
            raise AssertionError(f"{method} accepted {state} XInput")


def main():
    host = str(Path(sys.argv[1]).resolve(strict=True))
    name = f"BetterEndfield.RpcTest.{uuid.uuid4().hex}"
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
            assert desktop.call("app.bootstrap")["autoUpdateResources"]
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
            desktop.call("combat.remove", id="combat-test.json")
            assert desktop.call("combat.list") == []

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
            assert all(not r.get("poolName") for r in desktop.call("gacha.getRecords")["records"])
            vmd = root / "fixture.vmd"
            vmd.write_bytes(b"Vocaloid Motion Data 0002".ljust(30, b"\0") + bytes(44))
            work = desktop.call("mmd.import", name="RPC fixture", motionPath=str(vmd),
                                extraMotionPaths=["", str(vmd), ""], extraFacePaths=["", str(vmd), ""])
            camera = desktop.call("mmd.import", name="", cameraPath=str(vmd), audioOffset=-0.125)
            assert camera["name"] == vmd.stem and camera["camera"] and not camera["motion"]
            assert desktop.call("config.get")["mod"]["freeCameraExtras"]["mmdWork"] == work["folder"]
            desktop.call("mmd.setAudioOffset", folder=work["folder"], audioOffset=1.25)
            works = {item["folder"]: item for item in desktop.call("mmd.list")}
            saved = works[work["folder"]]
            assert saved["audioOffset"] == 1.25 and works[camera["folder"]]["audioOffset"] == -0.125
            assert saved["extraMotions"] == ["", "motion3.vmd", ""]
            assert saved["extraFaces"] == ["", "face3.vmd", ""]
            desktop.call("mmd.remove", folder=camera["folder"])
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

            check_author_panel(desktop, install)
            check_prefab_selection(desktop, install, profile)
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
            desktop.call("config.patch", key="app.LoaderMode", value="injector")
            assert hud.call("app.bootstrap")["loaderMode"] == "injector"
            assert desktop.call("steam.getStatus")["updatePending"]
            desktop.call("config.patch", key="app.SteamIntegration.AutoUpdateMetadata", value=True)
            desktop.call("steam.updateAcf")
            assert not desktop.call("steam.getStatus")["updatePending"]
            assert "12345" in (steam / "steamapps/appmanifest_4732690.acf").read_text()
            assert not (profile / "steam/launch-options.json").exists()
            (profile / "steam/metadata.json").unlink()
            assert "12345" in desktop.call("steam.previewAcf")["acf"]
            hud.pipe.close()
            assert desktop.call("system.ping")["pong"]
            desktop.call("system.shutdown")
            assert process.wait(timeout=8) == 0
            print("Two concurrent clients, config events and slot isolation, combat and gacha storage, BEM author panels, Steam metadata, display files, runtime paths, XInput mode locking and desktop queries passed.")
        finally:
            for client in clients:
                client.pipe.close()
            if process.poll() is None:
                process.kill()
                process.wait()


if __name__ == "__main__":
    main()
