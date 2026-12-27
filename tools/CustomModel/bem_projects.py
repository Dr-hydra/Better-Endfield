"""Editable projects and standard ZIP distribution; no archive-provided code runs."""
import json
import os
import shutil
import stat
import tempfile
import time
import zipfile
import zstd_compat  # noqa: F401  - stdlib stand-in when the zstandard extension is absent
import zstandard
from collections import Counter
from pathlib import Path, PurePosixPath
import bem_v1 as bem
import bem_assets
import bem_v2

MAX_BUNDLE = 4 * 1024**3
MAX_PACKAGE = 2 * 1024**3


def publish_staged(source, destination, *, replace=True):
    """Keep the last good file or directory while a Windows reader closes it."""
    move = os.replace if replace else os.rename
    for delay in (0.01, 0.04, 0.1, None):
        try:
            return move(source, destination)
        except PermissionError as exc:
            if delay is None or getattr(exc, 'winerror', None) not in (5, 32, 33):
                raise
            time.sleep(delay)


def validated(path):
    from bem_tool import check_geometry
    m, payloads = bem.read_package(path)
    check_geometry(m, payloads, bem.package_minor(path) or None)
    return m, payloads


def project_manifest(source):
    """Resolve a project manifest from either project.json or the directory holding it.

    Unpacking writes a project directory, so packing is naturally handed that directory
    back; opening a directory as JSON would surface a bare permission error instead of
    anything the caller can act on.
    """
    source = Path(source)
    if source.is_dir():
        manifest = source / 'project.json'
        bem.require(manifest.is_file(), f'Project directory contains no project.json: {source}')
        return manifest
    bem.require(source.exists(), f'Project manifest does not exist: {source}')
    return source


def load_project(source):
    """Parse a resolved project manifest, naming the file when it is not JSON."""
    try:
        return bem.load_json(source)
    except ValueError as error:
        # JSONDecodeError and UnicodeDecodeError both land here; neither names the file
        # on its own, and a binary file handed in by mistake reads as a decode failure.
        raise ValueError(f'Project manifest is not readable JSON ({source}): {error}') from None


def pack_project(source, output, package=None, deformations=None, game_baseline=None, preview=None, ui=None):
    source, output = project_manifest(source), Path(output)
    project = load_project(source)
    if project['manifest'].get('schema') == 2:
        bem_v2.defaults(project['manifest'])
        project.setdefault('payload_files', [])
    root = source.parent.resolve()
    payloads, total = [], 0
    bem.require(len(project['payload_files']) <= 16384, 'Too many payload files')
    for name in project['payload_files']:
        rel = PurePosixPath(name.replace('\\', '/'))
        bem.require(not rel.is_absolute() and '..' not in rel.parts and ':' not in name, 'Payload path must stay inside project')
        path = (root / str(rel)).resolve()
        bem.require(path.is_relative_to(root) and path.is_file() and path != output.resolve(), 'Invalid payload/output path')
        size = path.stat().st_size
        total += size
        bem.require(0 < size <= bem.LIMIT and total <= MAX_PACKAGE, 'Project decoded budget exceeded')
        payloads.append(path.read_bytes())
    bem.require(output.resolve() != source.resolve(), 'Output cannot overwrite project manifest')
    def asset_path(key, override):
        if override is None and key not in project:
            return None
        path = Path(override).resolve() if override is not None else (root / project[key]).resolve()
        bem.require(override is not None or path.is_relative_to(root), 'Asset outside project')
        bem.require(not output.resolve().is_relative_to(path), 'Output cannot overwrite an asset')
        return path
    bem_assets.attach(project['manifest'], payloads, bem_assets.from_paths(
        asset_path('preview', preview), asset_path('ui', ui)))
    from bem_export import prepare_export, package_overrides
    if project['manifest'].get('schema') != 2 or bem_v2.model_present(project['manifest']):
        project['manifest'], payloads = prepare_export(project['manifest'], payloads)
    from bem_v13 import apply_author_spec, author_input_paths
    if deformations:
        bem.require(output.resolve() not in author_input_paths(deformations), 'Output cannot overwrite shape input')
    project['manifest'], payloads, deformation_report = apply_author_spec(project['manifest'], payloads, deformations)
    package_overrides(project['manifest'], package)
    # A 2.0 package without a historic baseline uses the current game resources.
    if project['manifest'].get('schema') != 2 or game_baseline is not None:
        bem.require_game_baseline(project['manifest'], game_baseline)
    from bem_tool import check_geometry
    bem.validate_manifest(project['manifest'], len(payloads))
    check_geometry(project['manifest'], payloads)
    bem.write_package(output, project['manifest'], payloads)
    saved, _ = bem.read_package(output, decode=False)
    return dict(package=saved, conversion_ready=True, size=output.stat().st_size,
                deformations=deformation_report, format_version=bem.format_version(output))


