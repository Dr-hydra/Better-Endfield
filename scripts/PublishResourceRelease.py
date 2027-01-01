#!/usr/bin/env python3
"""Validate resource archives and build/publish the unified distribution index."""
import argparse
import hashlib
import json
import re
import tempfile
import zipfile
from urllib.parse import unquote, urlsplit
from uuid import uuid4
from datetime import datetime, timezone
from pathlib import Path
from BuildResourcePacks import relative, verify
from PublishRelease import stable_tag
from workspace_config import write_if_changed

REPOSITORY = 'Dr-hydra/Better-Endfield'
TAG = 'game-resources'
MAIN = 'distribution-index.json'
BACKUP = 'distribution-index.previous.json'
PLATFORMS = ('windows', 'android')
RETIRED = re.compile(r'distribution-index\.retired-(\d{8}T\d{6}Z)-[0-9a-f]{32}\.json')

class GitHub:
    def __init__(self):
        from PublishRelease import credentials
        self.token=credentials()
    def request(self,path,data=None,method=None):
        import urllib.request
        headers={'Authorization':'Bearer '+self.token,'User-Agent':'Better-Endfield-resource-release','Accept':'application/vnd.github+json','Content-Type':'application/json'}
        raw=None if data is None else json.dumps(data).encode()
        request=urllib.request.Request('https://api.github.com/repos/'+REPOSITORY+'/'+path,raw,headers,method=method)
        with urllib.request.urlopen(request,timeout=60) as response:return None if response.status==204 else json.load(response)
    def download(self,asset):
        # The browser URL can serve a cached copy and does not support drafts.
        # Fetch the exact asset ID, keeping credentials off storage redirects.
        import urllib.request
        request=urllib.request.Request(f'https://api.github.com/repos/{REPOSITORY}/releases/assets/{asset["id"]}',
            headers={'Accept':'application/octet-stream','User-Agent':'Better-Endfield-resource-release'})
        request.add_unredirected_header('Authorization','Bearer '+self.token)
        with urllib.request.urlopen(request,timeout=180) as response:return response.read()
    def upload(self,release,path):
        import urllib.parse
        from PublishRelease import upload_connection
        url=urllib.parse.urlsplit(release['upload_url'].split('{')[0]+'?name='+urllib.parse.quote(path.name))
        if url.scheme!='https' or url.hostname!='uploads.github.com':
            raise RuntimeError('Unexpected GitHub upload endpoint')
        connection=upload_connection(url.hostname)
        print('Uploading: '+path.name+' ('+str(path.stat().st_size)+' bytes)',flush=True)
        try:
            connection.putrequest('POST',url.path+'?'+url.query)
            for key,value in {'Authorization':'Bearer '+self.token,'User-Agent':'Better-Endfield-resource-release','Content-Type':'application/octet-stream','Content-Length':str(path.stat().st_size)}.items():connection.putheader(key,value)
            connection.endheaders()
            sent, total = 0, path.stat().st_size
            import time
            t_start = time.time()
            with path.open('rb') as stream:
                while data:=stream.read(1024*1024):
                    connection.send(data)
                    sent += len(data)
                    elapsed = max(0.001, time.time() - t_start)
                    speed = (sent / (1024*1024)) / elapsed
                    print(f'\r  {path.name}: {sent // (1024*1024)}MB / {total // (1024*1024)}MB ({sent * 100 / total:.1f}%) @ {speed:.2f} MB/s', end='', flush=True)
            print('', flush=True)
            response=connection.getresponse();body=response.read()
            if response.status!=201:raise RuntimeError('GitHub upload HTTP '+str(response.status))
            result=json.loads(body)
            if result['size']!=path.stat().st_size or result.get('state')!='uploaded':raise ValueError('Uploaded resource verification failed')
            return result
        finally:connection.close()

def asset_digest(path):
    with path.open('rb') as stream:
        return 'sha256:' + hashlib.file_digest(stream, 'sha256').hexdigest()


def version_key(text):
    try:
        return tuple(int(part) for part in text.split('.'))
    except ValueError:
        raise ValueError('Unparsable resource version: ' + text) from None


def prune_superseded(index, present):
    """Keep the highest available version per platform in the active index."""
    best = {}
    for entry in index['resources']:
        if entry['asset'] not in present:
            continue
        key = (entry['packageType'], entry['platform'])
        version = version_key(entry['version'])
        if key not in best or version > best[key][0]:
            best[key] = (version, entry)
    kept = [entry for _, entry in best.values()]
    kept_keys = {(e['packageType'], e['platform'], e['version']) for e in kept}
    dropped = [e for e in index['resources']
               if (e['packageType'], e['platform'], e['version']) not in kept_keys]
    index['resources'] = kept
    return dropped


