#!/usr/bin/env python3
"""Stage core resource packs. No game extraction, upload, or hashes."""
import argparse
import json
import re
import shutil
import tempfile
import time
import uuid
import zipfile
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parents[1]

def read(path):
    return json.loads(Path(path).read_text(encoding='utf-8-sig'))

def write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')

def relative(name):
    p = PurePosixPath(name)
    if not name or '\\' in name or ':' in name or p.is_absolute() or any(x in ('', '.', '..') for x in name.split('/')):
        raise ValueError('Invalid resource path: '+name)
    return p

def verify(root):
    m = read(root/'manifest.json')
    if m['schemaVersion'] != 1 or m['kind'] != 'betterendfield-resource-pack' or m['platform'] not in ('windows','android') or m['packageType'] != 'core' or not re.fullmatch(r'[0-9]{1,9}([.][0-9]{1,9}){3}',m['version']):
        raise ValueError('Unsupported resource manifest')
    actual = {}
    for f in root.rglob('*'):
        if f.is_symlink(): raise ValueError('Resource links are not allowed')
        if f.is_file() and f.relative_to(root).as_posix() != 'manifest.json': actual[f.relative_to(root).as_posix()] = f.stat().st_size
    for name, size in m['files'].items():
        relative(name)
        if not isinstance(size,int) or size < 0: raise ValueError('Invalid file size')
    if actual != m['files']: raise ValueError('Resource inventory mismatch')
    return m

def stage(output, platform, version, files, source):
    if not re.fullmatch(r'[0-9]{1,9}([.][0-9]{1,9}){3}',version): raise ValueError('Four-part resource version required')
    parent=output/'core'/platform; parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.staging-', dir=parent) as temporary:
        root=Path(temporary)
        for name, origin in files.items():
            target=root/relative(name);target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(origin,target)
        inventory={f.relative_to(root).as_posix():f.stat().st_size for f in sorted(root.rglob('*')) if f.is_file()}
        write(root/'manifest.json',dict(schemaVersion=1,kind='betterendfield-resource-pack',packageType='core',
            platform=platform,version=version,gameVersion='.'.join(version.split('.')[:3]),source=source,files=inventory))
        verify(root)
        target=parent/version
        if target.exists():
            verify(target)
            if any((target/p).read_bytes()!=f.read_bytes() for f in root.rglob('*') if f.is_file() for p in [f.relative_to(root)]) or set(p.relative_to(target) for p in target.rglob('*') if p.is_file())!=set(p.relative_to(root) for p in root.rglob('*') if p.is_file()):
                raise ValueError('Existing resource version differs; increment its revision: '+str(target))
        else:
            # Windows can transiently hold a newly staged file open. Keep the
            # directory rename atomic and never replace a competing revision.
            for delay in (0, .02, .05, .1, .2):
                if delay:
                    time.sleep(delay)
                try:
                    root.rename(target)
                    break
                except PermissionError as error:
                    if getattr(error, "winerror", None) not in (5, 32, 33) or target.exists() or delay == .2:
                        raise
    return target

def mark_bundled(target):
    version=target.name
    for child in list(target.parent.iterdir()):
        if child!=target and child.is_dir():shutil.rmtree(child)
    (target.parent/'.bundled').write_text(f'{version}\n{uuid.uuid4().hex}\n',encoding='utf-8')

