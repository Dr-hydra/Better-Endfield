"""Build a private Windows PrefabLab catalog from explicitly selected cache generations."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"CustomModel"))
from prefab_lab.delivery import observations, stamp


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sources(game):
    files = [game / "GameAssembly.dll", game / "UnityPlayer.dll"]
    for layer in ("StreamingAssets", "Persistent"):
        root = game / "Endfield_Data" / layer / "VFS"
        # Catalog and bundle indexes for the current Windows resource layout.
        for block in ("1CDDBF1F", "7064D8E2"):
            p = root / block / (block + ".blc")
            if p.is_file():
                files.append(p)
    return [dict(path=p.relative_to(game).as_posix(), **stamp(p)) for p in files]


def read_overlay(reader, source, overlay, output, mode="--prefab-overlay"):
    subprocess.run(["dotnet", str(reader), str(source), str(output), mode, str(overlay)], check=True)
    graph = read(output)
    require(not graph["backend_errors"], "Native reader reported errors: " + str(graph["backend_errors"][:2]))
    return graph


def private_bundle(assembly, resource, tmp, light=None):
    """Give the compiled member its own archive and CAB so the original can stay loaded."""
    import UnityPy
    from prefab_lab.archive import unityfs
    member, = UnityPy.load(assembly.read_bytes()).file.files.items()
    cab, assets = member
    require(cab.lower() == resource["member"], "Original member identity differs")
    require(not any(Path(e.path).name.lower() == cab.lower() for e in assets.externals),
            "Source has self-referencing externals")
    if light:
        light.shrink(resource, assets)
    obj, = [o for o in assets.objects.values() if o.class_id == 142]
    bundle = obj.read_typetree()
    path, asset = next((k, v) for k, v in bundle["m_Container"]
                       if Path(k).name == resource["resource"] + ".prefab")
    key = next((k for k, v in bundle.get("m_HashContainer", []) if v["asset"] == asset["asset"]), 0)
    private_id = uuid.uuid4().hex
    name, new_cab = private_id[:24] + ".ab", "CAB-" + private_id
    bundle["m_Name"] = bundle["m_AssetBundleName"] = "main/" + name
    obj.save_typetree(bundle)
    output = tmp / name
    output.write_bytes(unityfs(new_cab, assets.unity_version, assets.save()))
    return output, dict(member=new_cab.lower(), asset_path=path, asset_id=key, bundle="main/" + name)


def prepare(args, folder, destination, tmp):
    from parse_native_models import Graph, parse
    report, origin = read(folder/"report.json"), read(folder/"inputs.json")
    source = Path(origin["source"])
    snapshot = read(source/"extraction.json")
    require(Path(snapshot["game"]).resolve() == args.game, "Different source installation")
    require(snapshot["manifest_version"] == origin["manifest"], "Source manifest changed")
    if report.get("runtime_capabilities"):
        print("Prefab-only test: animation and live BEM drivers will be inactive.", file=sys.stderr)
    require(read(folder.parent/"current.json")["generation"] == folder.name, "Retired generation")
    light = None
    if args.light:
        from light import LightPackage
        light = LightPackage(origin, report, destination.parent)
    packed = tmp/"packed"
    packed.mkdir()
    aliases = {}
    for resource in report["resources"]:
        name = resource["bundle"]
        require(re.fullmatch(r"[0-9a-f]{24}\.ab", name), "Unexpected bundle name")
        assembly = folder/"overlay"/name
        original = source/"Bundles"/"Windows"/"main"/name
        for item, expected in ((original, origin["dependencies"][original.relative_to(source).as_posix()]),
                               (assembly, report["outputs"][name])):
            require([item.stat().st_size, item.stat().st_mtime_ns] == expected, "Input changed: " + str(item))
        private, aliases[resource["member"]] = private_bundle(assembly, resource, tmp, light)
        require(not (destination/private.name).exists(), "Ambiguous private bundle")
        subprocess.run([str(args.wrapper), str(private), str(original), str(packed/private.name)], check=True)
        proof = read(packed/"wrap-report.json")
        require(proof["payloadByteEquality"] and proof["nativeSampleRoundtrip"] and
                Path(proof["output"]).resolve() == (packed/private.name).resolve(), "Native archive check failed")
    # Load the original CABs and private copies together, just as the game will.
    baseline = read_overlay(args.reader, source, folder/"overlay", tmp/"baseline.json")
    final = read_overlay(args.reader, source, packed, tmp/"native.json", "--prefab-peers")
    original_names = {f["name"].lower() for f in baseline["files"]}
    live_names = {f["name"].lower() for f in final["files"]}
    require(live_names == original_names | {item["member"] for item in aliases.values()}
            and len(live_names) == len(original_names)+len(aliases), "Original or private CAB missing")
    graph = Graph(final)
    db = parse(final)
    rows = {r["id"]: r for r in db["renderers"]}
    entries = []
    for r in report["resources"]:
        root, old = r["resource"], r["member"]
        alias = aliases[old]
        new = alias["member"]
        name = Path(alias["bundle"]).name
        def relocate(obj):
            return json.loads(json.dumps(obj).replace(old, new).replace("CAB-"+old[4:], "CAB-"+new[4:]))
        expected = [relocate(o) for o in baseline["objects"] if o["file"].lower()==old]
        actual = [o for o in final["objects"] if o["file"].lower()==new]
        if light:
            light.expected(r, expected)
        require(expected and expected == actual, "Private CAB readback differs from verified objects")
        item = dict(alias, resource=root, **observations(r, new, graph, rows))
        if light:
            item["light"] = dict(light.bindings(r, new, rows), **stamp(light.file))
        # Prefer a visible difference, but a mesh probe is only a diagnostic.
        probes = []
        for op in r["operations"]:
            if op["operation"] != "replace":
                continue
            before = rows.get(op["renderer"])
            after = rows.get(op["renderer"].replace(old, new))
            if not before or not after or not after["path"].startswith(root + "/"):
                continue
            a = db["meshes"].get(before.get("mesh_id"), {}).get("vertex_count")
            b = db["meshes"].get(after.get("mesh_id"), {}).get("vertex_count")
            if light:
                b = next((x["vertices"] for x in item["light"]["meshes"] if x["target"] == op["target"]), b)
            if a is not None and b is not None and before["path"] == after["path"]:
                probes.append((a != b, b, a, after["path"][len(root)+1:]))
        if probes:
            _, count, original_count, path = max(probes)
            item.update(renderer=path, vertices=count, original_vertices=original_count)
        if item["cloths"]:
            item["physics"] = item["cloths"][0]["host"]
        (packed/name).rename(destination/name)
        entries.append(dict(item, **stamp(destination/name)))
    return entries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("generations", type=Path, nargs="+")
    parser.add_argument("--light", action="store_true", help="Bind geometry and textures from one BEM per selection")
    for key in ("reader", "wrapper", "game", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    args.game = args.game.resolve()
    args.output = args.output.resolve()
    require(not args.output.is_relative_to(args.game), "Stage outside the game directory")
    # Older modules must never mistake a marker mesh for a publishable model.
    index = dict(schema=3 if args.light else 2, platform="windows-x64", game=str(args.game),
                 sources=sources(args.game), entries=[])
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as stage:
        output = Path(stage)/"PrefabLab"
        dest = output/"bundles"
        dest.mkdir(parents=True)
        for folder in args.generations:
            with tempfile.TemporaryDirectory(dir=stage) as tmp:
                index["entries"].extend(prepare(args, folder.resolve(), dest, Path(tmp)))
        require(index["sources"] == sources(args.game), "Installed game changed during preparation")
        (output/"index.json").write_text(json.dumps(index, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
        output.rename(args.output)
    print("Staged", len(index["entries"]), "native archives at", args.output)


if __name__ == "__main__":
    main()
