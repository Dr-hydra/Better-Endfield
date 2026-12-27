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


def find_dotnet_root(explicit: str | None) -> Path:
    candidates = []
    if explicit:
        candidates.append(Path(explicit))
    for env in ("DOTNET_ROOT",):
        import os
        if os.environ.get(env):
            candidates.append(Path(os.environ[env]))
    candidates += [ROOT / "build" / "dotnet-local" / "sdk", Path(r"C:/Program Files/dotnet")]
    for candidate in candidates:
        if (candidate / "packs").is_dir():
            return candidate
    raise SystemExit("Cannot find a .NET SDK with the Android workload packs; pass --dotnet-root")


def compile_launcher(pack_native: Path, output: Path) -> None:
    ndk_root = ROOT / "tools" / "android-toolchain" / "sdk" / "ndk"
    ndks = [p for p in ndk_root.iterdir() if p.is_dir()]
    if not ndks:
        raise SystemExit("Android NDK not found")
    ndk = sorted(ndks)[-1]
    tools = ndk / "toolchains" / "llvm" / "prebuilt" / "windows-x86_64" / "bin"
    clang = tools / "clang.exe"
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
    parser.add_argument("--extractor", default=str(ROOT / "build" / "dotnet" / "NativePreview" / "AnyCPU" / "bin" / "Release" / "net10.0-windows" / "BetterEndfield.NativePreview.dll"))
    args = parser.parse_args()

    dotnet_root = find_dotnet_root(args.dotnet_root)
    packs = dotnet_root / "packs"
    mono_pack = newest(packs / "Microsoft.NETCore.App.Runtime.Mono.android-arm64", "10.*") / "runtimes" / "android-arm64"
    pack_native = mono_pack / "native"
    pack_lib = mono_pack / "lib" / "net10.0"
    anime = ROOT / "tools" / "EndfieldUnpacker" / "AnimeStudio-net10" / "bin"
    deps = HERE / "deps"
    extractor = Path(args.extractor)
    if not extractor.is_file():
        raise SystemExit(f"extractor not built: {extractor} (run dotnet build tools/CustomModel/NativePreview/NativePreview.csproj -c Release)")

    out = Path(args.output).resolve()
    if out.exists():
        shutil.rmtree(out)
    jni = out / "jniLibs" / "arm64-v8a"
    assets = out / "assets" / "native-preview"
    staging = out / "payload"
    for directory in (jni, assets, staging):
        directory.mkdir(parents=True, exist_ok=True)

    # 1. Native launcher and embedded runtime libraries.
    compile_launcher(pack_native, jni / "libbenativepreview.so")
    for pattern in ("libmonosgen-2.0.so", "libmono-component-*.so", "libSystem.*.so"):
        for source in pack_native.glob(pattern):
            shutil.copy2(source, jni / source.name)
    for name in ("libTexture2DDecoderNative.so", "libbem_acl.so"):
        shutil.copy2(deps / "android-arm64" / name, jni / name)

    # 2. Managed payload: runtime BCL, AnimeStudio backend and the extractor.
    for source in sorted(pack_lib.glob("*.dll")):
        shutil.copy2(source, staging / source.name)
    shutil.copy2(pack_native / "System.Private.CoreLib.dll", staging / "System.Private.CoreLib.dll")
    for name in ("AnimeStudio.dll", "AnimeStudio.Utility.dll", "AnimeStudio.PInvoke.dll",
                 "MessagePack.dll", "MessagePack.Annotations.dll", "Newtonsoft.Json.dll",
                 "K4os.Hash.xxHash.dll", "ZstdSharp.dll"):
        shutil.copy2(anime / name, staging / name)
    for name in ("Texture2DDecoderWrapper.dll", "Beyond.ManifestBinary.dll", "System.IO.Hashing.dll"):
        shutil.copy2(deps / name, staging / name)
    shutil.copy2(extractor, staging / "BetterEndfield.NativePreview.dll")

    archive = assets / "payload.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
        for file in sorted(staging.iterdir()):
            if file.is_file():
                bundle.write(file, file.name)
    shutil.rmtree(staging)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()[:16]
    (assets / "payload.version").write_text(digest, encoding="utf-8")

    print(f"payload: {archive} ({archive.stat().st_size / 1048576:.1f} MiB), version {digest}")
    for file in sorted(jni.iterdir()):
        print(f"  jni {file.name}: {file.stat().st_size / 1048576:.2f} MiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
