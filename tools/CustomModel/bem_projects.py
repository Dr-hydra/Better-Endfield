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

MAX_BUNDLE = 4 * 1024**3
MAX_PACKAGE = 2 * 1024**3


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


def project_inputs(source):
    """Resolve every file or asset tree a project must retain, including overrides."""
    source = project_manifest(source)
    project = load_project(source)
    bem.require(len(project['payload_files']) <= 16384, 'Too many payload files')
    names = [*project['payload_files'], *(project[k] for k in ('preview', 'ui') if k in project)]
    inputs = {source.resolve()}
    root = source.parent.resolve()
    for name in names:
        relative = PurePosixPath(name.replace('\\', '/'))
        bem.require(not relative.is_absolute() and '..' not in relative.parts and ':' not in name,
                    'Project input must stay inside project')
        path = (root / relative).resolve()
        bem.require(path.is_relative_to(root), 'Project input must stay inside project')
        inputs.add(path)
    return project, inputs


def pack_project(source, output, package=None, deformations=None, game_baseline=None, preview=None, ui=None):
    source, output = project_manifest(source), Path(output)
    project, inputs = project_inputs(source)
    destination = output.resolve()
    bem.require(not any(destination.is_relative_to(item) for item in inputs),
                'Output cannot overwrite project inputs')
    root = source.parent.resolve()
    payloads, total = [], 0
    for name in project['payload_files']:
        path = (root / name.replace('\\', '/')).resolve()
        bem.require(path.is_relative_to(root) and path.is_file(), 'Invalid payload/output path')
        size = path.stat().st_size
        total += size
        bem.require(0 < size <= bem.LIMIT and total <= MAX_PACKAGE, 'Project decoded budget exceeded')
        payloads.append(path.read_bytes())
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
    project['manifest'], payloads = prepare_export(project['manifest'], payloads)
    from bem_v13 import apply_author_spec, author_input_paths
    if deformations:
        bem.require(output.resolve() not in author_input_paths(deformations), 'Output cannot overwrite shape input')
    project['manifest'], payloads, deformation_report = apply_author_spec(project['manifest'], payloads, deformations)
    package_overrides(project['manifest'], package)
    # Section 15: an editable project keeps its own baseline; a project carried
    # over from an older package must declare one before it can be re-packed.
    bem.require_game_baseline(project['manifest'], game_baseline)
    from bem_tool import check_geometry
    bem.validate_manifest(project['manifest'], len(payloads))
    check_geometry(project['manifest'], payloads)
    bem.write_package(output, project['manifest'], payloads)
    from bem_tool import FORMAT_VERSIONS
    return dict(package=project['manifest'], conversion_ready=True, size=output.stat().st_size,
                deformations=deformation_report,
                format_version=FORMAT_VERSIONS[bem.package_minor(output)])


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


def publish_directory(stage, destination):
    """Rename a new project without treating a brief Windows lock as permanent."""
    for delay in (0, .025, .075, .15):
        if delay:
            time.sleep(delay)
        try:
            os.rename(stage, destination)
            return
        except PermissionError as error:
            if (delay == .15 or getattr(error, 'winerror', None) not in (5, 32, 33)
                    or os.path.lexists(destination)):
                raise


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
        publish_directory(stage, dest)
    return dict(assets=result)


def import_zip(source, output):
    from bem_tool import check_geometry
    bem.require(not Path(output).exists(), 'Destination already exists')
    package = read_zip_package(source)
    manifest = package['manifest']
    manifest.pop('format_version', None)
    check_geometry(manifest, package['payloads'], package['minor'] or None)
    bem.write_package(output, manifest, package['payloads'])
    return dict(package=manifest, issues=package['issues'])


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
                from bem_tool import check_geometry, FORMAT_VERSIONS
                m = {key: value for key, value in m.items() if key != 'format_version'}
                ready = True
                try:
                    check_geometry(m, payloads, package['minor'] or None)
                except ValueError as error:
                    # A project can still be opened for repair. Do not advertise
                    # it as ready to build until its geometry passes validation.
                    ready = False
                    package['issues'].append(dict(code='GEOMETRY', message=str(error)))
                names = _stage_project(m, payloads, staging)
                result = dict(format='BEM-ZIP-PACKAGE', package=m, project='project.json',
                              payload_count=len(names), issues=package['issues'], conversion_ready=ready,
                              format_version=FORMAT_VERSIONS[package['minor']])
            else:
                result = inspect_bundle(source, staging)
                bem.require(result['packages'], 'ZIP contains no valid BEM packages: ' + json.dumps(result['issues'], ensure_ascii=False))
        else:
            m, payloads = validated(source)
            names = _stage_project(m, payloads, staging)
            from bem_tool import FORMAT_VERSIONS
            result = dict(format='BEM-project', package=m, project='project.json', payload_count=len(names), issues=[],
                          format_version=FORMAT_VERSIONS[bem.package_minor(source)])
        publish_directory(staging, output)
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
        os.replace(temp, output)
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
    return highest + 1


