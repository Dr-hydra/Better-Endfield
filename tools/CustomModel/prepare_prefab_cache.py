"""Compile BEM selections into private Prefabs from an extracted character snapshot."""
import argparse
from importlib.metadata import version
import json
from pathlib import Path
import re
import subprocess
import stat
import sys
import tempfile
from time import perf_counter
import uuid
import zipfile

import bem_projects
import bem_v1 as bem
import bem_v2


def stamp(path):
    stat = path.stat()
    return [stat.st_size, stat.st_mtime_ns]


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def reference_sources(args, manifest):
    # Sources are local snapshot IDs, never paths or commands from a package.
    platform = getattr(args, "platform", "windows-x64")
    sources, profiles = {}, []
    configured = {}
    for option in getattr(args, "reference", []):
        key, path = option.split("=", 1)
        configured[bem.identity(key)] = Path(path).resolve()
    for spec in manifest.get("prefab_plan", {}).get("resources", []):
        if spec.get("kind") not in ("native-cloth", "native-material"):
            continue
        if not bem_v2.matches_platform(spec, platform):
            continue
        try:
            key = bem.identity(spec["source"])
        except (ValueError, TypeError, KeyError):
            continue
        root = configured.get(key, args.source.parent / key)
        if key not in configured and root.resolve().parent != args.source.parent.resolve():
            continue
        sources[key] = root
        profiles.append(spec)
    return sources, profiles


def signature(args, appearance):
    meta = args.source / "extraction.json"
    snapshot = read(meta) if meta.is_file() else {}
    files = {p.relative_to(args.source).as_posix(): stamp(p) for p in sorted(args.source.rglob("*.ab"))}
    bem.require(files, "No character bundles in source snapshot")
    here = Path(__file__).parent
    tools = [Path(__file__), *sorted((here/"prefab_lab").glob("*.py")), *sorted(here.glob("bem_v1*.py")),
             here/"parse_native_models.py", here/"bem_tool.py", here/"bem_v2.py", here/"bem_projects.py",
             here/"bem_assets.py", args.reader, args.reader.with_name("AnimeStudio.dll")]
    if args.reader.suffix.lower() == ".exe":
        tools.append(args.reader.with_suffix(".dll"))
    if getattr(args, "compact", False):
        tools.append(args.wrapper)
        if args.wrapper.suffix.lower() == ".exe" and args.wrapper.with_suffix(".dll").is_file():
            tools.append(args.wrapper.with_suffix(".dll"))
    plan = getattr(args, "cloth_plan", None)
    references = {name: dict(source=str(root), files={p.relative_to(root).as_posix(): stamp(p)
                  for p in sorted(root.rglob("*.ab"))}) for name, root in getattr(args, "reference_roots", {}).items()}
    return dict(schema=2, compact=getattr(args, "compact", False), references=references,
                output_platform=getattr(args, "platform", "windows-x64"), platform=snapshot.get("platform", "Windows"), appearance=appearance,
                cloth_plan=read(plan) if plan else None,
                options=args.option, probe=args.chain,
                source=str(args.source), package=str(args.package), package_stamp=stamp(args.package),
                manifest=snapshot.get("manifest_version"), revision=snapshot.get("perforce_cl"),
                snapshot_stamp=stamp(meta) if meta.is_file() else None, hotfix=snapshot.get("hotfix"),
                libraries={lib: version(lib) for lib in ("UnityPy", "lz4", "numpy")},
                compiler={p.name: stamp(p) for p in tools}, dependencies=files)