def _write_assets(assets, staging):
    project = {}
    if 'preview' in assets:
        project['preview'] = 'preview.png'
        (staging/'preview.png').write_bytes(assets['preview'])
    if 'ui' in assets:
        project['ui'] = 'ui'
        for name, data in bem_assets.decode_ui(assets['ui']).items():
            dest = staging/'ui'/name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
    return project


def extract_assets(source, output):
    """Extract only presentation resources. No mesh or texture decoding."""
    dest = Path(output)
    bem.require(not dest.exists(), 'Asset destination already exists')
    m, payloads = bem.read_package(source, assets_only=True)
    assets = {key: payloads[m[key]] for key in bem_assets.FIELDS if key in m}
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix='.bem-assets-') as tmp:
        stage = Path(tmp)/'assets'
        stage.mkdir()
        result = _write_assets(assets, stage)
        publish_staged(stage, dest, replace=False)
    return dict(assets=result)


def import_zip(source, output):
    bem.require(not Path(output).exists(), 'Destination already exists')
    package = read_zip_package(source)
    manifest = package['manifest']
    manifest.pop('format_version', None)
    from bem_tool import check_geometry
    check_geometry(manifest, package['payloads'])
    bem.write_package(output, manifest, package['payloads'])
    saved, _ = bem.read_package(output, decode=False)
    return dict(package=saved, format_version=bem.format_version(output), size=Path(output).stat().st_size)


def read_model(source, *, decode=True):
    """Read a single installed BEM or ZIP without changing its payload directory."""
    if not is_zip(source):
        manifest, payloads = bem.read_package(source, decode=decode)
        return manifest, payloads, bem.package_version(source)
    package = read_zip_package(source, decode=decode)
    manifest = package['manifest']
    if manifest.get('schema') == 2:
        version = (2, 0)
    elif 'format_version' in manifest:
        version = (1, int(str(manifest['format_version'])[2:]))
    elif 'option_groups' in manifest:
        # Old hand-authored ZIPs omit the binary header's version hint.
        import bem_v11
        version = (1, bem_v11.required_minor(manifest, bem_v11.analyze_selection_space(manifest)))
    else:
        version = (1, 0)
    return manifest, package['payloads'], version


def prefab_manifest(manifest, source_version=None):
    """Use the same 2.0 model layout for local assembly and explicit upgrades."""
    result = dict(manifest, schema=2)
    # Older binary exports could keep a ZIP-only version hint.
    result.pop('format_version', None)
    # Early 1.5 exports can contain inert placement data. Turning that
    # field on merely by changing schema would move the target twice when
    # an author also supplied the placement as a skeleton or plan edit.
    if source_version is not None and source_version < (1, 6):
        result.pop('root_offset', None)
        result.pop('visual_root_offset', None)
        if 'root-offset-v1' in result.get('required_capabilities', []):
            result['required_capabilities'] = [c for c in result['required_capabilities'] if c != 'root-offset-v1']
    result.setdefault('prefab_plan', dict(version=1, entries=[]))
    return result