def build_index(archives, software):
    entries = []
    seen = set()
    for archive in sorted(archives):
        with tempfile.TemporaryDirectory(prefix='be-resource-verify-') as temporary:
            root = Path(temporary)
            with zipfile.ZipFile(archive) as z:
                names = set()
                for item in z.infolist():
                    if item.is_dir():
                        continue
                    relative(item.filename)
                    if item.filename in names or (item.external_attr >> 16) & 0o170000 == 0o120000:
                        raise ValueError('Duplicate entry or symbolic link')
                    names.add(item.filename)
                z.extractall(root)
            manifest = verify(root)
            key = (manifest['packageType'], manifest['platform'], manifest['version'])
            if key in seen:
                raise ValueError('Duplicate resource version: ' + str(key))
            seen.add(key)
            if manifest['gameVersion'] != '.'.join(manifest['version'].split('.')[:3]):
                raise ValueError('Resource/game version mismatch')
            expected = 'BE-%s-%s-%s.zip' % (key[0].title(), key[1].title(), key[2])
            if archive.name != expected:
                raise ValueError('Expected archive name: ' + expected)
            entries.append(dict(packageType=key[0], platform=key[1], version=key[2],
                gameVersion=manifest['gameVersion'], resourceApi=1, asset=archive.name,
                url=f'https://github.com/{REPOSITORY}/releases/download/{TAG}/{archive.name}',
                bytes=archive.stat().st_size, expandedBytes=sum(manifest['files'].values()),
                optional=False))
    tools={}
    for asset in software.get('assets',[]):
        match=re.match(r'BEM-Tools-([0-9]+[.][0-9]+[.][0-9]+)-',asset['name'])
        name='bem'
        if not match:
            match=re.match(r'dsh-bem-creator-([0-9]+[.][0-9]+[.][0-9]+)[.]tgz$',asset['name']);name='dsh'
        if match:
            tool=tools.setdefault(name,dict(version=match[1],assets=[]))
            if tool['version']!=match[1]:raise ValueError('Mixed versions for one tool')
            tool['assets'].append(asset)
    return dict(schemaVersion=1, kind='betterendfield-distribution-index',
        generatedAtUtc=datetime.now(timezone.utc).isoformat(), software=software, tools=tools, resources=entries)

def list_assets(api,release):
    assets={}
    for page in range(1,101):
        batch=api.request(f'releases/{release["id"]}/assets?per_page=100&page={page}')
        assets.update({a['name']:a for a in batch})
        if len(batch)<100:
            return assets
    raise RuntimeError('Incomplete resource asset list')


def read_index(api,asset):
    if not asset:
        return None
    try:
        data=json.loads(api.download(asset))
        if (not isinstance(data,dict) or data.get('kind')!='betterendfield-distribution-index' or
                not isinstance(data.get('resources'),list)):
            raise ValueError('Missing resource list or invalid index kind')
        for entry in data['resources']:
            if not isinstance(entry,dict) or any(not isinstance(entry.get(k),str) or not entry[k]
                    for k in ('packageType','platform','version','asset')):
                raise ValueError('Malformed resource entry')
            if entry['packageType']=='core':
                version_key(entry['version'])
    except ValueError as error:
        print(f'Invalid {asset["name"]}: {error}',flush=True)
        return None
    if data.get('schemaVersion')!=1:
        raise ValueError('Existing index schema is incompatible')
    return data


def check_software(software):
    version = software.get('version')
    if not stable_tag(version) or software.get('draft') or software.get('prerelease'):
        raise ValueError('Only stable software metadata may be published to the distribution index')
    # A private mirror or a direct download need not use the GitHub tag layout.
    # If the project tag is explicit, though, it must describe this version.
    url = urlsplit(software.get('releaseUrl') or '')
    prefix = f'/{REPOSITORY}/releases/tag/'
    path = unquote(url.path).rstrip('/')
    if url.hostname == 'github.com' and path.lower().startswith(prefix.lower()):
        if path[len(prefix):].removeprefix('v') != version.removeprefix('v'):
            raise ValueError('Software release URL tag does not match the stable version')