def reader(args, output, mode, directory, warnings=None):
    command = [str(args.reader)]
    if args.reader.suffix.lower() == ".dll":
        command.insert(0, "dotnet")
    subprocess.run([*command, str(args.source), str(output), mode, str(directory)],
                   stdout=sys.stderr, check=True)
    # System.Text.Json emits Float32 negative zero as -0. Python's default
    # integer parser loses that sign before the exact TRS / bind-pose check.
    raw = json.loads(output.read_text(encoding="utf-8-sig"),
                     parse_int=lambda text: -0.0 if text == "-0" else int(text))
    # A newly built AnimeStudio reader creates its own empty settings file on first run.
    errors = [e for e in raw["backend_errors"] if e != "[UnityCN] Failed to read CNKeys.json file, creating a new one."]
    if errors:
        # A snapshot can contain an unreadable shared bundle unrelated to
        # this model. Compact delivery checks each requested root separately.
        if warnings is None or not raw.get("objects"):
            raise ValueError(f"Reader warnings: {errors[:2]}")
        warnings.append(dict(stage=mode, count=len(errors),
                             messages=[e.partition("\n")[0].strip()[:300] for e in errors[:3]]))
        print(f"{mode}: {len(errors)} reader warning(s), checking individual resources", file=sys.stderr)
    return raw


def selection(manifest, payloads, minor, appearance, options, *, bake_options=True):
    if manifest.get("schema") == 2 and not bem_v2.model_present(manifest):
        return []
    if not minor:
        return next(a["components"] for a in manifest["appearances"] if a["id"] == appearance)
    import bem_v11
    plan = bem_v11.selection_plan(manifest, dict(opt.split("=", 1) for opt in options), minor=minor)
    # Full archives and meshes that cannot be shortened need the selected pose.
    # A light upload replaces the entire stream from the original BEM, never
    # adds a second displacement on top of these coordinates.
    if bake_options and any("when" in c for c in manifest.get("mesh_deformations", [])):
        import bem_v13
        _, channels = bem_v13.selected_deformations(manifest, plan)
        samples = {}
        for channel, frames in channels:
            if "when" in channel:
                samples.setdefault(channel["mesh"], []).append(frames)
        for mid, frames in samples.items():
            mesh = manifest["meshes"][mid]
            stream = bem_v13.position_attribute(mesh)[3]
            payloads.append(bem_v13.morph_positions(mesh, payloads, frames))
            mesh["streams"][stream]["payload"] = len(payloads) - 1
    # Compile only the selected draw ranges, not every combination of the author's options.
    for op in plan["components"]:
        if op["operation"] != "replace":
            continue
        mesh = manifest["meshes"][op["mesh"]]
        combined = b"".join(payloads[draw["indices"]] for draw in op["draws"])
        mesh.update(draws=op["draws"], indices=len(payloads), index_count=op["index_count"])
        payloads.append(combined)
    return plan["components"]


def selection_key(manifest, appearance, options):
    if manifest.get("appearances"):
        return appearance
    values = dict(item.split("=", 1) for item in options)
    return "&".join(group["id"] + ":" + values.get(group["id"], group["default"])
                    for group in manifest.get("option_groups", []))


def assembly_manifest(manifest, platform, source_version=None):
    result = bem_projects.prefab_manifest(manifest, source_version)
    if manifest["schema"] == 1 and platform == "android-arm64":
        # Match the mobile registry for explicit 1.x targets with no Android
        # variant. The private structure still comes from an Android snapshot.
        target = manifest["target"]
        roots = target.get("resources", [])
        if roots and not any(platform in r["platforms"] for r in roots):
            result["target"] = dict(target, resources=[
                dict(r, platforms=[*r["platforms"], platform]) for r in roots])
    return result


def resources(manifest, platform):
    target = manifest["target"]
    if "resources" in target:
        for resource in target["resources"]:
            if platform in resource["platforms"]:
                yield resource["id"], resource["name"]
    else:
        for name in ("world_resource", "ui_resource"):
            if target.get(name):
                yield name, target[name]


def static_morph_meshes(manifest):
    # Light archives keep static vertex buffers intact. Live prefab binding
    # owns their slider updates, including initially neutral channels.
    return {c["mesh"] for c in manifest.get("mesh_deformations", [])
            if "parameter" in c and manifest["meshes"][c["mesh"]].get("renderer_kind") == "static"
            and any(f.get("count") for f in c["frames"])}