def upgrade(source, output, prefab_plan=None, game_baseline=None):
    """Convert one BEM or package ZIP. The source is never rewritten in place."""
    from bem_tool import check_geometry
    source, output = Path(source), Path(output)
    bem.require(output.resolve() != source.resolve(), 'Upgrade requires a different output file')
    bem.require(output.suffix.lower() in ('.bem', '.zip'), 'Expected .bem or .zip output')
    manifest, payloads, source_version = read_model(source)
    ignored = [key for key in ('root_offset', 'visual_root_offset') if source_version < (1, 6) and key in manifest]
    manifest = prefab_manifest(manifest, source_version)
    if prefab_plan is not None:
        plan = prefab_plan
        if not isinstance(plan, dict):
            bem.require(Path(plan).resolve() != output.resolve(), 'Output cannot overwrite the Prefab plan')
            plan = bem.load_json(plan)
        bem.require(isinstance(plan, dict), 'Prefab plan must be a JSON object')
        manifest['prefab_plan'] = plan.get('prefab_plan', plan)
    if game_baseline is not None:
        bem.require_game_baseline(manifest, game_baseline)
    bem.validate_manifest(manifest, len(payloads), payload_lengths=[len(p) for p in payloads])
    check_geometry(manifest, payloads)
    if output.suffix.lower() == '.zip':
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output.parent, prefix='.bem-upgrade-') as tmp:
            binary = Path(tmp) / 'upgraded.bem'
            bem.write_package(binary, manifest, payloads)
            del payloads
            result = pack_zip(binary, output)
    else:
        bem.write_package(output, manifest, payloads)
        saved, _ = bem.read_package(output, decode=False)
        result = dict(format='BEMv2.0', package=saved, format_version='2.0',
                      conversion_ready=True, size=output.stat().st_size)
    result.update(source_format_version='%d.%d' % source_version, output=str(output))
    if ignored:
        result['inactive_legacy_fields'] = ignored
    return result


def _stage_project(manifest, payloads, staging):
    """Materialise an editable project: one payload file per index plus project.json."""
    payloads, assets = bem_assets.detach(manifest, payloads)
    project = dict(manifest=manifest)
    project.update(_write_assets(assets, staging))
    folder = staging / 'payloads'; folder.mkdir()
    names = []
    for i, raw in enumerate(payloads):
        name = f'payloads/{i:04d}.bin'
        (staging / name).write_bytes(raw); names.append(name)
    (staging / 'project.json').write_text(
        json.dumps(dict(project, payload_files=names), ensure_ascii=False, indent=2), encoding='utf-8')
    return names


def unpack(source, output):
    source, output = Path(source), Path(output)
    bem.require(not output.exists(), 'Output directory already exists; choose a new project directory')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix='.bem-unpack-') as tmp:
        staging = Path(tmp) / 'project'; staging.mkdir()
        if source.suffix.lower() == '.zip' or is_zip(source):
            if has_package_manifest(source):
                package = read_zip_package(source)
                m, payloads = package['manifest'], package['payloads']
                # format_version is a container-only hint for readers that do not see a
                # binary header; the binary form records the same thing in its header.
                declared = str(m.get('format_version', 'unknown'))
                m = {key: value for key, value in m.items() if key != 'format_version'}
                names = _stage_project(m, payloads, staging)
                result = dict(format='BEM-ZIP-PACKAGE', package=m, project='project.json',
                              payload_count=len(names), issues=[], conversion_ready=True,
                              format_version=declared)
            else:
                result = inspect_bundle(source, staging)
                bem.require(result['packages'], 'ZIP contains no valid BEM packages: ' + json.dumps(result['issues'], ensure_ascii=False))
        else:
            m, payloads = validated(source)
            names = _stage_project(m, payloads, staging)
            result = dict(format='BEM-project', package=m, project='project.json', payload_count=len(names), issues=[],
                          format_version=bem.format_version(source))
        publish_staged(staging, output)
    return dict(result, output=str(output))