def core_files(platform, outputs):
    def output(key, fallback): return Path(outputs.get(key,REPO/fallback))
    preset=output('character_presets','resources/generated/model/character-presets.json')
    voice=output('voice_index','resources/generated/voice/voice-catalog-index.json')
    if platform=='android':
        preset=REPO/'android/resources/character-presets.json';voice=REPO/'android/resources/voice-catalog-index.json'
    files={'model/character-presets.json':preset,'voice/voice-catalog-index.json':voice,
        'model/character-names.json':REPO/('android/resources/character-names.json' if platform=='android' else 'ui/BetterEndfieldNext.Core/Assets/model/character-names.json'),
        }
    for file in (REPO/'native/modules/actions/assets').glob('pose_*.bin'):files['actions/'+file.name]=file
    if platform=='windows':
        files['model/character-names-en.json']=REPO/'ui/BetterEndfieldNext.Core/Assets/model/character-names-en.json'
        files['combat/combat-dictionary.json']=output('combat_dictionary','resources/generated/combat/combat-dictionary.json')
        manifests=Path(outputs.get('manifests',REPO/'manifests'))
        for name in ('combat-semantics.besem','buff-sources.bemap'): files['combat/'+name]=manifests/'combat'/name
        for file in (REPO/'native/modules/combat_stats/assets/avatars').glob('*.png'):files['icons/avatars/'+file.name]=file
        for file in (REPO/'web/public/icons/items').glob('wpn_*.png'):files['icons/items/'+file.name]=file
    else:
        files['model/android-normal-rules.json']=REPO/'android/resources/android-normal-rules.json'
    return files

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--platform',choices=['windows','android'],required=True)
    ap.add_argument('--type',choices=['core'],default='core')
    ap.add_argument('--output',type=Path,required=True)
    ap.add_argument('--version',help='Four parts; defaults to the confirmed platform input version plus .1')
    ap.add_argument('--workspace-config',type=Path)
    ap.add_argument('--character-presets',type=Path)
    ap.add_argument('--voice-index',type=Path)
    ap.add_argument('--combat-dictionary',type=Path)
    ap.add_argument('--archives',type=Path,help='Optionally write a distributable ZIP alongside staged resources')
    ap.add_argument('--bundled',action='store_true',help='Mark this core pack as the single bundled baseline in output')
    args=ap.parse_args()
    from workspace_config import load_workspace
    ws=load_workspace(args.workspace_config,REPO)
    outputs={k:ws.path('resource_update.outputs.'+k) for k in ('character_presets','voice_index','combat_dictionary','manifests')}
    for key,value in [('character_presets',args.character_presets),('voice_index',args.voice_index),('combat_dictionary',args.combat_dictionary)]:
        if value is not None: outputs[key]=value
    source=read(REPO/'android/resources/resource-source.json') if args.platform=='android' else dict(gameVersion=ws.get('game.version'),platform='Windows')
    game=source.get('provenance',{}).get('gameVersion') or source.get('gameVersion')
    if not game or not re.fullmatch(r'[0-9]+[.][0-9]+[.][0-9]+',game): raise ValueError('Confirmed source game version required')
    revisions=read(REPO/'config/resource-packs.json')
    if revisions['schemaVersion']!=1: raise ValueError('Unsupported resource revision registry')
    revision=revisions['revisions'].get(args.type,{}).get(args.platform,{}).get(game,1)
    version=args.version or game+'.'+str(revision)
    files=core_files(args.platform,outputs)
    from GenerateCustomVoices import FILE, for_core
    custom = for_core(ws, args.platform, game, source, files['voice/voice-catalog-index.json'])
    if custom is not None:
        files['voice/' + FILE] = custom
    provenance=dict(gameVersion=game,platform=args.platform,generator='BuildResourcePacks.py',coverage='existing inputs')
    target=stage(args.output,args.platform,version,files,provenance)
    if args.bundled:
        mark_bundled(target)
    if args.archives:
        args.archives.mkdir(parents=True,exist_ok=True)
        dest=args.archives/('BE-'+args.type.title()+'-'+args.platform.title()+'-'+version+'.zip')
        with zipfile.ZipFile(dest,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
            for file in sorted(target.rglob('*')):
                if file.is_file():z.write(file,file.relative_to(target).as_posix())
    print(json.dumps(dict(path=str(target),platform=args.platform,packageType=args.type,version=version,hashes_calculated=False)))

if __name__=='__main__':main()
