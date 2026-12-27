#!/usr/bin/env python3
"""Stage the self-contained on-device BEM model extractor for the Android APK.

The extractor runs as a native process launched by the manager app: a tiny C
host embeds the Android Mono runtime (from the .NET Android workload packs)
and executes BetterEndfield.NativePreview.dll, which reads the installed game's
VFS as root and exports a glTF binary. This script collects the runtime,
managed payload, native decoders and launcher into build/native-preview-android
for the Gradle android source sets.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def newest(directory: Path, pattern: str) -> Path:
    items = sorted(directory.glob(pattern), key=lambda p: [int(x) if x.isdigit() else x for x in p.name.replace('-', '.').split('.')])
    if not items:
        raise SystemExit(f"missing {pattern} under {directory}")
    return items[-1]


def local_pack(requested_root: str | None) -> Path | None:
    # An unrelated SDK installation may have a packs/ directory but no Mono runtime.
    roots = [requested_root] if requested_root else [
        os.getenv("DOTNET_ROOT"), ROOT / "build" / "dotnet-local" / "sdk", "C:/Program Files/dotnet"
    ]
    for root in filter(None, roots):
        directory = Path(root) / "packs" / "Microsoft.NETCore.App.Runtime.Mono.android-arm64"
        if any(directory.glob("10.*")):
            return newest(directory, "10.*")
    return None


def compile_launcher(pack_native: Path, output: Path, ndk: Path) -> None:
    host = {"win32": "windows", "linux": "linux", "darwin": "darwin"}[sys.platform]
    tools = ndk / "toolchains" / "llvm" / "prebuilt" / f"{host}-x86_64" / "bin"
    clang = tools / ("clang.exe" if host == "windows" else "clang")
    source = HERE / "android" / "launcher.c"
    command = [
        str(clang), "--target=aarch64-linux-android29",
        f"-I{pack_native / 'include' / 'mono-2.0'}",
        str(source), f"-L{pack_native}", "-lmonosgen-2.0",
        "-o", str(output), "-Wl,-rpath,$ORIGIN", "-Wl,-z,max-page-size=16384",
    ]
    print(" ".join(command))
    subprocess.run(command, check=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--dotnet-root", default=None)
    parser.add_argument("--output", default=str(ROOT / "build" / "native-preview-android"))
    parser.add_argument("--extractor", type=Path, help="Use a prebuilt extractor and its adjacent dependencies")
    parser.add_argument("--dotnet", default="dotnet")
    parser.add_argument("--ndk", type=Path)
    args = parser.parse_args()

    out = Path(args.output).resolve()
    pack = local_pack(args.dotnet_root)
    if args.extractor:
        extractor = args.extractor.resolve()
        if pack is None:
            pack = Path((extractor.parent / "mono-pack.path").read_text(encoding="utf-8-sig").strip())
    else:
        # Restore all managed dependencies from source on a clean checkout.
        # A separate intermediates directory keeps Android and desktop builds independent.
        managed = out / "managed"
        build = [args.dotnet, "build", str(HERE / "NativePreview.csproj"), "-c", "Release",
                 "-p:PreviewMono=true", f"-p:BEWorkspaceBuildRoot={out / 'build'}", "-o", str(managed)]
        if pack is not None:
            build.append(f"-p:MonoPackDir={pack}")
        subprocess.run(build, check=True)
        pack = Path((managed / "mono-pack.path").read_text(encoding="utf-8-sig").strip())
        extractor = managed / "BetterEndfield.NativePreview.dll"

    mono_pack = pack / "runtimes" / "android-arm64"
    pack_native = mono_pack / "native"
    pack_lib = mono_pack / "lib" / "net10.0"
    deps = HERE / "deps"
    jni = out / "jniLibs" / "arm64-v8a"
    assets = out / "assets" / "native-preview"
    for directory in (jni, assets):
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir(parents=True)

    # 1. Native launcher and embedded runtime libraries.
    ndk = args.ndk or newest(ROOT / "tools" / "android-toolchain" / "sdk" / "ndk", "*")
    compile_launcher(pack_native, jni / "libbenativepreview.so", ndk)
    shutil.copy2(deps / "AnimeStudio-LICENSE.txt", assets)
    for notice in ("LICENSE.TXT", "THIRD-PARTY-NOTICES.TXT"):
        shutil.copy2(pack / notice, assets / f"Mono-{notice}")
    for pattern in ("libmonosgen-2.0.so", "libmono-component-*.so", "libSystem.*.so"):
        for source in pack_native.glob(pattern):
            shutil.copy2(source, jni / source.name)
    for name in ("libTexture2DDecoderNative.so", "libbem_acl.so"):
        shutil.copy2(deps / "android-arm64" / name, jni / name)

    # 2. Managed payload: runtime BCL, AnimeStudio backend and the extractor.
    files = {source.name: source for source in pack_lib.glob("*.dll")}
    files["System.Private.CoreLib.dll"] = pack_native / "System.Private.CoreLib.dll"
    for name in ("AnimeStudio.dll", "MessagePack.dll", "MessagePack.Annotations.dll",
                 "Microsoft.NET.StringTools.dll", "SixLabors.ImageSharp.dll", "Newtonsoft.Json.dll",
                 "K4os.Hash.xxHash.dll", "ZstdSharp.dll", "Texture2DDecoderWrapper.dll",
                 "Beyond.ManifestBinary.dll", "System.IO.Hashing.dll"):
        files[name] = extractor.parent / name
    files["BetterEndfield.NativePreview.dll"] = extractor
    archive = assets / "payload.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
        for name, source in sorted(files.items()):
            # Identical payloads should reuse the already expanded copy on device.
            bundle.writestr(zipfile.ZipInfo(name), source.read_bytes(),
                            compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()[:16]
    (assets / "payload.version").write_text(digest, encoding="utf-8")

    print(f"payload: {archive} ({archive.stat().st_size / 1048576:.1f} MiB), version {digest}")
    for file in sorted(jni.iterdir()):
        print(f"  jni {file.name}: {file.stat().st_size / 1048576:.2f} MiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