def bundle(inputs, output):
    output = Path(output)
    bem.require(output.suffix.lower() == '.zip', 'Distribution filename must end in .zip')
    bem.require(0 < len(inputs) <= 256, 'Select 1..256 packages')
    output.parent.mkdir(parents=True, exist_ok=True)
    fd, temp = tempfile.mkstemp(dir=output.parent, prefix='.bem-bundle-', suffix='.zip'); os.close(fd)
    packages, ids, total = [], set(), 0
    try:
        with zipfile.ZipFile(temp, 'w', compression=zipfile.ZIP_STORED, allowZip64=True) as archive:
            for source in inputs:
                source = Path(source)
                bem.require(source.suffix.lower() == '.bem' and source.resolve() != output.resolve(), 'Bundle accepts .bem files only')
                # Validate the exact staged bytes, so later changes to source cannot
                # introduce an unchecked package into a successful output archive.
                with tempfile.TemporaryDirectory() as td:
                    staged = Path(td) / 'package.bem'
                    size = source.stat().st_size; total += size
                    bem.require(size <= MAX_PACKAGE and total <= MAX_BUNDLE, 'Bundle exceeds 4 GiB budget')
                    shutil.copyfile(source, staged)
                    m, _ = validated(staged)
                    key = m['package_id'].casefold()
                    bem.require(key not in ids, 'Duplicate package ID in bundle: ' + m['package_id']); ids.add(key)
                    name = m['package_id'] + '.bem'
                    archive.write(staged, name)
                    target = m['target']
                    target_kind = target.get('kind', 'character')
                    target_id = target['id'] if 'kind' in target else target['character_id']
                    summary = dict(entry=name, package_id=m['package_id'], name=m['name'],
                                   target_kind=target_kind, target_id=target_id)
                    if target_kind == 'character':
                        summary['character_id'] = target_id
                    packages.append(summary)
        bem.require(Path(temp).stat().st_size <= MAX_BUNDLE, 'ZIP exceeds 4 GiB budget')
        publish_staged(temp, output)
    finally:
        if os.path.exists(temp): os.unlink(temp)
    return dict(format='BEM-ZIP', packages=packages, size=output.stat().st_size, issues=[])


def inspect_bundle(source, destination=None):
    """Validate members independently, optionally stage only valid BEMs.

    Archive paths are never used as filesystem paths. Duplicate package IDs
    make all competing entries invalid; no arbitrary first/last winner.
    """
    bem.require(Path(source).stat().st_size <= MAX_BUNDLE, 'ZIP exceeds 4 GiB budget')
    issues, packages, ids, total, conflicts = [], [], {}, 0, set()
    with tempfile.TemporaryDirectory(prefix='bem-zip-') as td, zipfile.ZipFile(source) as archive:
        entries = archive.infolist()
        bem.require(len(entries) <= 8192, 'ZIP has too many entries')
        candidates = [e for e in entries if e.filename.lower().endswith('.bem') and not e.is_dir()]
        bem.require(len(candidates) <= 256, 'ZIP has more than 256 BEM entries')
        entry_names = Counter(str(PurePosixPath(e.filename.replace('\\', '/'))).casefold() for e in candidates)
        for index, entry in enumerate(candidates):
            staged = Path(td) / f'{index:04d}.bem'
            try:
                rel = PurePosixPath(entry.filename.replace('\\', '/'))
                bem.require(not rel.is_absolute() and '..' not in rel.parts and ':' not in str(rel), 'Unsafe archive member path')
                bem.require(not stat.S_ISLNK(entry.external_attr >> 16), 'Symlink member refused')
                bem.require(not entry.flag_bits & 1 and entry.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED), 'Encrypted/unsupported ZIP member')
                key = str(rel).casefold()
                bem.require(entry_names[key] == 1, 'Duplicate archive member path')
                bem.require(0 < entry.file_size <= MAX_PACKAGE, 'Package exceeds 2 GiB')
                total += entry.file_size
                bem.require(total <= MAX_BUNDLE, 'Unpacked BEM members exceed 4 GiB budget')
                written = 0
                with archive.open(entry) as src, staged.open('wb') as dst:
                    while chunk := src.read(1024*1024):
                        written += len(chunk)
                        bem.require(written <= entry.file_size, 'ZIP entry size mismatch')
                        dst.write(chunk)
                bem.require(written == entry.file_size, 'Truncated ZIP entry')
                m, _ = validated(staged)
                key = m['package_id'].casefold()
                if key in ids:
                    conflicts.add(key)
                    raise ValueError('Duplicate package ID: ' + m['package_id'])
                ids[key] = entry.filename
                file = f'{index:04d}.bem'
                packages.append(dict(entry=entry.filename, file=file, package=m, size=written))
            except (ValueError, KeyError, IndexError, TypeError, OSError, zipfile.BadZipFile, RuntimeError, zstandard.ZstdError) as exc:
                issues.append(dict(code='ZIP_MEMBER', entry=entry.filename, message=str(exc)))
        accepted = []
        for p in packages:
            if p['package']['package_id'].casefold() in conflicts:
                issues.append(dict(code='DUPLICATE_ID', entry=p['entry'], message='同 ID 的多个包全部跳过，请分别处理。'))
            else:
                if destination: shutil.copyfile(Path(td)/p['file'], Path(destination)/p['file'])
                accepted.append(p)
    return dict(format='BEM-ZIP', packages=accepted, issues=issues,
                ignored_entries=len(entries)-len(candidates), partial=bool(issues), conversion_ready=False)


