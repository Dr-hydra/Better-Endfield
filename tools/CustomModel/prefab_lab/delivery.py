"""Build the local delivery index for a selected BEM and a set of private bundles."""
import json
import subprocess
from pathlib import Path
import uuid

from .archive import require


def stamp(path):
    st = path.stat()
    # Windows FILETIME units. No archive hashes are needed.
    return {"size": st.st_size, "time": st.st_mtime_ns // 100 + 116444736000000000}


def observations(resource, member, graph, rows):
    """Record consumer paths of the private resources, without retaining an engine reference."""
    old, root = resource["member"], resource["resource"] + "/"
    def row(identity):
        return rows[identity.replace(old, member)]

    seen = set()
    assets = []
    textures = {identity.replace(old, member) for group in resource["texture_ids"].values()
                for identity in group.values()}
    for op in resource["operations"]:
        if op["operation"] == "hide":
            continue
        consumer = row(op["renderer"])
        if not consumer["path"].startswith(root):
            continue
        mesh = consumer["mesh_id"]
        track_mesh = op["operation"] == "replace" and mesh not in seen
        seen.add(mesh)
        slots = []
        for index, mat in enumerate(consumer["materials"]):
            if not mat.get("id", "").startswith(member + ":") or mat["id"] in seen:
                continue
            seen.add(mat["id"])
            props = []
            for texture in mat["textures"]:
                key = texture.get("id")
                if key in textures and key not in seen:
                    seen.add(key)
                    props.append(texture["property"])
            slots.append(dict(index=index, textures=props))
        if track_mesh or slots:
            assets.append(dict(renderer=consumer["path"][len(root):], mesh=track_mesh, slots=slots))

    cloths = []
    physics = resource["physics"]
    groups = [physics] if physics["status"] == "assembled" else physics.get("groups", [])
    for group in groups:
        owner = member + ":" + str(group["host"])
        if owner not in graph.transforms:
            continue
        path = graph.path(graph.transforms[owner])["path"]
        if not path.startswith(root):
            continue
        record = dict(host=path[len(root):], chains=len(group["chains"]), points=group["selected"], probes=[])
        probes = group.get("probes", [])
        if not probes and group.get("probe"):
            probes = [group["probe"]]
        if not probes and group.get("remaps"):
            probes = [max(group["remaps"], key=lambda r: r["weighted_vertices"])]
        for probe in probes:
            target = row(probe["renderer"])
            if not target["path"].startswith(root):
                continue
            observation = dict(renderer=target["path"][len(root):], bone=probe["path"],
                               slot=probe["slot"], weighted_vertices=probe["weighted_vertices"])
            bone = target["bones"][probe["slot"]]["id"]
            for index, chain in enumerate(group["chains"]):
                ids = [member + ":" + str(n) for n in chain]
                if bone not in ids:
                    continue
                first = graph.path(graph.objects[ids[0]])["path"]
                tip = graph.path(graph.objects[ids[-1]])["path"]
                if first.startswith(root) and tip.startswith(first + "/"):
                    observation.update(chain=index, anchor=first[len(root):].rpartition("/")[0],
                                       tip=tip[len(root):])
                break
            record["probes"].append(observation)
        cloths.append(record)
    return dict(assets=assets, cloths=cloths)


def seal(prefab, source, wrapper, folder, output, verify):
    """Assign a private CAB and bundle name before serialization, then package just this template."""
    old_name = Path(prefab.bundle["m_Name"]).name
    original = source / "Bundles" / "Windows" / "main" / old_name
    if not original.is_file():
        matches = [p for p in source.rglob("*.ab") if p.name == old_name]
        require(len(matches) == 1, f"Missing or ambiguous native member {old_name}")
        original = matches[0]
    require(old_name.endswith(".ab"), f"Invalid native member {old_name}")
    guid = uuid.uuid4().hex
    name, member = guid[:24] + ".ab", "CAB-" + guid
    number = next((k for k, v in prefab.bundle.get("m_HashContainer", [])
                   if v["asset"] == prefab.asset["asset"]), 0)
    prefab.bundle["m_Name"] = prefab.bundle["m_AssetBundleName"] = "main/" + name
    path, _ = prefab.save(folder, private_member=member, verify=verify)
    dest = output / name
    command = [str(wrapper), str(path), str(original), str(dest)]
    if wrapper.suffix.lower() == ".dll":
        command.insert(0, "dotnet")
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace")
    if result.returncode or not dest.is_file():
        raise ValueError(f"Cannot package {old_name}: {(result.stderr or result.stdout)[-400:]}")
    proof = output / "wrap-report.json"
    if proof.is_file():
        if verify:
            report = json.loads(proof.read_text(encoding="utf-8-sig"))
            require(report["payloadByteEquality"] and report["nativeSampleRoundtrip"], "Failed native roundtrip")
        proof.unlink()
    return dict(member=member.lower(), asset_id=number, asset_path=prefab.asset_path,
                bundle="overlay/" + name, **stamp(dest))


def make_index(package, manifest, look, platform, reports, assets, readback, on_error=None):
    from parse_native_models import Graph, parse
    graph = Graph(readback)
    rows = {r["id"]: r for r in parse(readback)["renderers"]}
    # A failed peer must not look like a successful no-geometry bundle when
    # the reader was able to inspect the other roots in the same snapshot.
    loaded = {row["id"].partition(":")[0] for row in graph.objects.values() if row["type"] == "GameObject"}
    entries = []
    for report in reports:
        try:
            alias = report["private"]
            member = alias["member"]
            if readback.get("backend_errors"):
                require(member in loaded, "Reader could not open this private prefab")
            entry = dict(alias, resource=report["resource"],
                         **observations(report, member, graph, rows))
            light = assets.bindings(report, member, rows)
            if light["meshes"] or light["textures"] or light["receivers"]:
                entry["light"] = {key: light[key] for key in ("meshes", "textures", "receivers")}
        except (ValueError, KeyError, TypeError, IndexError) as exc:
            if on_error is None:
                raise
            on_error(report["resource"], exc)
            continue
        entries.append(entry)
    return dict(schema=1, platform=platform, package_id=manifest["package_id"],
                selection=look, entries=entries, **stamp(package))