def available(entry, assets):
    asset = assets.get(entry['asset'])
    return bool(asset and asset.get('state', 'uploaded') == 'uploaded' and
                ('bytes' not in entry or entry['bytes'] == asset['size']))


def restorable(document, assets):
    """An incoming file cannot retroactively make the previous release usable."""
    entries = [e for e in (document or {}).get('resources', []) if e['packageType'] == 'core']
    return set(PLATFORMS) <= {e['platform'] for e in entries} and all(available(e, assets) for e in entries)


def merge_resources(index, primary, backup, existing):
    incoming = {e['asset'] for e in index['resources']}
    by_version = {}
    for platform in PLATFORMS:
        def platform_rows(document):
            return [e for e in (document or {}).get('resources', [])
                    if e['packageType'] == 'core' and e['platform'] == platform]

        entries = platform_rows(primary)
        # Never replace a healthy platform with an older backup for the other one.
        if not entries:
            entries = platform_rows(backup)
        elif not available(max(entries, key=lambda e: version_key(e['version'])), existing):
            known = {e['version'] for e in entries}
            entries.extend(e for e in platform_rows(backup)
                           if e['version'] not in known and available(e, existing))
        for e in entries:
            by_version[platform, e['version']] = e

    for entry in index['resources']:
        key = (entry['platform'], entry['version'])
        if key in by_version and {k: by_version[key].get(k) for k in entry} != entry:
            raise ValueError('Published metadata differs; increment revision: ' + str(key))
        by_version[key] = entry

    selected = []
    for entry in by_version.values():
        if entry['asset'] in incoming or available(entry, existing):
            selected.append(entry)
        elif any(other['platform'] == entry['platform'] and
                 version_key(other['version']) > version_key(entry['version']) and
                 (other['asset'] in incoming or available(other, existing)) for other in by_version.values()):
            print('Omitting unavailable historical archive: ' + entry['asset'], flush=True)
        else:
            raise ValueError('Missing current resource archive: ' + entry['asset'])
    if not set(PLATFORMS) <= {e['platform'] for e in selected}:
        raise ValueError('Distribution requires Windows and Android core packages')
    index['resources'] = selected


def verify_archives(document, assets):
    missing = [e['asset'] for e in document['resources'] if not available(e, assets)]
    if missing:
        raise ValueError('Missing or incomplete published archives: ' + ', '.join(missing))


def switch_index(api,release,existing,path,source,rollback_index,retain_retired=False):
    """Upload and verify before changing visible names. Roll back by asset ID."""
    nonce=uuid4().hex
    parked=f'distribution-index.old-{nonce}.json'
    with tempfile.TemporaryDirectory(prefix='be-index-') as temporary:
        stage=Path(temporary)/f'distribution-index.next-{nonce}.json'
        data=path.read_bytes()
        stage.write_bytes(data)
        staged=api.upload(release,stage)

    def rename(asset,name):
        result=api.request(f'releases/assets/{asset["id"]}',dict(name=name),method='PATCH')
        if result['id']!=asset['id'] or result['name']!=name:
            raise RuntimeError(f'Failed to rename asset to {name}')

    def discard(asset):
        try:
            api.request(f'releases/assets/{asset["id"]}',method='DELETE')
        except Exception as error:
            print(f'Index published, cleanup deferred for asset {asset["id"]}: {error}',flush=True)

    old=existing.get(MAIN)
    rotate=rollback_index is not None and old is not None and source==MAIN
    obsolete=existing.get(BACKUP) if rotate else old
    changed=False
    try:
        if api.download(staged)!=data:
            raise ValueError('Staged distribution index differs from local bytes')
        latest=list_assets(api,release)
        candidate = json.loads(data)
        verify_archives(candidate, latest)
        if rotate and not restorable(rollback_index, latest):
            raise ValueError('Previous index lost an archive during publication')
        if any(latest.get(key,{}).get('id')!=existing.get(key,{}).get('id') for key in (MAIN,BACKUP)):
            raise RuntimeError('Distribution index changed during publication. Retry with fresh metadata.')
        changed=True
        if obsolete:
            rename(obsolete,parked)
        if rotate:
            rename(old,BACKUP)
        rename(staged,MAIN)
        current=list_assets(api,release)
        if current[MAIN]['id']!=staged['id'] or api.download(current[MAIN])!=data:
            raise ValueError('Published distribution index failed readback')
        verify_archives(candidate, current)
        if rotate and (current.get(BACKUP, {}).get('id') != old['id'] or
                       read_index(api, current[BACKUP]) != rollback_index or not restorable(rollback_index, current)):
            raise ValueError('Previous distribution index failed readback')
        api.request('releases/'+str(release['id']),dict(draft=False,make_latest='false'),method='PATCH')
    except Exception as failure:
        # A timeout can mean the server completed the rename. Re-read IDs before
        # rolling back and never overwrite an unrelated concurrent publisher.
        try:
            assets=list_assets(api,release)
            active=assets.get(MAIN)
            if changed:
                if active and active['id']==staged['id']:
                    rename(staged,stage.name)
                    active=None
                if active is None and source:
                    rename(existing[source],MAIN)
                    print('Restored the previous distribution index.',flush=True)
                if rotate and obsolete and parked in assets:
                    rename(obsolete,BACKUP)
            if not active or active['id']!=staged['id']:
                api.request(f'releases/assets/{staged["id"]}',method='DELETE')
        except Exception as rollback:
            raise RuntimeError(f'Index publication failed ({failure}). Check the release before retrying. '
                               f'Recovery incomplete: {rollback}') from failure
        raise
    if obsolete and rotate and retain_retired:
        # Only a fully successful switch can retire the old backup. Never
        # collect .old-* files, which could belong to an interrupted rollback.
        retired = 'distribution-index.retired-' + datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ') + '-' + nonce + '.json'
        try:
            rename(obsolete, retired)
            return dict(obsolete, name=retired)
        except Exception as error:
            print(f'Index published, keeping {parked} for manual review: {error}', flush=True)
    elif obsolete:
        discard(obsolete)