def build(args, appearance, work):
    from bem_tool import check_geometry
    from parse_native_models import parse
    from prefab_lab.archive import Inputs
    from prefab_lab.assemble import Assembly
    from prefab_lab.physics import add_chain, attach_groups
    from prefab_lab.plan import compile_entries
    from prefab_lab.skeleton import source_transforms
    from prefab_lab.verify import verify_bytes, verify_graph

    times = {}
    start = perf_counter()
    manifest, payloads, version = bem_projects.read_model(args.package)
    minor = bem.geometry_minor(manifest, version[1])
    compact, verify = getattr(args, "compact", False), getattr(args, "verify", False)
    platform = getattr(args, "platform", "windows-x64")
    if verify or not compact:
        check_geometry(manifest, payloads, minor or None)
    # Keep the package's actual model version, byte offsets and selection rules.
    # A compact cache only needs the 2.0 assembly view, never a repacked BEM.
    if compact:
        manifest = assembly_manifest(manifest, platform, version)
    mobile = platform == "android-arm64"
    selected = selection(manifest, payloads, minor, appearance, args.option, bake_options=not mobile)
    live_meshes = static_morph_meshes(manifest) if compact and not mobile else set()
    look = selection_key(manifest, appearance, args.option)
    if compact:
        from prefab_lab.compact import CompactAssets
        from prefab_lab.delivery import make_index, seal
        assets = CompactAssets(args.package, manifest, payloads, selected, look)
    times["bem"] = round((perf_counter()-start)*1000)
    target = manifest["target"]
    cloth_plan = read(args.cloth_plan) if getattr(args, "cloth_plan", None) else {}
    bem.require(cloth_plan.get("package_id", manifest["package_id"]) == manifest["package_id"],
                "This external physics plan belongs to another model")
    output = work / "overlay"
    output.mkdir()
    reports, root_issues = [], []
    reader_warnings = [] if compact and not verify else None
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        tmp = Path(tmp)
        start = perf_counter()
        source = reader(args, tmp/"original.json", "--prefab-inputs", tmp/"members", reader_warnings)
        before = parse(source)
        transforms = source_transforms(source) if target.get("skeletons") or not selected or mobile else {}
        inputs = Inputs(tmp/"members")
        from prefab_lab.profiles import resolve
        available = {}

        def load_reference(name):
            from copy import copy
            ref = copy(args)
            ref.source = args.reference_roots[name]
            if ref.source == args.source:
                return inputs
            if name not in available:
                bem.require(ref.source.is_dir(), "Missing source snapshot " + name)
                path = tmp / ("ref-" + str(len(available)))
                path.mkdir(exist_ok=True)
                try:
                    reader(ref, path/"raw.json", "--prefab-inputs", path/"members", reader_warnings)
                except subprocess.CalledProcessError as exc:
                    raise ValueError("Could not read source " + name) from exc
                available[name] = Inputs(path/"members")
            return available[name]

        profiles, profile_issues = resolve(manifest["package_id"], args.profile_specs, load_reference, platform)
        available.clear()
        times["read"] = round((perf_counter()-start)*1000)

        def prepare_root(role, resource, staging):
            # Never publish partial bytes from one root as part of another.
            start = perf_counter()
            entries = bem_v2.select_entries(manifest, resource, platform)
            # Paired character targets may supply only the World or only the
            # UI skeleton in 2.0. Never use one root's bind space on the other.
            rig = target.get("skeletons", {})
            geometry = selected
            if ("resources" not in target and manifest["schema"] == 2 and rig
                    and role not in rig and resource not in rig):
                geometry = []
            if "resources" in target:
                geometry = [op for op in geometry if target["components"][op["target"]].get("resource") == role]
            if any(op.get("mesh") in live_meshes for op in geometry):
                raise ValueError("Static mesh position sliders use runtime prefab binding")
            planned = any(e.get(k) for e in entries for k in ("nodes", "cloth", "operations"))
            if not geometry and not planned:
                return
            # Android has no native World LOD0. Keep its entire renderer and
            # material graph and let the normal mobile upload bind the BEM on
            # the high-detail World group. Only structural edits go in the CAB.
            structural = resource in rig or role in rig or planned
            # A legacy geometry-only package can use a private copy of the
            # native mobile template without adding any serialized nodes.
            if mobile and not structural and version[0] >= 2:
                return
            source_manifest = manifest if geometry and not mobile else dict(manifest, target=dict(target, components=[]))
            assembly = Assembly(inputs, before, resource, source_manifest, payloads, transforms)
            bem.require(int(assembly.prefab.file.target_platform) == (13 if mobile else 19),
                        f"Source snapshot does not match {platform}")
            assembly.apply([] if mobile else geometry)
            # Do not shadow live legacy matching with an unchanged copy from
            # a stale snapshot. A single useful change still gets published.
            if (version[0] == 1 and not mobile and not structural and not args.chain and not cloth_plan
                    and assembly.skipped and any(c["operation"] != "keep" or c.get("material_overrides") for c in geometry)
                    and not any(c["operation"] != "keep" or c.get("slots") for c in assembly.operations)):
                raise ValueError(assembly.skipped[0]["reason"])
            plan, groups = compile_entries(assembly, entries, platform, profiles)
            groups.extend(cloth_plan.get("resources", {}).get(resource, []))
            # Mobile templates keep their own renderers. The selected BEM skin
            # is still available for offline cloth weight diagnostics.
            runtime_geometry = (target["components"], geometry) if mobile and geometry else None
            physics = (add_chain(assembly, args.chain) if args.chain else
                       attach_groups(assembly, groups, runtime_geometry=runtime_geometry))
            prefab = assembly.prefab
            texture_ids = {}
            for (i, original), ref in assembly.textures.items():
                texture_ids.setdefault(str(i), {})[original] = f"{prefab.name}:{ref['m_PathID']}"
            drivers = sum(n["driver"]["mode"] != "identity" for n in
                          target.get("skeletons", {}).get(assembly.rig_id, {}).get("nodes", []))
            report = dict(resource=resource, member=prefab.name, plan=plan, skipped=assembly.skipped,
                                material_donors=assembly.material_donors,
                                unity=prefab.file.unity_version, created_bones=len(assembly.created), runtime_drivers=drivers,
                                textures=len(assembly.textures), materials=len(assembly.materials),
                                operations=assembly.operations, physics=physics, texture_ids=texture_ids,
                                original_objects=len(prefab.original.objects), new_objects=len(prefab.added))
            if compact:
                assets.reduce(report, prefab)
                private = seal(prefab, args.source, args.wrapper, tmp, staging, verify)
                if mobile and geometry:
                    private["bind_model"] = True
                report.update(private=private, bundle=Path(private["bundle"]).name, size=private["size"])
            else:
                path, opened = prefab.save(staging)
                verify_bytes(assembly, opened)
                report.update(bundle=path.name, size=path.stat().st_size)
                del opened
            bem_projects.publish_staged(staging/report["bundle"], output/report["bundle"], replace=False)
            reports.append(report)
            times[role] = round((perf_counter()-start)*1000)

        def issue(resource, exc):
            message = str(exc) or type(exc).__name__
            root_issues.append(dict(resource=resource, reason=message))
            print(f"Skipping {resource}: {message}", file=sys.stderr)

        for role, resource in resources(manifest, platform):
            with tempfile.TemporaryDirectory(dir=tmp) as staging:
                try:
                    prepare_root(role, resource, Path(staging))
                except (ValueError, KeyError, TypeError, IndexError, ArithmeticError,
                        StopIteration, RuntimeError, OSError, subprocess.CalledProcessError) as exc:
                    if not compact:
                        raise
                    issue(resource, exc)
        if not reports:
            raise ValueError(root_issues[0]["reason"] if root_issues else "No local prefab changes selected for this platform")
        start = perf_counter()
        if compact:
            after = reader(args, tmp/"readback.json", "--prefab-peers", output, reader_warnings)
            index = make_index(args.package, manifest, look, platform, reports, assets, after, on_error=issue)
            selected_bundles = {row["bundle"] for row in index["entries"]}
            for report in reports:
                if report["private"]["bundle"] not in selected_bundles:
                    (output/report["bundle"]).unlink()
            reports = [r for r in reports if r["private"]["bundle"] in selected_bundles]
            if not reports:
                raise ValueError(root_issues[-1]["reason"])
            write(work/"index.json", index)
            summary = dict(roots=len(reports), bytes=sum(r["size"] for r in reports),
                           bindings=sum(len(e.get("light", {}).get("textures", [])) for e in index["entries"]))
        else:
            after = reader(args, tmp/"readback.json", "--prefab-overlay", output)
            summary = verify_graph(before, after, manifest, payloads, reports)
        times["independent_readback"] = round((perf_counter()-start)*1000)
    live = {"skeleton-animation-retarget-v1", "prop-offsets-v1", "dynamic-drivers-v1",
            "body-parameters", "mesh-position-deltas", "option-morphs-v1", "material-parameter-bindings-v1", "root-offset-v1"}
    if version[0] == 1 and version[1] < 6:
        live.discard("root-offset-v1")
    return dict(schema=1, platform=platform, package_id=manifest["package_id"], name=manifest["name"], appearance=appearance,
                author_baseline=manifest.get("game_baseline"), source_manifest=(source.get("snapshot") or {}).get("manifest_version"),
                format_version=f"{version[0]}.{version[1]}", options=args.option, selection=look,
                runtime_capabilities=sorted(live.intersection(manifest["required_capabilities"])),
                resources=reports, profile_issues=profile_issues, root_issues=root_issues, reader_warnings=reader_warnings or [],
                timings_ms=times, native_summary=summary, runtime_verified=False)