def has_bem_members(path):
    with zipfile.ZipFile(path) as z:
        return any(e.filename.lower().endswith('.bem') and not e.is_dir() for e in z.infolist())


ZIP_FIXED_DATE = (1980, 1, 1, 0, 0, 0)
ZIP_MAX_ENTRIES = 8192
ZIP_MANIFEST_LIMIT = 4 * 1024**2


def _zip_member(archive, name, data, compress=zipfile.ZIP_DEFLATED):
    """Write one reproducible member: fixed timestamp and fixed file mode."""
    info = zipfile.ZipInfo(name, date_time=ZIP_FIXED_DATE)
    info.compress_type = compress
    info.external_attr = 0o600 << 16
    archive.writestr(info, data)


def _package_layout(archive):
    """Locate manifest.json in a single model package, tolerating one wrapper folder.

    Returns (prefix, manifest_entry, members) or (None, None, members).
    """
    members = {}
    for entry in archive.infolist():
        if entry.is_dir():
            continue
        rel = PurePosixPath(entry.filename.replace('\\', '/'))
        bem.require(not rel.is_absolute() and '..' not in rel.parts and ':' not in str(rel),
                    'Unsafe archive member path')
        key = str(rel)
        bem.require(key not in members, 'Duplicate archive member path')
        members[key] = entry
    if 'manifest.json' in members:
        return '', members['manifest.json'], members
    tops = sorted({PurePosixPath(name).parts[0] for name in members if len(PurePosixPath(name).parts) > 1})
    wrapped = f'{tops[0]}/manifest.json' if len(tops) == 1 else None
    if wrapped and wrapped in members:
        return f'{tops[0]}/', members[wrapped], members
    return None, None, members


def is_zip(path):
    with Path(path).open('rb') as stream:
        return stream.read(4) == b'PK\x03\x04'


def has_package_manifest(path):
    """True when the archive is a single model package rather than a collection bundle."""
    with zipfile.ZipFile(path) as archive:
        prefix, _, _ = _package_layout(archive)
        return prefix is not None


def payload_count(manifest):
    """Number of payload slots, matching how the native reader sizes its directory."""
    highest = -1

    def take(ref):
        nonlocal highest
        if isinstance(ref, int) and not isinstance(ref, bool):
            highest = max(highest, ref)

    for mesh in manifest.get('meshes') or []:
        for stream in mesh.get('streams') or []:
            if isinstance(stream, dict):
                take(stream.get('payload'))
        if isinstance(mesh, dict):
            take(mesh.get('indices'))
            for draw in mesh.get('draws') or []:
                if isinstance(draw, dict):
                    take(draw.get('indices'))
    for texture in manifest.get('textures') or []:
        if isinstance(texture, dict):
            take(texture.get('payload'))
    for channel in manifest.get('mesh_deformations') or []:
        for frame in channel.get('frames') or []:
            if isinstance(frame, dict):
                take(frame.get('payload'))
    for driver in manifest.get('drivers') or []:
        take((driver.get('sound') or {}).get('payload'))
    for skeleton in (manifest.get('target', {}).get('skeletons') or {}).values():
        poses = (skeleton.get('rest_poses') or {}) if isinstance(skeleton, dict) else {}
        take(poses.get('source_payload'))
        take(poses.get('target_payload'))
    for component in manifest.get('target', {}).get('components') or []:
        for bind_space in (component.get('bind_space') or {}).values():
            take(bind_space.get('poses'))
    for obj, key, _ in bem_v2.payload_refs(manifest.get('prefab_plan')):
        take(obj[key])
    return highest + 1


