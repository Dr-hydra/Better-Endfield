"""Stage an optional local Prefab compiler. Never download, archive or install into the game."""
from __future__ import annotations

import argparse
import ast
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
CONFIG = 'prefab-tools.json'
KIND = 'better-endfield-local-prefab'


def scripts():
    """Collect the local imports (including lazy validators), never an external site-packages tree."""
    pending = [HERE/'prepare_prefab_cache.py', *sorted((HERE/'prefab_lab').glob('*.py'))]
    files = {HERE/'prefab_lab/requirements.txt'}
    while pending:
        file = pending.pop()
        if file in files:
            continue
        files.add(file)
        for node in ast.walk(ast.parse(file.read_text(encoding='utf-8-sig'))):
            names = [a.name for a in node.names] if isinstance(node, ast.Import) else (
                [node.module] if isinstance(node, ast.ImportFrom) and node.module else [])
            for name in names:
                local = HERE/(name.replace('.', '/') + '.py')
                if local.is_file():
                    pending.append(local)
    return {file.relative_to(HERE): file for file in sorted(files)}


def backend(path, name, folder):
    path = path.resolve(strict=True)
    if path.stem != name or path.suffix.lower() not in ('.exe', '.dll'):
        raise ValueError(f'Expected an existing local {name}.dll or {name}.exe')
    deps = path.with_suffix('.deps.json')
    manifest = json.loads(deps.read_text(encoding='utf-8-sig'))
    runtime = manifest['targets'][manifest['runtimeTarget']['name']]
    files = {path, deps, path.with_suffix('.runtimeconfig.json'), path.with_suffix('.dll'),
             path.with_name('AnimeStudio.dll')}
    for item in runtime.values():
        for section in ('runtime', 'native', 'runtimeTargets'):
            for asset in item.get(section, {}):
                if asset.lower().endswith('.dll'):
                    files.add(path.with_name(Path(asset).name))
    # Loaded dynamically by AnimeStudio. Same dependency as prepare_native_backend.py.
    ooz = path.with_name('AnimeStudio.Ooz.dll')
    if ooz.is_file():
        files.add(ooz)
    return {Path(folder)/file.name: file for file in sorted(files)}


def check(folder, config, package):
    """Import from the staged tools alone. Optional smoke output stays in the temporary workspace."""
    env = dict(os.environ, PYTHONPATH=os.pathsep.join(config['python_path']))
    def run(*args):
        proc = subprocess.run([config['python'], '-B', '-X', 'utf8', *args], cwd=folder, env=env,
                              capture_output=True, encoding='utf-8', errors='replace')
        if proc.returncode:
            raise ValueError((proc.stderr or proc.stdout).strip())
        return json.loads(proc.stdout)
    probe = run('-c', '''
import json, sys
from importlib.metadata import version
import bem_tool, bem_projects, prepare_prefab_cache
from prefab_lab import assemble, compact, delivery, physics, plan, verify
target = bem_projects.read_model(sys.argv[1], decode=False)[0]['target'] if sys.argv[1] else {}
print(json.dumps(dict(target=target.get('character_id') or target.get('id'),
                      libraries={name: version(name) for name in ('UnityPy','lz4','numpy')})))
''', str(package) if package else '')
    if package:
        source = Path(config['sources']) / probe['target']
        command = ['prepare_prefab_cache.py', str(package), '--source', str(source), '--compact',
                   '--reader', config['reader'], '--wrapper', config['wrapper'], '--cache', 'smoke-cache']
        built = run(*command)
        report = json.loads((Path(built['directory'])/'report.json').read_text(encoding='utf-8'))
        probe['smoke'] = dict(first=built['status'], second=run(*command)['status'], **report['native_summary'])
    return probe


def prepare(args):
    root = args.output.resolve()
    source = args.sources.resolve(strict=True)
    if not source.is_dir() or root.is_relative_to(source) or root.is_relative_to(HERE) or any(
            (p/'Endfield_Data').is_dir() or (p/'Endfield.exe').is_file() for p in (root, *root.parents)):
        raise ValueError('Use a separate development output outside the game, source tree and snapshot folders')
    marker = root/CONFIG
    previous = json.loads(marker.read_text(encoding='utf-8')) if marker.is_file() else {}
    if marker.exists() and (previous.get('kind') != KIND or previous.get('schema') != 1):
        raise ValueError('Unrecognized output configuration. Choose a new tools directory')
    inputs = scripts()
    inputs.update(backend(args.reader, 'NativeAssetReader', 'reader'))
    inputs.update(backend(args.wrapper, 'AglinaBundleWrap', 'wrapper'))
    for relative, file in inputs.items():
        dest = root/relative
        if not file.is_file():
            raise ValueError(f'Missing local build dependency: {file}')
        if not dest.resolve().is_relative_to(root) or (dest.exists() and relative.as_posix() not in previous.get('files', {})):
            raise ValueError(f'Unmanaged output path: {dest}')
    config = dict(kind=KIND, schema=1, python=str(args.python.resolve(strict=True)),
                  python_path=[str(p.resolve(strict=True)) for p in args.python_path], sources=str(source),
                  reader='reader/' + args.reader.name, wrapper='wrapper/' + args.wrapper.name,
                  files={r.as_posix(): [p.stat().st_size, p.stat().st_mtime_ns] for r, p in inputs.items()})
    root.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root.parent, prefix='prefab-tools-') as tmp:
        stage = Path(tmp)
        for relative, file in inputs.items():
            (stage/relative).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(file, stage/relative)
        report = check(stage, config, args.smoke.resolve(strict=True) if args.smoke else None)
        (stage/CONFIG).write_text(json.dumps(config, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
        # No whole-folder publish: the reader can generate private local settings during the probe.
        for relative in [*inputs, Path(CONFIG)]:
            dest = root/relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            if dest.is_file() and dest.read_bytes() == (stage/relative).read_bytes():
                continue
            os.replace(stage/relative, dest)
    return dict(tools=str(root), files=len(inputs), bytes=sum(p.stat().st_size for p in inputs.values()), **report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-o', '--output', required=True, type=Path, help='Dedicated local development tools directory')
    parser.add_argument('--reader', required=True, type=Path, help='Local NativeAssetReader.dll or .exe')
    parser.add_argument('--wrapper', required=True, type=Path, help='Local AglinaBundleWrap.exe or .dll')
    parser.add_argument('--sources', required=True, type=Path, help='Root containing per-character snapshot directories')
    parser.add_argument('--python', type=Path, default=Path(sys.executable), help='Existing Python executable')
    parser.add_argument('--python-path', action='append', default=[], type=Path, help='Installed dependency directory, repeatable')
    parser.add_argument('--smoke', type=Path, help='Assemble this package twice in temporary storage, using default choices')
    args = parser.parse_args()
    try:
        print(json.dumps(prepare(args), ensure_ascii=False, indent=2))
    except (OSError, KeyError, TypeError, ValueError) as exc:
        parser.exit(2, f'Local Prefab tool setup failed: {exc}\n')


if __name__ == '__main__':
    main()