def plain(path):
    """Never traverse a link or Windows reparse point when rotating a cache."""
    info = path.lstat()
    return not stat.S_ISLNK(info.st_mode) and not getattr(info, "st_file_attributes", 0) & 0x400


def current_pair(cache):
    try:
        pointer = read(cache/"current.json")
        return tuple(name if isinstance(name, str) and re.fullmatch(r"gen-[a-f0-9]{32}", name) else None
                     for name in (pointer.get("generation"), pointer.get("previous")))
    except (OSError, ValueError, AttributeError):
        return None, None


def cached(cache, key, generation=None):
    try:
        generation = generation or current_pair(cache)[0]
        if not re.fullmatch(r"gen-[a-f0-9]{32}", generation):
            return None
        directory = cache / generation
        if not plain(directory) or not plain(directory/"overlay"):
            return None
        index = read(directory/"inputs.json")
        if index != key:
            return None
        report = read(directory/"report.json")
        files = {p.name: stamp(p) for p in (directory/"overlay").glob("*.ab")}
        if (files and files == report["outputs"] and (not key.get("compact") or stamp(directory/"index.json") == report["index_stamp"])
                and all(report["outputs"][entry["bundle"]][0] == entry["size"] for entry in report["resources"])
                and {e["bundle"] for e in report["resources"]} == files.keys()):
            return directory
    except (OSError, ValueError, TypeError, KeyError, IndexError):
        pass
    return None


