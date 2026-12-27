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

class DistributionTests(unittest.TestCase):
    def test_refresh_legacy_index_keeps_core_and_does_not_delete_retired_archives(self):
        core = [dict(packageType='core',platform=p,version='1.7.2.1',asset=f'BE-Core-{p.title()}-1.7.2.1.zip')
                for p in ('windows','android')]
        retired = dict(packageType='preview',platform='android',version='1.7.2.1',asset='BE-Preview-Android-1.7.2.1.zip')
        for resources in (core, core+[retired], core[:1]+[retired]):
            with self.subTest(resources=resources), tempfile.TemporaryDirectory() as temporary:
                root=Path(temporary)
                software=root/'software.json'
                software.write_text('{"version":"4.4.5"}',encoding='utf-8')
                output=root/'distribution-index.json'
                old=publish.build_index([],{'version':'4.4.4'})
                old['resources']=resources
                assets=[dict(name=e['asset'],id=i+1) for i,e in enumerate(resources)]
                assets.append(dict(name=output.name,id=10,browser_download_url='fixture'))
                argv=['publish','--refresh-software','--publish','--prune-assets',
                      '--software-index',str(software),'--output',str(output)]
                with patch.object(publish,'GitHub') as client, patch.object(sys,'argv',argv):
                    api=client.return_value
                    api.request.side_effect=[{'id':42},assets,None,None]
                    api.download.return_value=json.dumps(old).encode()
                    if len(core) != sum(e['packageType']=='core' for e in resources):
                        with self.assertRaisesRegex(ValueError,'Windows and Android core'):publish.main()
                        api.upload.assert_not_called()
                        continue
                    publish.main()
                    index=json.loads(output.read_text(encoding='utf-8'))
                    self.assertEqual(index['software']['version'],'4.4.5')
                    self.assertEqual(index['resources'],core)
                    self.assertEqual([call.args[0] for call in api.request.call_args_list
                                      if call.kwargs.get('method') == 'DELETE'],['releases/assets/10'])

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
