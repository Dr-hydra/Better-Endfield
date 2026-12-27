"""Check the preview runtime as shipped, including nested archives, without any game files."""
from io import BytesIO
from pathlib import Path
import subprocess
import sys
from zipfile import ZipFile


MANAGED = (
    "BetterEndfield.NativePreview.dll", "AnimeStudio.dll", "Beyond.ManifestBinary.dll",
    "System.IO.Hashing.dll", "Texture2DDecoderWrapper.dll", "MessagePack.dll",
    "MessagePack.Annotations.dll", "Microsoft.NET.StringTools.dll", "Newtonsoft.Json.dll",
    "K4os.Hash.xxHash.dll", "ZstdSharp.dll", "SixLabors.ImageSharp.dll",
)
DESKTOP = MANAGED + (
    "BetterEndfield.NativePreview.exe", "BetterEndfield.NativePreview.runtimeconfig.json",
    "BetterEndfield.NativePreview.deps.json", "Texture2DDecoderNative.dll", "bem_acl.exe",
    "AnimeStudio-LICENSE.txt",
)
VIEWER = ("index.html", "preview.js", "game.js", "rig.js", "gltf.js", "motion.js", "skinning.js", "renderer.js")


def require(archive: ZipFile, prefix: str, names: tuple[str, ...]) -> None:
    for name in names:
        if archive.getinfo(prefix + name).file_size == 0:
            raise SystemExit(f"Empty preview file: {prefix}{name}")


def verify(path: Path) -> None:
    if path.is_dir():
        for name in DESKTOP:
            if not (path / name).stat().st_size:
                raise SystemExit(f"Empty preview file: {name}")
        subprocess.run([path.resolve() / "BetterEndfield.NativePreview.exe", "--help"], check=True, timeout=30)
        return
    with ZipFile(path) as archive:
        if path.suffix == ".apk":
            require(archive, "lib/arm64-v8a/", (
                "libbetterendfieldnext_installer.so", "libbenativepreview.so", "libmonosgen-2.0.so",
                "libSystem.Native.so", "libSystem.IO.Compression.Native.so", "libbem_acl.so",
                "libTexture2DDecoderNative.so",
            ))
            require(archive, "assets/bem-preview/", VIEWER)
            require(archive, "assets/native-preview/", ("payload.version", "AnimeStudio-LICENSE.txt"))
            with ZipFile(BytesIO(archive.read("assets/native-preview/payload.zip"))) as payload:
                require(payload, "", MANAGED + ("System.Private.CoreLib.dll", "System.Text.Json.dll"))
        else:
            require(archive, "BEM-Tools/BemPreview/NativePreview/", DESKTOP)
            require(archive, "BEM-Tools/BemPreview/", ("preview.mjs", "preview-host.mjs"))
            require(archive, "BEM-Tools/BemPreview/viewer/", VIEWER + ("bridge.js",))


if __name__ == "__main__":
    target = Path(sys.argv[1])
    verify(target)
    print("Preview runtime verified:", target)