def retire(cache, generation, package):
    """Only rotation-managed compact files with matching stamps are disposable."""
    if not generation or generation in current_pair(cache):
        return
    here = cache / generation
    overlay = here / "overlay"
    metadata = [here / name for name in ("inputs.json", "index.json", "report.json")]
    try:
        if not re.fullmatch(r"gen-[a-f0-9]{32}", generation) or not all(
                plain(path) for path in (cache, here, overlay, *metadata)):
            return
        if here.resolve().parent != cache.resolve() or overlay.resolve().parent != here.resolve():
            return
        inputs, index, report = map(read, metadata)
        if (not report.get("rotate") or not inputs["compact"] or inputs["schema"] != 2 or
                Path(inputs["package"]) != package or index["package_id"] != report["package_id"] or
                stamp(metadata[1]) != report["index_stamp"]):
            return
        listed = {e["bundle"] for e in index["entries"]}
        paths = []
        for name, expected in report["outputs"].items():
            if not re.fullmatch(r"[a-f0-9]{24}\.ab", name) or "overlay/" + name not in listed:
                return
            path = overlay / name
            if not plain(path) or stamp(path) != expected:
                return
            paths.append(path)
        if not paths or generation in current_pair(cache) or set(paths) != set(overlay.iterdir()):
            return
        if set(here.iterdir()) != set(metadata) | {overlay}:
            return
        for path in paths:
            path.unlink()
        overlay.rmdir()
        for path in metadata:
            path.unlink()
        here.rmdir()
    except (OSError, KeyError, TypeError, ValueError):
        # An engine may still be reading the previous archive. Do not interrupt it.
        return


