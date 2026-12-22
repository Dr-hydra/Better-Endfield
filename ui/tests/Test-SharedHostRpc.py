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
    for enabled in (True, False):
        client.call("model.setSetting", key="forceApply", value=enabled)
        assert client.call("model.listPackages")["settings"]["forceApply"] == enabled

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
    assert catalog.read_bytes().startswith(b"BEVCAT01")
    assert client.call("config.get")["mod"]["voiceCustomReplacementsEnabled"]
    client.call("voice.removePack", id="test")
    assert not catalog.exists() and not client.call("config.get")["mod"]["voiceCustomReplacementsEnabled"]


def main():
    host = str(Path(sys.argv[1]).resolve(strict=True))
    name = f"BetterEndfield.RpcTest.{uuid.uuid4().hex}"
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        profile = root / "profile"
        profile.mkdir()
        install = root / "install"
        for directory in ("runtime", "modules", "loaders", "models"):
            (install / directory).mkdir(parents=True)
        core = install / "resources/core/windows/1.0.0.0"
        (core / "voice").mkdir(parents=True)
        (core / "model").mkdir()
        shutil.copy2(Path(__file__).resolve().parents[1] / "BetterEndfieldNext.UI/Assets/model/character-presets.json",
                     core / "model")
        (core / "voice/voice-catalog-index.json").write_text(json.dumps({
            "schemaVersion": 2, "kind": "betterendfield-voice-catalog-index",
            "catalogs": [{"characterId": "chr_test", "language": 0, "routes": [0, 1, 2],
                          "voiceSources": {"test": [2]}}]}))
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
        env = dict(os.environ, BE_HUD_SETTINGS_ROOT=str(profile), BE_HUD_INSTALL_ROOT=str(install))
        process = subprocess.Popen([host, "--pipe", name], env=env, creationflags=subprocess.CREATE_NO_WINDOW)
        clients = []
        try:
            hud = RpcClient(name)
            clients.append(hud)
            desktop = RpcClient(name)
            clients.append(desktop)
            assert hud.call("system.ping")["pid"] == desktop.call("system.ping")["pid"]
            assert desktop.call("system.getCapabilities")["multipleClients"]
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
            (combat / "combat-test.json").write_text(
                '{"schemaVersion":15,"battle":{"durationSeconds":60},"summary":{},"actions":[],"effects":[]}',
                encoding="utf-8",
            )
            assert desktop.call("combat.list")[0]["id"] == "combat-test.json"
            assert desktop.call("combat.get", id="combat-test.json")["schemaVersion"] == 15
            assert desktop.call("combat.analyze", id="combat-test.json")["durationSeconds"] == 60
            desktop.call("combat.remove", id="combat-test.json")
            assert desktop.call("combat.list") == []

            exported = Path(desktop.call("gacha.export")["path"])
            assert exported.is_file()
            assert desktop.call("gacha.import", path=str(exported))["totalCount"] == 0
            assert desktop.call("gacha.getRecords") == {"records": [], "pools": {}}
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
            deployment = desktop.call("deployment.getStatus")
            for component in ("xinput", "optiScaler"):
                assert deployment[component]["state"] == "Unavailable"
            for method in ("game.getStatus", "mmd.list",
                           "model.listPackages", "resources.getStatus", "omnimix.getStatus", "steam.getStatus",
                           "actions.listPresets"):
                desktop.call(method)
            if len(sys.argv) > 2:
                packages = desktop.call("model.listPackages")["packages"]
                assert len(packages) == 1
                desktop.call("model.setSetting", key="hotSwitch", value=True)
                assert desktop.call("model.listPackages")["settings"]["hotSwitch"]
                desktop.call("model.setPackageEnabled", id=packages[0]["id"], enabled=True)
                assert desktop.call("model.listPackages")["packages"][0]["enabled"]
                desktop.call("model.disableAll")
                assert not desktop.call("model.listPackages")["packages"][0]["enabled"]

            hud.pipe.close()
            assert desktop.call("system.ping")["pong"]
            desktop.call("system.shutdown")
            assert process.wait(timeout=8) == 0
            print("Two concurrent clients, config events and slot isolation, combat and gacha storage, and desktop queries passed.")
        finally:
            for client in clients:
                client.pipe.close()
            if process.poll() is None:
                process.kill()
                process.wait()


if __name__ == "__main__":
    main()
