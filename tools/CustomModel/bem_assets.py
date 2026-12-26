"""Optional package-level cover and Web UI, independent of the rendering ABI."""
import io
from pathlib import Path, PureWindowsPath
import stat
import zipfile

from bem_v1 import LIMIT, require

FIELDS = ('preview', 'ui')
PNG_LIMIT = 8 * 1024**2
MAX_ENTRIES = 8192


def check_fields(m, count, lengths=None):
    for app in m.get('appearances', []):
        require('preview' not in app, 'appearances[].preview is not supported; use package preview')
    for group in m.get('option_groups', []):
        for choice in group.get('choices', []):
            require('preview' not in choice, 'choices[].preview is not supported; use package preview')
    for key in FIELDS:
        if key not in m:
            continue
        ref = m[key]
        require(type(ref) is int and 0 <= ref < count, 'Invalid package ' + key + ' payload ID')
        if lengths is not None:
            require(0 < lengths[ref] <= (PNG_LIMIT if key == 'preview' else LIMIT),
                    'Invalid package ' + key + ' size')


def cover(data):
    require(len(data) <= PNG_LIMIT and data.startswith(b'\x89PNG\r\n\x1a\n'),
            'Package preview must be a PNG up to 8 MiB')
    return data


def _name(name):
    parts = name.split('/')
    require(not any(c in name for c in '\\:*?"<>|\0') and
            all(part and not part.endswith(('.', ' ')) and not PureWindowsPath(part).is_reserved()
                for part in parts), 'Unsafe UI resource path: ' + name)
    return name


def _files(entries):
    files, seen, total = {}, set(), 0
    for name, size, read in entries:
        key = _name(name).casefold()
        require(key not in seen, 'Duplicate UI resource: ' + name)
        seen.add(key)
        total += size
        require(len(seen) <= MAX_ENTRIES and total <= LIMIT, 'UI archive exceeds resource budget')
        files[name] = read()
    require(files.get('index.html'), 'UI requires a nonempty index.html at its root')
    return files


def ui_members(archive, prefix=''):
    def entries():
        for entry in archive.infolist():
            if not entry.filename.startswith(prefix) or entry.is_dir():
                continue
            require(not stat.S_ISLNK(entry.external_attr >> 16) and not entry.flag_bits & 1 and
                    entry.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED),
                    'Unsupported UI archive entry')
            yield entry.filename[len(prefix):], entry.file_size, lambda: archive.read(entry)
    return _files(entries())


def decode_ui(data):
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            return ui_members(archive)
    except zipfile.BadZipFile as exc:
        raise ValueError('Invalid UI ZIP payload') from exc


def encode_ui(files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as archive:
        for name, data in sorted(files.items()):
            entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.external_attr = 0o600 << 16
            archive.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED)
    require(out.tell() <= LIMIT, 'UI ZIP exceeds payload budget')
    return out.getvalue()


def from_paths(preview=None, ui=None):
    assets = {}
    if preview is not None:
        path = Path(preview)
        require(path.is_file() and path.stat().st_size <= PNG_LIMIT, 'Invalid package preview path or size')
        assets['preview'] = cover(path.read_bytes())
    if ui is not None:
        root = Path(ui)
        require(root.is_dir(), 'UI must be a directory')
        def entries():
            for path in root.rglob('*'):
                require(not path.is_symlink() and not getattr(path, 'is_junction', lambda: False)()
                        and path.resolve().is_relative_to(root.resolve()), 'UI link outside directory')
                if path.is_file():
                    yield path.relative_to(root).as_posix(), path.stat().st_size, path.read_bytes
        assets['ui'] = encode_ui(_files(entries()))
    return assets


def attach(m, payloads, assets):
    for key, data in assets.items():
        require(key not in m, 'Duplicate package ' + key)
        m[key] = len(payloads)
        payloads.append(data)


def validate(m, payloads):
    check_fields(m, len(payloads))
    if 'preview' in m:
        cover(payloads[m['preview']])
    if 'ui' in m:
        decode_ui(payloads[m['ui']])


def model_refs(m):
    """Mutable payload references other than the two management resources."""
    for mesh in m['meshes']:
        for stream in mesh['streams']:
            yield stream, 'payload'
        if 'option_groups' in m:
            for draw in mesh['draws']:
                yield draw, 'indices'
        else:
            yield mesh, 'indices'
    for tex in m['textures']:
        yield tex, 'payload'
    for channel in m.get('mesh_deformations', []):
        for frame in channel['frames']:
            if 'payload' in frame:
                yield frame, 'payload'
    for driver in m.get('drivers', []):
        if 'payload' in driver.get('sound', {}):
            yield driver['sound'], 'payload'
    target = m['target']
    for skeleton in target.get('skeletons', {}).values():
        for key in ('source_payload', 'target_payload'):
            yield skeleton['rest_poses'], key
    for component in target.get('components', []):
        for binding in component.get('bind_space', {}).values():
            yield binding, 'poses'
    if 'prefab_plan' in m:
        from bem_v2 import payload_refs
        for obj, key, _ in payload_refs(m['prefab_plan']):
            yield obj, key


def detach(m, payloads):
    """Remove only resource-only slots; preserve aliases shared with model data."""
    indices = {key: m.pop(key) for key in FIELDS if key in m}
    if not indices:
        return payloads, {}
    refs = list(model_refs(m))
    removed = set(indices.values()) - {obj[key] for obj, key in refs}
    kept = [i for i in range(len(payloads)) if i not in removed]
    mapping = {old: new for new, old in enumerate(kept)}
    for obj, key in refs:
        obj[key] = mapping[obj[key]]
    return [payloads[i] for i in kept], {k: payloads[i] for k, i in indices.items()}