def publish(cache, package, directory, compact):
    previous, older = current_pair(cache)
    pointer = {"generation": directory.name}
    if compact and previous and previous != directory.name:
        pointer["previous"] = previous
    with tempfile.TemporaryDirectory(dir=cache) as stage:
        path = Path(stage)/"pointer.json"
        write(path, pointer)
        bem_projects.publish_staged(path, cache/"current.json")
    if compact and older != directory.name:
        retire(cache, older, package)


def prepare(args):
    bem.require(not args.cache.is_relative_to(args.source), "Keep caches outside the source snapshot")
    manifest, _, _ = bem_projects.read_model(args.package, decode=False)
    args.reference_roots, args.profile_specs = reference_sources(args, manifest)
    compact = getattr(args, "compact", False)
    if compact:
        bem.require(getattr(args, "wrapper", None), "--compact needs the local --wrapper executable or DLL")
    if manifest.get("appearances"):
        appearance = args.appearance or manifest["default_appearance_id"]
        bem.require(not args.option and any(a["id"] == appearance for a in manifest["appearances"]),
                    "Choose a fixed appearance for BEM 1.0")
    else:
        bem.require(not args.appearance, "Use --option for a composable BEM")
        appearance = "configured"
    bem.require(not args.chain or not manifest["target"].get("skeletons"),
                "The duplicate-chain probe uses a donor-bound mesh")
    variant = "chain" if args.chain else "cloth" if getattr(args, "cloth_plan", None) else "base"
    cache = args.cache if compact else (args.cache / ("pkg-" + bem.identity(manifest["package_id"])) /
             ("look-" + bem.identity(appearance)) / variant)
    key = signature(args, appearance)
    if not args.rebuild and not getattr(args, "verify", False):
        hit = cached(cache, key)
        if hit:
            return "hit", hit
        if compact:
            previous = current_pair(cache)[1]
            hit = previous and cached(cache, key, previous)
            if hit:
                publish(cache, args.package, hit, True)
                return "hit", hit
    cache.mkdir(parents=True, exist_ok=True)
    generation = "gen-" + uuid.uuid4().hex
    dest = cache / generation
    # An interrupted run never replaces the last independently verified generation.
    with tempfile.TemporaryDirectory(dir=cache) as stage:
        work = Path(stage) / "candidate"
        work.mkdir()
        report = build(args, appearance, work)
        bem.require(signature(args, appearance) == key, "Assembly inputs changed during preparation")
        report["outputs"] = {p.name: stamp(p) for p in (work/"overlay").glob("*.ab")}
        bem.require(report["outputs"] and len(report["outputs"]) == len(report["resources"]), "Missing prefab output")
        if compact:
            report["index_stamp"] = stamp(work/"index.json")
            report["rotate"] = True
        write(work/"inputs.json", key)
        write(work/"report.json", report)
        bem_projects.publish_staged(work, dest, replace=False)
        publish(cache, args.package, dest, compact)
    return "built", dest