def read_zip_package(source, *, decode=True):
    """Read the single model ZIP package of format specification section 14.

    Manifest payload references are indices, so each payload lives at
    payloads/<id>.bin; the shorter spellings are accepted for hand-made archives.
    """
    with zipfile.ZipFile(source) as archive:
        entries = archive.infolist()
        bem.require(len(entries) <= ZIP_MAX_ENTRIES, 'ZIP has too many entries')
        prefix, manifest_entry, members = _package_layout(archive)
        bem.require(prefix is not None, 'ZIP package is missing manifest.json')
        # A manifest at the root wins even when stray .bem members are present, which is
        # exactly how the runtime resolves the same archive.
        bem.require(0 < manifest_entry.file_size <= ZIP_MANIFEST_LIMIT, 'Manifest exceeds 4 MiB')
        raw = archive.read(manifest_entry)
        bem.require(0 < len(raw) <= ZIP_MANIFEST_LIMIT, 'Manifest exceeds 4 MiB')
        try:
            manifest = json.loads(raw.decode('utf-8'))
        except (UnicodeDecodeError, ValueError) as exc:
            raise ValueError('Manifest is not valid JSON: ' + str(exc)) from exc
        bem.require(isinstance(manifest, dict) and 'package_id' in manifest and 'target' in manifest,
                    'ZIP manifest is not a BEM package manifest')
        bem.require(not any(k in manifest for k in bem_assets.FIELDS),
                    'ZIP assets must use preview.png and ui/ entries')
        if manifest.get('schema') == 2:
            bem.require(manifest.setdefault('format_version', '2.0') == '2.0',
                        'BEM 2.0 ZIP version/manifest mismatch')
            bem_v2.defaults(manifest)
        else:
            bem.require(str(manifest.get('format_version', '1.0')).startswith('1.'),
                        'Unsupported ZIP package version')
        payloads, lengths, total = [], [], 0
        count = payload_count(manifest)
        if manifest.get('schema') == 2:
            # Preserve numbered entries even when this build cannot interpret
            # a future extension or the last payload is not currently selected.
            import re
            slots = {}
            for key, entry in members.items():
                if not key.startswith(prefix):
                    continue
                found = re.fullmatch(r'(?:payloads/)?([0-9]+)\.bin', key[len(prefix):])
                if not found:
                    continue
                index = int(found[1])
                bem.require(index not in slots, f'Duplicate ZIP payload {index}')
                slots[index] = entry
            count = max(count, max(slots, default=-1) + 1)
        bem.require(count <= ZIP_MAX_ENTRIES, 'Too many ZIP payloads')
        for index in range(count):
            if manifest.get('schema') == 2:
                member = slots.get(index)
            else:
                member = next((members[prefix+name] for name in
                               (f'payloads/{index:04d}.bin', f'payloads/{index}.bin', f'{index}.bin')
                               if prefix+name in members), None)
            bem.require(member is not None, 'ZIP package is missing payload %d' % index)
            bem.require(0 < member.file_size <= bem.LIMIT and total + member.file_size <= MAX_PACKAGE,
                        'Invalid ZIP payload size')
            lengths.append(member.file_size)
            total += member.file_size
            if decode:
                data = archive.read(member)
                bem.require(len(data) == member.file_size, 'Truncated ZIP payload')
                payloads.append(data)
        assets = {}
        if decode and prefix + 'preview.png' in members:
            entry = members[prefix + 'preview.png']
            bem.require(entry.file_size <= bem_assets.PNG_LIMIT, 'Package preview exceeds 8 MiB')
            assets['preview'] = bem_assets.cover(archive.read(entry))
        if decode and any(name.startswith(prefix + 'ui/') for name in members):
            assets['ui'] = bem_assets.encode_ui(bem_assets.ui_members(archive, prefix + 'ui/'))
        bem.require(total + sum(map(len, assets.values())) <= MAX_PACKAGE, 'Package exceeds 2 GiB')
        bem_assets.attach(manifest, payloads, assets)
    declared = manifest.get('format_version')
    minor = None
    if isinstance(declared, str) and declared.startswith('1.'):
        try:
            minor = int(declared[2:])
        except ValueError:
            minor = None
    import bem_v16
    if minor is None and bem_v16.used(manifest):
        minor = 6
    if decode:
        lengths.extend(len(payload) for payload in payloads[count:])
    bem.validate_manifest(manifest, len(lengths), minor, payload_lengths=lengths)
    return dict(manifest=manifest, payloads=payloads, prefix=prefix, entries=len(entries))


