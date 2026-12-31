"""Next installation/ABI identity and archive boundary regressions."""
from pathlib import Path
import hashlib,json,os,re,shutil,subprocess,unittest,xml.etree.ElementTree as ET
ROOT=Path(__file__).resolve().parents[2]

class NextIdentityTests(unittest.TestCase):
    def test_archive_not_linked_to_production(self):
        for relative in ['native/CMakeLists.txt','android/app/src/main/cpp/CMakeLists.txt','ui/BetterEndfieldNext.Wpf/BetterEndfieldNext.Wpf.vbproj']:
            self.assertNotIn('retired-before-next',(ROOT/relative).read_text(encoding='utf-8'))
        self.assertFalse((ROOT/'native/modules/camera/first_person_runtime.inc').exists())

    @unittest.skipUnless(os.getenv('BE_CHECK_LEGACY_ARCHIVE') == '1', 'Optional historical archive verification is not selected')
    def test_local_archive_preserves_source(self):
        archive=ROOT/'legacy/retired-before-next'
        manifest=json.loads((archive/'manifest.json').read_text(encoding='utf-8'))
        for item in manifest['files']:
            with self.subTest(source=item['source']):
                content=(archive/item['archive']).read_bytes()
                self.assertEqual(hashlib.sha256(content).hexdigest(),item['sha256'])

    def test_android_package_and_jni_bindings_match(self):
        gradle=(ROOT/'android/app/build.gradle.kts').read_text(encoding='utf-8')
        package=re.search(r'applicationId = "([^"]+)"',gradle)[1]
        self.assertNotEqual(package,'dev.betterendfield.android')
        source=ROOT/'android/app/src/main/java'/package.replace('.','/')
        self.assertTrue((source/'XposedEntry.java').exists())
        init=(ROOT/'android/app/src/main/resources/META-INF/xposed/java_init.list').read_text().strip()
        self.assertEqual(init,package+'.XposedEntry')
        bridge=(ROOT/'android/app/src/main/cpp/native_bridge.cpp').read_text(encoding='utf-8')
        self.assertIn('"'+package+'.NativeCommandBridge"',bridge)
        installer=(ROOT/'android/app/src/main/cpp/installer/install_jni.cpp').read_text(encoding='utf-8')
        exports=re.findall(r'Java_(\w+)_BemInstaller_\w+',installer)
        self.assertTrue(exports)
        self.assertEqual(set(exports),{package.replace('.','_')})
        manifest=ET.parse(ROOT/'android/app/src/main/AndroidManifest.xml')
        ns='{http://schemas.android.com/apk/res/android}'
        self.assertEqual(manifest.find('application/provider').get(ns+'authorities'),package+'.overlay.settings')

    def test_windows_module_descriptors_match_new_exports(self):
        cmake=(ROOT/'native/CMakeLists.txt').read_text(encoding='utf-8')
        for descriptor in (ROOT/'native/modules').glob('*/*.module.ini'):
            fields=dict(line.split('=',1) for line in descriptor.read_text(encoding='utf-8').splitlines() if '=' in line)
            with self.subTest(module=fields['id']):
                self.assertTrue(fields['id'].startswith('betterendfieldnext.'))
                self.assertEqual(fields['api'],'BetterEndfieldNext_GetModuleApiV2')
                self.assertTrue(fields['library'].startswith('BetterEndfieldNext.'))
                self.assertIn(fields['library'].removesuffix('.dll'),cmake)

    def test_retired_runtime_is_not_built_and_workshop_is_private(self):
        # FeatureSearch and the shared RPC suite exercise the real navigation routes.
        for relative in ('native/CMakeLists.txt','android/app/src/main/cpp/CMakeLists.txt'):
            self.assertNotIn('third_party_modules',(ROOT/relative).read_text(encoding='utf-8'))
        self.assertFalse((ROOT/'native/shared/third_party_modules/third_party_host.cpp').exists())
        manifest=ET.parse(ROOT/'android/app/src/main/AndroidManifest.xml')
        ns='{http://schemas.android.com/apk/res/android}'
        activities={node.get(ns+'name',''):node for node in manifest.iter('activity')}
        self.assertEqual(activities['.WorkshopActivity'].get(ns+'exported'), 'false')
        self.assertFalse(any('ThirdParty' in name for name in activities))

    def test_new_signing_pins_are_distinct(self):
        policy=json.loads((ROOT/'config/workspace.defaults.json').read_text(encoding='utf-8-sig'))
        self.assertNotEqual(policy['android_signing']['certificate_sha256'],'6f15740248d1d25551bb47967dd50855c18cc102dd9bf1fc3ecc8f3dd25473cf')
        self.assertRegex(policy['android_signing']['certificate_sha256'],r'^[a-f0-9]{64}$')
        self.assertRegex(policy['windows_signing']['certificate_sha256'],r'^[a-f0-9]{64}$')
        self.assertNotEqual(policy['android_signing']['certificate_sha256'],policy['windows_signing']['certificate_sha256'])

    @unittest.skipUnless((ROOT/'.git').exists() and shutil.which('git'), 'Private file ignores require a Git checkout')
    def test_signing_property_files_are_ignored(self):
        policy=json.loads((ROOT/'config/workspace.defaults.json').read_text(encoding='utf-8-sig'))
        for key in ('android_signing','windows_signing'):
            path=policy[key]['properties_file']
            with self.subTest(path=path):
                result=subprocess.run(['git','check-ignore','--no-index','-v','--',path],
                                      cwd=ROOT,env=os.environ.copy(),capture_output=True,text=True)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertTrue(result.stdout.startswith('.gitignore:'),result.stdout)

if __name__=='__main__':unittest.main()