def asset_time(asset):
    try:
        value = datetime.fromisoformat(asset['created_at'].replace('Z', '+00:00'))
        return value if value.tzinfo is not None else None
    except (KeyError, TypeError, ValueError, AttributeError):
        return None


def prune_archives(api, release, existing, index, previous, retired):
    # Keep the inventory itself until we can safely reclaim its retired archives.
    # No queue, asset IDs or private paths are added to the public index.
    inventories = []
    if retired:
        inventories.append((retired, asset_time(existing[MAIN])))
    for name, asset in existing.items():
        match = RETIRED.fullmatch(name)
        if match:
            try:
                since = datetime.strptime(match[1], '%Y%m%dT%H%M%SZ').replace(tzinfo=timezone.utc)
            except ValueError:
                continue
            inventories.append((asset, since))
    if not inventories:
        return
    protected = {e['asset'] for doc in (previous, index) if doc for e in doc['resources']}
    active = {e['platform']: version_key(e['version']) for e in index['resources']}
    current = list_assets(api, release)
    if not current.get(MAIN) or read_index(api, current[MAIN]) != index:
        print('Distribution index changed, deferring archive cleanup.', flush=True)
        return
    if current.get(BACKUP):
        backup = read_index(api, current[BACKUP])
        if not backup:
            return
        protected.update(e['asset'] for e in backup['resources'])
    now = datetime.now(timezone.utc)
    for inventory, since in inventories:
        if current.get(inventory['name'], {}).get('id') != inventory['id']:
            continue
        older = read_index(api, inventory)
        if not older:
            continue
        candidates = []
        for entry in older['resources']:
            name = entry['asset']
            platform = entry['platform']
            asset = existing.get(name)
            if (entry['packageType'] != 'core' or platform not in active or name in protected or
                    name != f'BE-Core-{platform.title()}-{entry["version"]}.zip' or
                    not available(entry, existing) or current.get(name, {}).get('id') != asset['id'] or
                    version_key(entry['version']) >= active[platform]):
                continue
            # A different upload can reuse a name after the original is removed.
            if not asset_time(asset) or not asset_time(inventory) or asset_time(asset) > asset_time(inventory):
                print('Cannot establish archive identity, keeping ' + name, flush=True)
                continue
            candidates.append(asset)
        if candidates and (not since or (now - since).total_seconds() < 86400):
            print('Archive cleanup deferred, keeping ' + inventory['name'], flush=True)
            continue
        for asset in candidates:
            if asset['name'] in protected:
                continue
            api.request(f'releases/assets/{asset["id"]}', method='DELETE')
            protected.add(asset['name'])
            print('Pruned superseded archive: ' + asset['name'], flush=True)
        api.request(f'releases/assets/{inventory["id"]}', method='DELETE')


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--archives',type=Path)
    ap.add_argument('--refresh-software',action='store_true',help='Keep published core packages and update software metadata')
    ap.add_argument('--output',type=Path,required=True)
    ap.add_argument('--software-index',type=Path)
    ap.add_argument('--publish',action='store_true')
    ap.add_argument('--skip-index-backup',action='store_true',help='Replace distribution-index.json without updating distribution-index.previous.json')
    ap.add_argument('--prune-assets',action='store_true',help='Keep the newest version per platform in the index. Delete retired archives only after a backup rotation and a 24h grace period.')
    args=ap.parse_args()
    api=None
    if args.software_index:
        software=json.loads(args.software_index.read_text(encoding='utf-8-sig'))
    else:
        api=GitHub();release=api.request('releases/latest')
        if release['tag_name']==TAG or release.get('draft') or release.get('prerelease'):raise ValueError('Latest must be a stable software release')
        software=dict(version=release['tag_name'].removeprefix('v'),releaseUrl=release['html_url'],assets=[dict(name=a['name'],url=a['browser_download_url'],bytes=a['size']) for a in release['assets']])
    if args.publish:
        check_software(software)
    archives=list(args.archives.glob('BE-Core-*.zip')) if args.archives else []
    if not archives and not args.refresh_software:raise ValueError('No resource archives found')
    if args.refresh_software and not args.publish:raise ValueError('--refresh-software requires --publish')
    if args.prune_assets and not args.publish:raise ValueError('--prune-assets requires --publish')
    index=build_index(archives,software)
    if args.publish:
        if args.output.name!='distribution-index.json':raise ValueError('Published index must be named distribution-index.json')
        api=api or GitHub()
        import urllib.error
        try:release=api.request('releases/tags/'+TAG)
        except urllib.error.HTTPError as error:
            if error.code!=404:raise
            if args.refresh_software:raise ValueError('Resource release is not initialized') from error
            release=api.request('releases',dict(tag_name=TAG,name='Game resources',make_latest='false',draft=True,body='Versioned core resources for Windows and Android. Import ZIPs through the application or use automatic resource updates.'))
        existing=list_assets(api,release)
        primary = read_index(api, existing.get(MAIN))
        complete = restorable(primary, existing)
        rotate = complete and not args.skip_index_backup
        backup = None
        if BACKUP in existing and (not complete or (rotate and args.prune_assets)):
            backup = read_index(api, existing[BACKUP])
        if not primary and not backup and (MAIN in existing or BACKUP in existing):
            raise ValueError('No readable distribution index available')
        if args.refresh_software and not primary and not backup:
            raise ValueError('Published distribution index is unavailable')
        source = MAIN if primary else BACKUP if backup else None
        if not complete and backup:
            print('Consulting ' + BACKUP + ' for missing resource platforms.', flush=True)
        merge_resources(index, primary, backup, existing)
        if args.prune_assets:
            prune_superseded(index, {e['asset'] for e in index['resources']})
            overshot=sorted({archive.name for archive in archives}-{e['asset'] for e in index['resources']})
            if overshot:
                raise ValueError('Pruning would discard a requested archive; check its version: '+', '.join(overshot))
        for archive in archives:
            if archive.name in existing:
                published=existing[archive.name]
                if published.get('state','uploaded')!='uploaded':
                    raise ValueError('Published archive incomplete: '+archive.name)
                # GitHub stores a SHA-256 for every asset it accepted, so the
                # reuse check costs nothing: compare that digest instead of
                # downloading the archive back only to diff it locally.
                if published.get('digest'):
                    if published['digest']!=asset_digest(archive):raise ValueError('Published archive differs; increment revision: '+archive.name)
                elif published['size']!=archive.stat().st_size:
                    raise ValueError('Published archive differs; increment revision: '+archive.name)
                else:
                    print('Published archive carries no digest; only its size was compared: '+archive.name,flush=True)
                print('Reusing published archive: '+archive.name,flush=True)
            else:
                api.upload(release, archive)
    write_if_changed(args.output,json.dumps(index,ensure_ascii=False,indent=2)+'\n')
    if args.publish:
        retired = switch_index(api, release, existing, args.output, source, primary if rotate else None,
                               retain_retired=bool(args.prune_assets and backup))
        if args.prune_assets:
            try:
                prune_archives(api, release, existing, index, primary, retired)
            except (OSError,RuntimeError,ValueError) as error:
                print(f'Index published, archive cleanup incomplete: {error}',flush=True)
    print(json.dumps(dict(index=str(args.output),resources=len(index['resources']),published=args.publish)))

if __name__=='__main__':main()
