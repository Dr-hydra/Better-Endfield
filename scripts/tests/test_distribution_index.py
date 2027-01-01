import json
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'scripts'))
import PublishResourceRelease as publish

def core(platform, version='1.7.2.1'):
    return dict(packageType='core',platform=platform,version=version,asset=f'BE-Core-{platform.title()}-{version}.zip')


def index_bytes(resources):
    index=publish.build_index([],{'version':'4.4.4'})
    index['resources']=resources
    index['generatedAtUtc']='2020-01-01T00:00:00Z'
    return json.dumps(index).encode()


class FakeRelease:
    def __init__(self, resources):
        self.assets={}
        self.next_id=0
        self.events=[]
        self.fail=None
        self.fail_after=None
        self.corrupt_stage=False
        self.corrupt_promoted=False
        self.corrupt_backup=False
        for entry in resources:
            self.add(entry['asset'],b'zip')
        self.add(publish.MAIN,index_bytes(resources))

    def add(self,name,data):
        assert name not in self.assets
        self.next_id+=1
        asset=dict(name=name,id=self.next_id,size=len(data),created_at='2020-01-01T00:00:00Z')
        self.assets[name]=(asset,data)
        return asset

    def event(self, event):
        self.events.append(event)
        if event==self.fail:
            self.fail=None
            raise OSError('fixture '+event)

    def request(self,path,data=None,method=None):
        if path=='releases/tags/game-resources':
            return {'id':42}
        if path.startswith('releases/42/assets?'):
            return [asset.copy() for asset,_ in self.assets.values()]
        if path=='releases/42' and method=='PATCH':
            self.event('publish')
            return
        assert path.startswith('releases/assets/')
        key=int(path.rsplit('/',1)[1])
        old=next(name for name,(asset,_) in self.assets.items() if asset['id']==key)
        if method=='DELETE':
            self.event('delete '+old)
            del self.assets[old]
            return
        assert method=='PATCH'
        name=data['name']
        assert name not in self.assets
        event='rename '+name
        self.event(event)
        asset,content=self.assets.pop(old)
        renamed=dict(asset,name=name)
        self.assets[name]=(renamed,content)
        if self.fail_after==event:
            self.fail_after=None
            raise OSError('response lost')
        return renamed

    def upload(self,release,path):
        self.event('upload')
        return self.add(path.name,path.read_bytes())

    def download(self,asset):
        self.event('read '+asset['name'])
        if self.corrupt_backup and asset['name'] == publish.BACKUP and 'rename '+publish.MAIN in self.events:
            return b'bad backup'
        if self.corrupt_stage and 'next-' in asset['name']:
            return b'bad stage'
        if self.corrupt_promoted and asset['name']==publish.MAIN and 'rename '+publish.MAIN in self.events:
            return b'bad promoted'
        return self.assets[asset['name']][1]


