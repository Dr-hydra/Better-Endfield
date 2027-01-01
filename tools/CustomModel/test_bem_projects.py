import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import bem_projects as projects
import bem_v1 as bem
from bem_tool import main
from test_bem_v1 import fixture


class ProjectTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.root = Path(self.temp.name)
        self.one = self.root/'one.bem'; self.two = self.root/'two.bem'
        b = fixture(); b.write(self.one); b.m['package_id'] = 'test.second'; b.write(self.two)
    def tearDown(self): self.temp.cleanup()
    def test_unpack_pack_roundtrip(self):
        out = self.root/'editable'; projects.unpack(self.one, out)
        repacked = self.root/'repacked.bem'; projects.pack_project(out/'project.json', repacked)
        self.assertEqual(bem.read_package(self.one), bem.read_package(repacked))
        with self.assertRaises(ValueError): projects.unpack(self.two, out)
    def test_project_edit_and_path_escape(self):
        out = self.root/'project'; projects.unpack(self.one, out)
        path = out/'project.json'; p = bem.load_json(path)
        p['manifest']['appearances'][0]['name'] = '已编辑'
        path.write_text(json.dumps(p), encoding='utf-8')
        projects.pack_project(path, self.root/'edit.bem')
        self.assertEqual(bem.read_package(self.root/'edit.bem')[0]['appearances'][0]['name'], '已编辑')
        p['payload_files'][0] = '../one.bem'; path.write_text(json.dumps(p), encoding='utf-8')
        with self.assertRaises(ValueError): projects.pack_project(path, self.root/'rejected.bem')
    def test_pack_accepts_project_directory(self):
        out = self.root/'editable'; projects.unpack(self.one, out)
        from_dir = self.root/'from-dir.bem'; from_file = self.root/'from-file.bem'
        projects.pack_project(out, from_dir)
        projects.pack_project(out/'project.json', from_file)
        self.assertEqual(from_dir.read_bytes(), from_file.read_bytes())
        self.assertEqual(bem.read_package(from_dir), bem.read_package(self.one))
    def test_pack_reports_unusable_project_input(self):
        empty = self.root/'empty'; empty.mkdir()
        with self.assertRaisesRegex(ValueError, 'contains no project.json'):
            projects.pack_project(empty, self.root/'missing.bem')
        with self.assertRaisesRegex(ValueError, 'does not exist'):
            projects.pack_project(self.root/'nowhere', self.root/'missing.bem')
        binary = self.root/'binary.bem'; binary.write_bytes(b'\x00\xff\xfe not json')
        with self.assertRaisesRegex(ValueError, 'not readable JSON'):
            projects.pack_project(binary, self.root/'missing.bem')
    def test_bundle_stored_members_and_stage(self):
        zip = self.root/'collection.zip'; projects.bundle([self.one,self.two], zip)
        with zipfile.ZipFile(zip) as z:
            self.assertTrue(all(i.compress_type == zipfile.ZIP_STORED for i in z.infolist()))
        out = self.root/'staged'; result = projects.unpack(zip, out)
        self.assertEqual(len(result['packages']),2); self.assertFalse(result['issues'])
        for p in result['packages']: projects.validated(out/p['file'])
    def test_bad_member_does_not_discard_good_package(self):
        zip = self.root/'mixed.zip'
        with zipfile.ZipFile(zip,'w',zipfile.ZIP_DEFLATED) as z:
            z.write(self.one,'subfolder/valid.bem'); z.writestr('bad.bem',b'bad'); z.writestr('readme.txt','information')
        result = projects.inspect_bundle(zip)
        self.assertEqual(len(result['packages']),1); self.assertEqual(len(result['issues']),1)
        self.assertTrue(result['partial']); self.assertEqual(result['ignored_entries'],1)
    def test_duplicate_id_all_competing_members_refused(self):
        zip = self.root/'duplicate.zip'
        with zipfile.ZipFile(zip,'w') as z:
            z.write(self.one,'a.bem'); z.write(self.one,'b.bem'); z.write(self.two,'other.bem')
        result = projects.inspect_bundle(zip)
        self.assertEqual([p['package']['package_id'] for p in result['packages']],['test.second'])
        self.assertEqual(len(result['issues']),2)
    def test_unsafe_paths_and_no_recursive_archives(self):
        zip = self.root/'unsafe.zip'
        with zipfile.ZipFile(zip,'w') as z:
            z.writestr('../outside.bem',self.one.read_bytes()); z.writestr('C:/outside.bem',self.one.read_bytes()); z.writestr('nested.zip',self.one.read_bytes())
        result = projects.inspect_bundle(zip)
        self.assertEqual(result['packages'],[]); self.assertEqual(len(result['issues']),2)
        self.assertFalse((self.root.parent/'outside.bem').exists())
    def test_failed_bundle_preserves_existing_output(self):
        out = self.root/'collection.zip'; out.write_bytes(b'previous')
        with self.assertRaises(ValueError): projects.bundle([self.one,self.one],out)
        self.assertEqual(out.read_bytes(),b'previous')
    def test_cli_version_reports_and_report_collision(self):
        zip = self.root/'collection.zip'
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(main(['bundle',str(self.one),str(self.two),'-o',str(zip)]),0)
            report = self.root/'report.json'
            self.assertEqual(main(['inspect',str(zip),'--report',str(report)]),0)
            self.assertEqual(json.loads(report.read_text(encoding='utf-8'))['format'],'BEM-ZIP')
            before = self.one.read_bytes()
            self.assertEqual(main(['inspect',str(self.one),'--report',str(self.one)]),2)
            self.assertEqual(before,self.one.read_bytes())
            ui = self.root / 'ui'
            ui.mkdir()
            page = ui / 'index.html'
            page.write_bytes(b'source')
            self.assertEqual(main(['pack-zip', str(self.one), '-o', str(zip), '--ui', str(ui),
                                   '--report', str(page)]), 2)
            self.assertEqual(page.read_bytes(), b'source')
            missing = self.root / 'missing.bem'
            self.assertEqual(main(['validate', str(missing), '--report', str(report)]), 2)
            self.assertFalse(json.loads(report.read_text(encoding='utf-8'))['success'])


class ZipPackageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.root = Path(self.temp.name)
        self.source = self.root/'model.bem'; fixture().write(self.source)
    def tearDown(self): self.temp.cleanup()

    def test_pack_zip_roundtrip_is_byte_identical(self):
        package = self.root/'model.zip'
        report = projects.pack_zip(self.source, package)
        self.assertEqual(report['format'], 'BEM-ZIP-PACKAGE')
        self.assertEqual(report['payload_count'], len(bem.read_package(self.source)[1]))
        self.assertTrue(projects.has_package_manifest(package))
        previous = self.root / 'existing.zip'
        previous.write_bytes(b'previous output')
        with patch.object(projects, 'read_zip_package', side_effect=ValueError('readback failed')):
            with self.assertRaisesRegex(ValueError, 'readback failed'):
                projects.pack_zip(self.source, previous)
        self.assertEqual(previous.read_bytes(), b'previous output')
        self.assertFalse(list(self.root.glob('.bem-package-*')))
        read = projects.read_zip_package(package)
        self.assertEqual(read['prefix'], '')
        self.assertEqual(read['manifest']['format_version'], '1.0')
        # The package must survive a trip through an editable project unchanged.
        project = self.root/'project'
        rename = projects.os.rename
        busy = PermissionError("temporary sharing violation")
        busy.winerror = 32
        attempts = []

        def rename_once_available(source, target):
            attempts.append(target)
            if len(attempts) == 1:
                raise busy
            return rename(source, target)

        with patch.object(projects.os, 'rename', side_effect=rename_once_available):
            projects.unpack(package, project)
        self.assertGreaterEqual(len(attempts), 2)
        rebuilt = self.root/'rebuilt.bem'; projects.pack_project(project/'project.json', rebuilt)
        self.assertEqual(self.source.read_bytes(), rebuilt.read_bytes())

    def test_zip_budget_preflight_and_repairable_geometry(self):
        package = self.root / 'model.zip'
        projects.pack_zip(self.source, package)
        with patch.object(projects, 'ZIP_MANIFEST_LIMIT', 1), patch.object(zipfile.ZipFile, 'read',
                side_effect=AssertionError('read oversized manifest')):
            with self.assertRaisesRegex(ValueError, 'Manifest exceeds'):
                projects.read_zip_package(package)
        original_read = zipfile.ZipFile.read
        def only_manifest(archive, entry):
            self.assertEqual(entry.filename, 'manifest.json')
            return original_read(archive, entry)
        with patch.object(projects, 'MAX_PACKAGE', 1), patch.object(zipfile.ZipFile, 'read', only_manifest):
            with self.assertRaisesRegex(ValueError, 'ZIP payloads exceed'):
                projects.read_zip_package(package)
        invalid = self.root / 'invalid.zip'
        with zipfile.ZipFile(package) as src, zipfile.ZipFile(invalid, 'w') as dst:
            manifest = json.loads(src.read('manifest.json'))
            index = manifest['meshes'][0]['indices']
            for entry in src.infolist():
                data = src.read(entry)
                if entry.filename == f'payloads/{index:04d}.bin':
                    data = b'\xff' * len(data)
                dst.writestr(entry, data)
            dst.writestr(f'{index}.bin', b'alias')
        out = self.root / 'invalid.bem'
        with self.assertRaisesRegex(ValueError, 'Index outside vertices'):
            projects.import_zip(invalid, out)
        self.assertFalse(out.exists())
        report = projects.unpack(invalid, self.root / 'repair')
        self.assertFalse(report['conversion_ready'])
        self.assertEqual({issue['code'] for issue in report['issues']}, {'GEOMETRY', 'PAYLOAD_ALIAS'})
        self.assertTrue((self.root / 'repair/project.json').exists())

    def test_package_assets_across_containers(self):
        import base64
        from test_bem_v11 import fixture as composable
        png = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=')
        for minor, builder in enumerate((fixture(), composable())):
            with self.subTest(minor=minor):
                root = self.root/str(minor); root.mkdir()
                builder.write(root/'original.bem')
                projects.unpack(root/'original.bem', root/'source')
                project = root/'source'
                (project/'preview.png').write_bytes(png)
                (project/'ui/assets').mkdir(parents=True)
                (project/'ui/index.html').write_text('<script src="./assets/main.js"></script>')
                (project/'ui/assets/main.js').write_text('bem.getState()')
                filename = project/'project.json'
                config = json.loads(filename.read_text(encoding='utf8'))
                config.update(preview='preview.png', ui='ui')
                filename.write_text(json.dumps(config), encoding='utf8')
                binary = root/'new.bem'
                projects.pack_project(project, binary)
                self.assertEqual(bem.package_minor(binary), minor)
                m, data = bem.read_package(binary)
                self.assertEqual(m['required_capabilities'], builder.m['required_capabilities'])
                self.assertEqual(data[m['preview']], png)
                self.assertEqual(data[m['ui']][:2], b'PK')
                projects.extract_assets(binary, root/'installed')
                self.assertEqual((root/'installed/ui/assets/main.js').read_text(), 'bem.getState()')
                self.assertFalse((root/'installed/payloads').exists())
                zipped = root/'model.zip'
                projects.pack_zip(binary, zipped)
                with zipfile.ZipFile(zipped) as z:
                    manifest = json.loads(z.read('manifest.json'))
                    self.assertNotIn('preview', manifest)
                    self.assertNotIn('ui', manifest)
                    self.assertEqual(z.read('preview.png'), png)
                    self.assertEqual(z.read('ui/assets/main.js'), b'bem.getState()')
                projects.import_zip(zipped, root/'import.bem')
                self.assertEqual(binary.read_bytes(), (root/'import.bem').read_bytes())
                projects.unpack(zipped, root/'editable')
                projects.pack_project(root/'editable', root/'repacked.bem')
                self.assertEqual(binary.read_bytes(), (root/'repacked.bem').read_bytes())

    def test_asset_rejections_and_remapping(self):
        from test_bem_v11 import fixture as composable
        import bem_assets
        for builder in (fixture(), composable()):
            m = builder.m
            entry = m['appearances'][0] if 'appearances' in m else m['option_groups'][0]['choices'][0]
            entry['preview'] = 0
            with self.assertRaisesRegex(ValueError, 'preview'):
                builder.write(self.root/'old.bem')
        builder = fixture()
        builder.m['preview'] = 0
        with self.assertRaisesRegex(ValueError, 'PNG'):
            builder.write(self.root/'bad.bem')
        del builder.m['preview']
        builder.payloads.append(builder.payloads[0])
        builder.m['ui'] = len(builder.payloads)
        builder.payloads.append(bem_assets.encode_ui({'index.html': b'page'}))
        builder.write(self.root/'dedup.bem')
        m, payloads = bem.read_package(self.root/'dedup.bem')
        self.assertLess(m['ui'], builder.m['ui'])
        self.assertEqual(bem_assets.decode_ui(payloads[m['ui']]), {'index.html': b'page'})
        for invalid in ('../outside.js', 'C:/absolute.js', '/root.js', 'file:stream', 'INDEX.html'):
            with self.assertRaises(ValueError):
                bem_assets.decode_ui(bem_assets.encode_ui({'index.html': b'page', invalid: b'bad'}))
        with self.assertRaisesRegex(ValueError, 'index.html'):
            bem_assets.decode_ui(bem_assets.encode_ui({'ui/index.html': b'page'}))

    def test_wrapper_folder_is_unwrapped(self):
        inner = self.root/'model.zip'; projects.pack_zip(self.source, inner)
        wrapped = self.root/'wrapped.zip'
        with zipfile.ZipFile(inner) as src, zipfile.ZipFile(wrapped, 'w') as dst:
            for entry in src.infolist():
                dst.writestr('MyModel/' + entry.filename, src.read(entry))
        self.assertTrue(projects.has_package_manifest(wrapped))
        self.assertEqual(projects.read_zip_package(wrapped)['prefix'], 'MyModel/')

    def test_missing_payload_and_bundle_are_rejected(self):
        broken = self.root/'broken.zip'
        with zipfile.ZipFile(broken, 'w') as archive:
            archive.writestr('manifest.json', json.dumps(dict(
                package_id='p', target={}, meshes=[dict(streams=[dict(payload=0)])])))
        with self.assertRaises(ValueError): projects.read_zip_package(broken)
        with zipfile.ZipFile(broken, 'w') as archive:
            archive.writestr('manifest.json', '{"package_id":"a","package_id":"b","target":{}}')
        with self.assertRaisesRegex(ValueError, 'Duplicate JSON key'):
            projects.read_zip_package(broken)
        bundle = self.root/'bundle.zip'; projects.bundle([self.source], bundle)
        self.assertFalse(projects.has_package_manifest(bundle))
        self.assertTrue(projects.has_bem_members(bundle))


if __name__ == '__main__':
    unittest.main()