def pack_zip(source, output, preview=None, ui=None):
    """Wrap a validated .bem into the single model ZIP package of section 14.

    Binary resource references become named ZIP members. The version hint
    preserves the binary header's semantics.
    """
    source, output = Path(source), Path(output)
    bem.require(source.suffix.lower() == '.bem', 'ZIP package input must be a .bem file')
    bem.require(output.suffix.lower() == '.zip', 'ZIP package filename must end in .zip')
    bem.require(output.resolve() != source.resolve(), 'Output cannot overwrite the input package')
    m, payloads = validated(source)
    manifest = json.loads(json.dumps(m))
    payloads, assets = bem_assets.detach(manifest, payloads)
    assets.update(bem_assets.from_paths(preview, ui))
    files = bem_assets.decode_ui(assets['ui']) if 'ui' in assets else {}
    bem.require(1 + len(payloads) + len(files) + int('preview' in assets) <= ZIP_MAX_ENTRIES,
                'ZIP has too many entries')
    version = bem.format_version(source)
    bem.require(len(payloads) <= 16384, 'Too many payload files')
    decoded = sum(len(p) for p in payloads) + sum(map(len, assets.values()))
    bem.require(decoded <= MAX_PACKAGE, 'Package decoded budget exceeded')
    manifest['format_version'] = version

    output.parent.mkdir(parents=True, exist_ok=True)
    fd, temp = tempfile.mkstemp(dir=output.parent, prefix='.bem-package-', suffix='.zip'); os.close(fd)
    try:
        with zipfile.ZipFile(temp, 'w', compression=zipfile.ZIP_DEFLATED, allowZip64=True) as archive:
            _zip_member(archive, 'manifest.json', json.dumps(manifest, ensure_ascii=False).encode('utf-8'))
            if 'preview' in assets:
                _zip_member(archive, 'preview.png', assets['preview'], zipfile.ZIP_STORED)
            for name, data in sorted(files.items()):
                _zip_member(archive, 'ui/' + name, data)
            for index, raw in enumerate(payloads):
                _zip_member(archive, f'payloads/{index:04d}.bin', raw)
        bem.require(Path(temp).stat().st_size <= MAX_PACKAGE, 'ZIP package exceeds 2 GiB')
        readback = read_zip_package(temp)
        bem.require(readback['manifest']['package_id'] == m['package_id'], 'ZIP package ID changed on rewrite')
        bem.require(len(readback['payloads']) == len(payloads) + len(assets), 'ZIP package payload count changed on rewrite')
        publish_staged(temp, output)
    finally:
        if os.path.exists(temp): os.unlink(temp)

    return dict(format='BEM-ZIP-PACKAGE', package=manifest, payload_count=len(payloads),
                entry_count=readback['entries'], size=output.stat().st_size,
                format_version=version, issues=[], conversion_ready=True)