class DistributionTests(unittest.TestCase):
    def refresh(self,api,version='4.4.5',extra=(),prune=True,archives=()):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary)
            software=root/'software.json'
            software.write_text(json.dumps({'version':version}),encoding='utf-8')
            output=root/publish.MAIN
            argv=['publish','--refresh-software','--publish',
                  '--software-index',str(software),'--output',str(output),*extra]
            if prune:
                argv.append('--prune-assets')
            if archives:
                argv.extend(['--archives', str(root)])
                for entry in archives:
                    manifest = dict(schemaVersion=1,kind='betterendfield-resource-pack',packageType='core',
                                    platform=entry['platform'],version=entry['version'],
                                    gameVersion=entry['version'].rsplit('.',1)[0],files={'model/a.json':2})
                    with zipfile.ZipFile(root / entry['asset'],'w') as z:
                        z.writestr('manifest.json',json.dumps(manifest))
                        z.writestr('model/a.json','{}')
            with patch.object(publish,'GitHub',return_value=api), patch.object(sys,'argv',argv):
                publish.main()
                self.assertEqual(api.assets[publish.MAIN][1],output.read_bytes())
                return json.loads(output.read_bytes())

    def test_refresh_legacy_index_keeps_core_and_does_not_delete_retired_archives(self):
        required=[core('windows'),core('android')]
        retired=dict(packageType='preview',platform='android',version='1.7.2.1',asset='BE-Preview-Android-1.7.2.1.zip')
        for resources in (required,required+[retired],required[:1]+[retired]):
            with self.subTest(resources=resources):
                api=FakeRelease(resources)
                if len(resources)==2 and retired in resources:
                    with self.assertRaisesRegex(ValueError,'Windows and Android core'):
                        self.refresh(api)
                    self.assertNotIn('upload',api.events)
                    continue
                index=self.refresh(api)
                self.assertEqual(index['software']['version'],'4.4.5')
                self.assertEqual(index['resources'],required)
                self.assertEqual(api.assets[publish.BACKUP][1],index_bytes(resources))
                self.assertTrue(all(entry['asset'] in api.assets for entry in resources))

    def test_preview_software_never_reaches_the_index(self):
        api=FakeRelease([core('windows'),core('android')])
        with self.assertRaisesRegex(ValueError,'stable software'):
            self.refresh(api,version='4.4.7-pre.1')
        self.assertEqual(api.events,[])

        base = 'https://github.com/Dr-hydra/Better-Endfield/releases/tag/'
        for tag in ('v4.4.7-pre.1', '4.4.8', 'v4.4.7%2Drc.1'):
            with self.assertRaisesRegex(ValueError, 'URL tag'):
                publish.check_software(dict(version='4.4.7', releaseUrl=base + tag))
        for url in (base+'v4.4.7', base+'4.4.7?plain=1', 'https://mirror.example/builds/preview-path',
                    'https://downloads.example/installer.exe'):
            publish.check_software(dict(version='4.4.7', releaseUrl=url))

    def test_replacement_failure_restores_index_and_preserves_references(self):
        resources=[core('windows'),core('android'),core('windows','1.7.2.2')]
        for failure in ('upload','rename '+publish.BACKUP,'rename '+publish.MAIN,'publish','response lost'):
            with self.subTest(failure=failure):
                api=FakeRelease(resources)
                api.add(publish.BACKUP,index_bytes(resources[:2]))
                if failure=='response lost':
                    api.fail_after='rename '+publish.MAIN
                else:
                    api.fail=failure
                before=api.assets.copy()
                with self.assertRaises(OSError):
                    self.refresh(api)
                self.assertEqual(api.assets,before)

    def test_broken_index_readback_never_discards_the_previous_version(self):
        resources=[core('windows'),core('android')]
        for stage in ('staged', 'promoted', 'backup'):
            with self.subTest(stage=stage):
                api=FakeRelease(resources)
                before=api.assets.copy()
                api.corrupt_promoted=stage=='promoted'
                api.corrupt_stage=stage=='staged'
                api.corrupt_backup=stage=='backup'
                with self.assertRaisesRegex(ValueError,'Staged|readback'):
                    self.refresh(api)
                self.assertEqual(api.assets,before)
                self.assertNotIn('publish',api.events)

    def test_backup_recovery_and_explicit_skip_backup(self):
        resources=[core('windows'),core('android')]
        for skip,payload in ((False,b'broken'),(False,index_bytes(resources[:1])),(True,None)):
            with self.subTest(skip=skip,payload=payload):
                api=FakeRelease(resources)
                backup=api.add(publish.BACKUP,index_bytes(resources))
                if not skip:
                    api.assets[publish.MAIN]=(api.assets[publish.MAIN][0],payload)
                self.refresh(api,extra=['--skip-index-backup'] if skip else [])
                self.assertEqual(api.assets[publish.BACKUP],(backup,index_bytes(resources)))

        # An incoming Android build cannot make the old Windows-only main
        # usable as a rollback point. Preserve the independently complete backup.
        windows = core('windows', '1.7.2.2')
        android = core('android', '1.7.2.2')
        for incoming in ([], [android]):
            with self.subTest(incoming=incoming):
                api = FakeRelease([windows])
                for old in resources:
                    api.add(old['asset'], b'zip')
                backup = api.add(publish.BACKUP, index_bytes(resources))
                index = self.refresh(api, archives=incoming)
                self.assertEqual([e['asset'] for e in index['resources']],
                                 [windows['asset'], (android if incoming else resources[1])['asset']])
                self.assertEqual(api.assets[publish.BACKUP], (backup, index_bytes(resources)))

    def test_missing_history_does_not_block_an_update_or_hide_a_missing_current_package(self):
        old = core('windows')
        current = core('windows','1.7.2.2')
        android = core('android')
        for prune in (False, True):
            with self.subTest(prune=prune):
                api = FakeRelease([old, current, android])
                del api.assets[old['asset']]
                index = self.refresh(api, prune=prune)
                self.assertEqual(index['resources'], [current, android])
                self.assertFalse(any(event.startswith('delete BE-Core-') for event in api.events))

                api = FakeRelease([old, current, android])
                del api.assets[current['asset']]
                api.add(publish.BACKUP, index_bytes([old, android]))
                before = api.assets.copy()
                with self.assertRaisesRegex(ValueError, 'Missing current resource archive'):
                    self.refresh(api, prune=prune)
                self.assertEqual(api.assets, before)
                self.assertNotIn('upload', api.events)

    def test_failure_writing_local_index_does_not_switch_or_delete_assets(self):
        api=FakeRelease([core('windows'),core('android'),core('windows','1.7.2.2')])
        before=api.assets.copy()
        with patch.object(publish,'write_if_changed',side_effect=OSError("disk full")),self.assertRaises(OSError):
            self.refresh(api)
        self.assertEqual(api.assets,before)
        self.assertEqual(api.events,['read '+publish.MAIN])

    def test_prune_only_retired_verified_archives_after_readback(self):
        stale=core('windows','1.6.1.1')
        previous=[core('windows'),core('android')]
        newer=core('windows','1.7.2.2')
        for recent in (False,True):
            with self.subTest(recent=recent):
                api=FakeRelease([*previous,newer])
                api.add(publish.BACKUP,index_bytes([stale,*previous]))
                api.add(stale['asset'],b'old')
                if recent:
                    api.assets[publish.MAIN][0]['created_at']=publish.datetime.now(publish.timezone.utc).isoformat()
                self.refresh(api)
                self.assertEqual(stale['asset'] in api.assets,recent)
                self.assertTrue(all(e['asset'] in api.assets for e in [*previous,newer]))
                self.assertEqual(api.assets[publish.BACKUP][1],index_bytes([*previous,newer]))
                if not recent:
                    self.assertGreater(api.events.index('delete '+stale['asset']),api.events.index('publish'))
                    continue
                retired, = (name for name in api.assets if publish.RETIRED.fullmatch(name))
                self.refresh(api, prune=False)
                self.assertIn(stale['asset'], api.assets)
                self.assertIn(retired, api.assets)
                # Advance the grace period without requiring a real clock or network.
                archived, content = api.assets.pop(retired)
                elapsed = 'distribution-index.retired-20200101T000000Z-' + retired.rsplit('-', 1)[1]
                api.assets[elapsed] = (dict(archived, name=elapsed), content)
                api.add('distribution-index.old-unresolved.json', content)
                self.refresh(api)
                self.assertNotIn(stale['asset'], api.assets)
                self.assertNotIn(elapsed, api.assets)
                self.assertIn('distribution-index.old-unresolved.json', api.assets)

    def test_archive_identity_and_inventory(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary);archive=root/'BE-Core-Windows-1.6.3.2.zip'
            manifest=dict(schemaVersion=1,kind='betterendfield-resource-pack',packageType='core',platform='windows',version='1.6.3.2',gameVersion='1.6.3',files={'model/a.json':2})
            with zipfile.ZipFile(archive,'w') as z:z.writestr('manifest.json',json.dumps(manifest));z.writestr('model/a.json','{}')
            index=publish.build_index([archive],{'version':'4.1.3'})
            entry=index['resources'][0]
            self.assertEqual(entry['bytes'],archive.stat().st_size)
            self.assertEqual(entry['expandedBytes'],2)
            self.assertFalse(entry['optional'])
            self.assertNotIn('sha256',entry)
            with self.assertRaisesRegex(ValueError,'Duplicate'):publish.build_index([archive,archive],{})
            wrong=root/'BE-Core-Windows-2.0.0.1.zip';archive.rename(wrong)
            with self.assertRaisesRegex(ValueError,'Expected archive'):publish.build_index([wrong],{})

    def test_traversal_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            path=Path(temporary)/'BE-Core-Windows-1.6.3.2.zip'
            with zipfile.ZipFile(path,'w') as z:z.writestr('../escape','x')
            with self.assertRaisesRegex(ValueError,'Invalid resource path'):publish.build_index([path],{})

if __name__=='__main__':unittest.main()
