import importlib.util
from pathlib import Path
import tempfile
import unittest

SPEC=importlib.util.spec_from_file_location('resource_packs',Path(__file__).resolve().parents[1]/'BuildResourcePacks.py')
packs=importlib.util.module_from_spec(SPEC);SPEC.loader.exec_module(packs)

class ResourcePackTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.source=self.root/'source';self.source.write_bytes(b'ab')
    def stage(self,version='1.6.3.1'):
        return packs.stage(self.root/'out','windows',version,{'model/data.json':self.source},{'fixture':True})
    def test_inventory_and_idempotent_staging(self):
        target=self.stage();self.assertEqual(packs.verify(target)['files'],{'model/data.json':2});self.assertEqual(self.stage(),target)
    def test_same_length_change_requires_new_revision(self):
        original=self.stage();self.source.write_bytes(b'cd')
        with self.assertRaisesRegex(ValueError,'increment'):self.stage()
        self.assertEqual((original/'model/data.json').read_bytes(),b'ab');self.assertEqual((self.stage('1.6.3.2')/'model/data.json').read_bytes(),b'cd')
    def test_truncation_is_rejected(self):
        target=self.stage();(target/'model/data.json').write_bytes(b'a')
        with self.assertRaises(ValueError):packs.verify(target)
    def test_unlisted_file_is_rejected(self):
        target=self.stage();(target/'extra').write_bytes(b'x')
        with self.assertRaises(ValueError):packs.verify(target)
    def test_unsafe_paths_are_rejected(self):
        for name in ('../a','/a','C:/a','a//b','a/./b','a'+chr(92)+'b'):
            with self.subTest(name=name),self.assertRaises(ValueError):packs.relative(name)
    def test_four_numeric_components_required(self):
        for value in ('1.6.3','1x6x3x1','1.6.3.-1','v1.6.3.1'):
            with self.subTest(version=value),self.assertRaises(ValueError):self.stage(value)
    def test_mark_bundled_prunes_stale_core_siblings(self):
        old=self.stage('1.6.3.1');current=self.stage('1.6.3.2')
        packs.mark_bundled(current)
        self.assertFalse(old.exists())
        self.assertTrue(current.exists())
        lines=(current.parent/'.bundled').read_text(encoding='utf-8').splitlines()
        self.assertEqual(lines[0],'1.6.3.2')
        self.assertTrue(len(lines)>=2 and len(lines[1])==32)
    def test_non_core_manifest_is_rejected(self):
        target=self.stage()
        manifest=packs.read(target/'manifest.json')
        manifest['packageType']='preview'
        packs.write(target/'manifest.json',manifest)
        with self.assertRaisesRegex(ValueError,'Unsupported resource manifest'):packs.verify(target)

if __name__=='__main__':unittest.main()