def embed_mobile(args, directory):
    """Produce a local installation source with a platform-specific structure.
    Geometry, original portable plans and any author's bundles are retained.
    """
    output = args.embed.resolve()
    bem.require(args.platform == "android-arm64", "Embedding requires --platform android-arm64")
    bem.require(output != args.package and output.suffix.lower() == ".bem",
                "Choose a separate .bem output to retain the installed source")
    manifest, payloads, version = bem_projects.read_model(args.package)
    manifest = assembly_manifest(manifest, args.platform, version)
    index = read(directory / "index.json")
    entries = manifest.setdefault("prefab_plan", {"version": 1, "entries": []})["entries"]
    prepared = []
    ids = {e["id"] for e in entries}
    for row in index["entries"]:
        key = "local." + row["resource"]
        count = 0
        while key in ids:
            count += 1
            key = "local." + row["resource"] + "." + str(count)
        ids.add(key)
        bundle = dict(platform=args.platform, payload=len(payloads), asset_path=row["asset_path"],
                      asset_id=row["asset_id"], bind_model=row.get("bind_model", False))
        # An automatically generated snapshot contains no foreign subtree or
        # live-only component edits. Let the source plan run before this
        # partial structure. Leave the author's own bundle priorities alone.
        selected = bem_v2.select_entries(manifest, row["resource"], args.platform)
        if bem_v2.native_sources(manifest, selected, args.platform)["requires_game_assembly"]:
            bundle["priority"] = -1
        prepared.append(dict(id=key, target=row["resource"], platforms=[args.platform], bundle=bundle))
        path = (directory / row["bundle"]).resolve()
        bem.require(path.is_relative_to((directory/"overlay").resolve()), "Private member outside the generation")
        payloads.append(path.read_bytes())
    entries[:0] = prepared
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        candidate = Path(tmp) / "mobile.bem"
        bem.write_package(candidate, manifest, payloads)
        bem_projects.publish_staged(candidate, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="Installed BEM or single-model ZIP (1.0–1.6 or 2.0)")
    parser.add_argument("--source", required=True, type=Path, help="Directory of extracted .ab inputs")
    parser.add_argument("--reader", required=True, type=Path, help="NativeAssetReader.dll or .exe")
    parser.add_argument("--cache", type=Path, help="Cache root (default: <package>.prefab)")
    parser.add_argument("--compact", action="store_true", help="Produce a runtime delivery cache without copying the package")
    parser.add_argument("--wrapper", type=Path, help="Local native bundle wrapper (.exe or .dll)")
    parser.add_argument("--platform", choices=("windows-x64", "android-arm64"), default="windows-x64")
    parser.add_argument("--embed", type=Path,
                        help="Write a separate local BEM 2.0 with the assembled mobile structures")
    parser.add_argument("--verify", action="store_true", help="Rebuild and run full authoring and object readback checks")
    parser.add_argument("--reference", action="append", default=[], metavar="ID=SNAPSHOT",
                        help="Local native profile source (defaults to sibling of --source)")
    parser.add_argument("--appearance", help="BEM appearance ID (default: package default)")
    parser.add_argument("--option", action="append", default=[], metavar="GROUP=CHOICE")
    physics = parser.add_mutually_exclusive_group()
    physics.add_argument("--chain", help="Duplicate one donor chain on a legacy model")
    physics.add_argument("--cloth-plan", type=Path, help="Local native cloth bindings for 1.6 package bones")
    parser.add_argument("--rebuild", action="store_true")
    args = parser.parse_args()
    start = perf_counter()
    if args.platform == "android-arm64":
        args.compact = True
    suffix = ".android.prefab" if args.platform == "android-arm64" else ".prefab"
    args.cache = args.cache or Path(str(args.package) + suffix)
    if args.wrapper:
        args.wrapper = args.wrapper.resolve()
    for option in ("package", "source", "reader", "cache"):
        setattr(args, option, getattr(args, option).resolve())
    try:
        status, result = prepare(args)
        if args.embed:
            embed_mobile(args, result)
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError, ImportError, zipfile.BadZipFile) as exc:
        parser.exit(2, f"Prefab assembly failed: {exc}\n")
    print(json.dumps(dict(status=status, directory=str(result), elapsed_ms=round((perf_counter()-start)*1000, 1),
                          runtime_verified=False), ensure_ascii=False))


if __name__ == "__main__":
    main()