def _unique_fields(pairs):
    fields = dict(pairs)
    bem.require(len(pairs) == len(fields), 'Duplicate JSON key')
    return fields


def read_zip_package(source):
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
        bem.require(len(raw) == manifest_entry.file_size, 'Incomplete ZIP manifest')
        try:
            manifest = json.loads(raw.decode('utf-8'), object_pairs_hook=_unique_fields)
        except (UnicodeDecodeError, ValueError) as exc:
            raise ValueError('Manifest is not valid JSON: ' + str(exc)) from exc
        bem.require(isinstance(manifest, dict) and 'package_id' in manifest and 'target' in manifest,
                    'ZIP manifest is not a BEM package manifest')
        bem.require(not any(k in manifest for k in bem_assets.FIELDS),
                    'ZIP assets must use preview.png and ui/ entries')
        payloads, total, issues = [], 0, []
        for index in range(payload_count(manifest)):
            names = dict.fromkeys((f'payloads/{index:04d}.bin', f'payloads/{index}.bin', f'{index}.bin'))
            choices = [members[prefix + name] for name in names if prefix + name in members]
            bem.require(choices, 'ZIP package is missing payload %d' % index)
            entry = choices[0]
            if len(choices) > 1:
                issues.append(dict(code='PAYLOAD_ALIAS', message=f'Payload {index} uses {entry.filename}',
                                   ignored=[choice.filename for choice in choices[1:]]))
            bem.require(entry.file_size <= MAX_PACKAGE - total, 'ZIP payloads exceed 2 GiB')
            data = archive.read(entry)
            bem.require(len(data) == entry.file_size, 'Incomplete ZIP payload %d' % index)
            total += len(data)
            payloads.append(data)
        assets = {}
        if prefix + 'preview.png' in members:
            entry = members[prefix + 'preview.png']
            bem.require(entry.file_size <= bem_assets.PNG_LIMIT, 'Package preview exceeds 8 MiB')
            assets['preview'] = bem_assets.cover(archive.read(entry))
        if any(name.startswith(prefix + 'ui/') for name in members):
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
    bem.validate_manifest(manifest, len(payloads), minor,
                          payload_lengths=[len(payload) for payload in payloads])
    if minor is None:
        if 'option_groups' in manifest:
            import bem_v11
            summary = bem_v11.analyze_selection_space(manifest, payloads)
            minor = bem_v11.required_minor(manifest, summary, len(payloads))
        else:
            minor = 0
    return dict(manifest=manifest, payloads=payloads, prefix=prefix, entries=len(entries),
                minor=minor, issues=issues)


def pack_zip(source, output, preview=None, ui=None):
    """Wrap a validated .bem into the single model ZIP package of section 14.

    Binary resource references become named ZIP members. The version hint
    preserves the binary header's semantics.
    """
    from bem_tool import FORMAT_VERSIONS
    source, output = Path(source), Path(output)
    bem.require(source.suffix.lower() == '.bem', 'ZIP package input must be a .bem file')
    bem.require(output.suffix.lower() == '.zip', 'ZIP package filename must end in .zip')
    bem.require(output.resolve() != source.resolve(), 'Output cannot overwrite the input package')
    for resource in (preview, ui):
        if resource is not None:
            bem.require(not output.resolve().is_relative_to(Path(resource).resolve()),
                        'Output cannot overwrite an asset')
    m, payloads = validated(source)
    manifest = json.loads(json.dumps(m))
    payloads, assets = bem_assets.detach(manifest, payloads)
    assets.update(bem_assets.from_paths(preview, ui))
    files = bem_assets.decode_ui(assets['ui']) if 'ui' in assets else {}
    available = ZIP_MAX_ENTRIES - 1 - len(files) - int('preview' in assets)
    bem.require(len(payloads) <= available,
                f'ZIP has too many entries: {len(payloads)} payloads, {max(0, available)} available after assets')
    minor = bem.package_minor(source)
    decoded = sum(len(p) for p in payloads) + sum(map(len, assets.values()))
    bem.require(decoded <= MAX_PACKAGE, 'Package decoded budget exceeded')
    manifest.setdefault('format_version', f'1.{minor}')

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
        # Only replace an existing package after the staged archive passes the reader.
        readback = read_zip_package(Path(temp))
        bem.require(readback['manifest']['package_id'] == m['package_id'], 'ZIP package ID changed on rewrite')
        bem.require(len(readback['payloads']) == len(payloads) + len(assets), 'ZIP package payload count changed on rewrite')
        os.replace(temp, output)
    finally:
        if os.path.exists(temp): os.unlink(temp)

    return dict(format='BEM-ZIP-PACKAGE', package=manifest, payload_count=len(payloads),
                entry_count=readback['entries'], size=output.stat().st_size,
                format_version=FORMAT_VERSIONS[minor], issues=[], conversion_ready=True)
