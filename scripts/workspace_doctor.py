"""Check paths for one workflow or the complete developer workspace."""
import argparse
import json
import shutil
from pathlib import Path
from workspace_config import load_workspace


PROFILES = {
    'windows': ['tools.dotnet', 'tools.cmake'],
    'android': ['tools.android_sdk', 'tools.android_dobby'],
    'creator': ['tools.archive_backend', 'tools.native_asset_reader'],
    'resources': ['resource_update.' + name for name in
                  ('input_root', 'catalog_root', 'walk_clip_metadata', 'table_root',
                   'json_root', 'bank_root', 'legacy_lod_catalog')],
}
DOCUMENTS = {
    'windows': ['BEM_CREATOR_GUIDE.md', 'BEM_V1_4_SPEC.md', 'STEAM_CN_LAUNCH.md'],
    'creator': ['BEM_CREATOR_GUIDE.md', 'BEM_FORMAT_SPEC.md', 'BEM_V1_4_SPEC.md',
                'BEM_RUNTIME_COMPATIBILITY.md', 'BEM_SOURCE_MOD_CONVERSION.md'],
}


def diagnose(ws, profile):
    selected = list(PROFILES) if profile == 'all' else [profile]
    required = set(key for name in selected for key in PROFILES[name])
    paths = []
    for key in [*sorted(required), 'tools.resconv', 'game.install_dir', 'test.be_install_dir']:
        if key in ('tools.dotnet', 'tools.cmake'):
            command = ws.command(key, required=False)
            path = shutil.which(command) if command else None
        else:
            path = ws.path(key, required=False)
        paths.append(dict(key=key, path=str(path) if path else None, exists=bool(path and Path(path).exists()),
                          required=key in required))
    docs = sorted({doc for name in selected for doc in DOCUMENTS.get(name, [])})
    documents = [dict(name=name, path=str(ws.document(name)), exists=ws.document(name).is_file()) for name in docs]
    try:
        cleanup, error = [str(p) for p in ws.clean_targets(verify_contents=False)], None
    except (OSError, ValueError) as exc:
        cleanup, error = [], str(exc)
    missing = [row['key'] for row in paths if row['required'] and not row['exists']]
    missing += [row['name'] for row in documents if not row['exists']]
    return dict(profile=profile, configuration_valid=error is None, game_version=ws.get('game.version'),
                game_discovery_source=ws.get('game.discovery_source'), cleanup_targets=cleanup,
                cleanup_warning=error, missing=missing, paths=paths, documents=documents,
                no_tools_executed=True, build_and_game_validation='not_run')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--workspace-config', type=Path)
    parser.add_argument('--json', action='store_true')
    parser.add_argument('--platform', '--profile', choices=['all', *PROFILES], type=str.lower, default='all')
    args = parser.parse_args()
    result = diagnose(load_workspace(args.workspace_config, validate_cleanup=False), args.platform)
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return int(bool(result['missing']) or (args.platform == 'all' and not result['configuration_valid']))


if __name__ == '__main__':
    raise SystemExit(main())
