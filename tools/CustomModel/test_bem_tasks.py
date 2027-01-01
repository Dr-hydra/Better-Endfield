import contextlib
import copy
import io
import json
from pathlib import Path
import shutil
import struct
import tempfile
import unittest
from unittest.mock import patch

import bem_v1 as bem
import bem_projects
import bem_tasks
from bem_export import prepare_export
from bem_test_support import uses_validator, validate
from bem_tool import convert, main
from test_bem_v1 import fixture
from test_hash_lod_lowering import fixture as source_fixture


class ExportTaskTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def project(self, builder=None):
        builder = builder or fixture()
        root = self.root / 'editable'
        root.mkdir()
        names = []
        for index, raw in enumerate(builder.payloads):
            name = str(index) + '.bin'
            (root / name).write_bytes(raw)
            names.append(name)
        path = root / 'project.json'
        path.write_text(json.dumps(dict(manifest=builder.m, payload_files=names)), encoding='utf-8')
        return path

    @uses_validator
    def test_portable_reopen_repeated_build_and_stable_id(self):
        source = self.project()
        task = self.root / 'character.bemproj.json'
        bem_tasks.new_project(source, task, mode='pack')
        saved = bem.load_json(task)
        self.assertEqual(saved['source'], 'editable/project.json')
        self.assertEqual(saved['package']['id'], 'test.package')
        moved = self.root / 'moved'
        moved.mkdir()
        shutil.move(str(source.parent), moved / 'editable')
        shutil.move(str(task), moved / task.name)
        task = moved / task.name
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(main(['build', str(task)]), 0)
            self.assertEqual(main(['build', str(task)]), 0)
        self.assertTrue((moved / 'reports/build.json').is_file())
        package = moved / 'dist/project.bem'
        self.assertEqual(bem.package_minor(package), 0)
        self.assertEqual(bem.read_package(package)[0]['package_id'], 'test.package')
        self.assertEqual(bem.load_json(task), saved)
        validate(self, package)

    def test_workspace_init_copies_pack_inputs_and_builds(self):
        source = self.project()
        (source.parent/'panel').mkdir()
        (source.parent/'panel/index.html').write_text('<main>controls</main>')
        source.write_text(json.dumps(dict(bem.load_json(source), ui='panel')), encoding='utf8')
        workspace = self.root / 'workspace'
        with contextlib.redirect_stdout(io.StringIO()) as report:
            baseline = 'windows-x64=1.6.2,android-arm64=1.6.3,hotfix=4'
            for target in (workspace / 'export.bemproj.json', workspace / 'project/panel/index.html'):
                self.assertEqual(main(['workspace', 'init', str(workspace), '--source', str(source.parent),
                                       '--mode', 'pack', '--report', str(target)]), 2)
                self.assertFalse(workspace.exists())
            with self.assertRaisesRegex(ValueError, 'inside workspace'):
                bem_tasks.init_workspace(workspace, source, mode='pack', export_output=self.root / 'outside.bem')
            self.assertEqual(main(['workspace', 'init', str(workspace), '--source', str(source.parent), '--mode', 'pack',
                                   '--export-output', str(workspace / 'dist/project.bem'),
                                   '--game-baseline', baseline]), 0, report.getvalue())
            self.assertEqual(main(['build', str(workspace / 'export.bemproj.json')]), 0, report.getvalue())
        for directory in ('source', 'recipe', 'project', 'textures', 'dist', 'reports'):
            self.assertTrue((workspace / directory).is_dir())
        self.assertTrue((workspace / 'project' / 'project.json').is_file())
        self.assertTrue((workspace / 'dist' / 'project.bem').is_file())
        manifest, _ = bem.read_package(workspace/'dist/project.bem')
        self.assertIn('ui', manifest)
        self.assertEqual(manifest['game_baseline'], bem.parse_game_baseline(baseline))

    def test_workspace_separates_same_name_inputs_and_reuses_identical_references(self):
        source = self.project()
        inputs = []
        for name in ('a', 'b'):
            directory = self.root / name
            directory.mkdir()
            path = directory / 'poses.bin'
            path.write_bytes(name.encode())
            inputs.append(path)
        shapes = self.root / 'shape.json'
        frames = [dict(deltas=str(path)) for path in [*inputs, inputs[0]]]
        frames.append(dict(target_positions='pending.json'))
        shapes.write_text(json.dumps(dict(mesh_deformations=[dict(frames=frames)])), encoding='utf8')
        root = self.root / 'isolated'
        result = bem_tasks.init_workspace(root, source, mode='pack', deformations=shapes)
        staged = root / result['project']['deformations']
        copied = bem.load_json(staged)['mesh_deformations'][0]['frames']
        self.assertEqual([issue['code'] for issue in result['issues']], ['MISSING_REFERENCE'])
        self.assertEqual(copied[-1]['target_positions'], 'pending.json')
        paths = [staged.parent / frame['deltas'] for frame in copied[:-1]]
        self.assertNotEqual(paths[0], paths[1])
        self.assertEqual(paths[0], paths[2])
        self.assertEqual([path.read_bytes() for path in paths], [b'a', b'b', b'a'])
        self.assertTrue(all(p.is_relative_to(root) for p in paths))

    def test_workspace_init_refuses_non_empty_target(self):
        source = self.project()
        workspace = self.root / 'workspace'
        workspace.mkdir(); (workspace / 'keep.txt').write_text('keep', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'new or empty'):
            bem_tasks.init_workspace(workspace, source, mode='pack')

    def test_parameters_override_without_modifying_source(self):
        source = self.project()
        original = source.read_bytes()
        task = self.root / 'task.json'
        baseline = 'windows-x64=1.6.0,android-arm64=1.6.1,hotfix=5'
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(main(['new-project', str(source), '-o', str(task), '--mode', 'pack',
                                   '--package-id', 'creator.stable', '--name', '修改名称', '--package-version', '2',
                                   '--game-baseline', baseline]), 0)
        self.assertEqual(bem.load_json(task)['game_baseline'], bem.parse_game_baseline(baseline))
        result = bem_tasks.build_task(bem_tasks.load_task(task))
        self.assertEqual(result['package']['package_id'], 'creator.stable')
        self.assertEqual(result['package']['name'], '修改名称')
        self.assertEqual(result['package']['version'], '2')
        self.assertEqual(source.read_bytes(), original)
        override = baseline.replace('hotfix=5', 'hotfix=7')
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(main(['build', str(task), '--game-baseline', override]), 0)
        self.assertEqual(bem.read_package(result['output'])[0]['game_baseline'], bem.parse_game_baseline(override))
        self.assertEqual(bem.load_json(task)['game_baseline'], bem.parse_game_baseline(baseline))

    def test_project_and_report_cannot_overwrite_inputs(self):
        source = self.project()
        task = self.root / 'task.json'
        bem_tasks.new_project(source, task, mode='pack')
        payload = source.parent / '0.bin'
        before = payload.read_bytes()
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(main(['build', str(task), '--report', str(payload)]), 2)
        self.assertEqual(payload.read_bytes(), before)
        panel = source.parent / 'panel'
        panel.mkdir()
        page = panel / 'index.html'
        page.write_bytes(b'keep')
        source.write_text(json.dumps(dict(bem.load_json(source), ui='panel')), encoding='utf8')
        with contextlib.redirect_stdout(io.StringIO()):
            for command, path in [('pack', source.parent), ('build', task)]:
                opts = ['-o', str(self.root / 'output.bem')] if command == 'pack' else []
                for protected in (payload, page):
                    self.assertEqual(main([command, str(path), *opts, '--report', str(protected)]), 2)
                    self.assertFalse((self.root / 'output.bem').exists())
            original = source.read_bytes()
            source.write_bytes(b'{"broken":')
            self.assertEqual(main(['build', str(task), '--report', str(payload)]), 2)
        self.assertEqual(payload.read_bytes(), before)
        self.assertEqual(page.read_bytes(), b'keep')
        source.write_bytes(original)
        data = bem.load_json(task)
        data['report'] = 'task.json'
        task.write_text(json.dumps(data), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'overwrite'): bem_tasks.load_task(task)

    @uses_validator
    def test_alias_fixed_project_is_upgraded_with_matching_semantics(self):
        builder = fixture()
        builder.m['target']['components'][0]['bone_name_aliases'] = [dict(index=0, resource='world', name='bone0_typo')]
        source = self.project(builder)
        output = self.root / 'alias.bem'
        bem_projects.pack_project(source, output)
        self.assertEqual(bem.package_minor(output), 2)
        manifest, payloads = bem.read_package(output)
        self.assertIn('resource-bone-aliases', manifest['required_capabilities'])
        self.assertNotIn('fixed-appearances', manifest['required_capabilities'])
        import bem_v11
        first = bem_v11.selection_plan(manifest, {'appearance': 'default'})
        second = bem_v11.selection_plan(manifest, {'appearance': 'hidden'})
        self.assertEqual(first['components'][0]['operation'], 'replace')
        self.assertEqual(second['components'][0]['operation'], 'hide')
        draws = manifest['meshes'][0]['draws']
        self.assertEqual(payloads[draws[0]['indices']], struct.pack('<3H', 0, 1, 2))
        validate(self, output)

    def test_alias_reader_does_not_accept_unversioned_fixed_manifest(self):
        builder = fixture()
        builder.m['target']['components'][0]['bone_name_aliases'] = [dict(index=0, resource='world', name='bone0_typo')]
        with self.assertRaisesRegex(ValueError, 'BEM 1.2'): builder.write(self.root / 'broken.bem')

    def conversion(self, float_skin=False):
        source = self.root / 'source'
        profile = source_fixture(source)
        profile['game'] = {'windows-x64': '1.6.3', 'android-arm64': '1.6.4', 'hotfix': 0}
        profile['components']['0']['bone_name_aliases'] = [dict(index=0, resource='world', name='bone0_typo')]
        if float_skin:
            for native in profile['components'].values():
                native['strides'][2] = 32
                native['attributes'][-2:] = [[12, 0, 4, 2], [13, 10, 4, 2]]
            profile['entries']['12345678']['skin'] = 'float32x4_uint32x4'
            profile['entries']['12345678']['input_strides'][2] = 32
            (source / 'Meshes/b.buf').write_bytes(struct.pack('<4f4I', .5, .5, 0, 0, 0, 256, 0, 0) * 3)
            ini = source / 'mod.ini'
            ini.write_text(ini.read_text().replace('[ResourceB]\nstride = 16', '[ResourceB]\nstride = 32'))
        (self.root / 'native.json').write_text(json.dumps(profile), encoding='utf-8')
        recipe = dict(schema=1, package=dict(id='creator.fixed-id', name='测试', author='Test', version='1'),
            game=dict(zip(('windows-x64', 'android-arm64'), ('1.6.3', '1.6.4'))) | dict(hotfix=0),
            target=dict(character_id='chr_test', world_resource='world', ui_resource='ui', profile_id='test', revision='1'),
            appearances=[dict(id='default', name='默认', source='source', format='hash-lod', profile='native.json', ini='mod.ini')])
        path = self.root / 'conversion.recipe.json'
        path.write_text(json.dumps(recipe), encoding='utf-8')
        return source, path

    @uses_validator
    def test_recipe_alias_conversion_matches_native_validator(self):
        source, recipe = self.conversion()
        (self.root/'panel').mkdir()
        (self.root/'panel/index.html').write_text('<main>options</main>')
        recipe.write_text(json.dumps(dict(bem.load_json(recipe), ui='panel')), encoding='utf8')
        task = self.root / 'task.bemproj.json'
        bem_tasks.new_project(source, task, recipe=recipe)
        result = bem_tasks.build_task(bem_tasks.load_task(task))
        self.assertEqual(result['format_version'], '1.2')
        self.assertEqual(result['package']['package_id'], 'creator.fixed-id')
        self.assertIn('ui', bem.read_package(result['output'])[0])
        validate(self, result['output'])

    @uses_validator
    def test_automatic_alias_float_skin_task_keeps_its_generated_id(self):
        from test_component_auto import AutoTests
        source = AutoTests()
        source.setUp()
        self.addCleanup(source.doCleanups)
        native = source.catalog['components']['0']
        native['bone_name_aliases'] = [dict(index=0, resource='world', name='root_typo')]
        native['strides'][2] = 32
        native['attributes'][-2:] = [[12, 0, 4, 2], [13, 10, 4, 2]]
        source.ini = source.ini.replace('[ResourceSkin]\nstride = 12', '[ResourceSkin]\nstride = 32')
        (source.root / 'anything.ini').write_text(source.ini, encoding='utf-8')
        (source.root / 'arbitrary-skin.buf').write_bytes(struct.pack('<4f4I', 1, 0, 0, 0, 0, 0, 0, 0) * 3)
        task = self.root / 'automatic.json'
        bem_tasks.new_project(source.root, task)
        identity = bem.load_json(task)['package']['id']
        with patch('component_auto.catalogs', return_value=[source.catalog]):
            for _ in range(2):
                result = bem_tasks.build_task(bem_tasks.load_task(task))
                self.assertEqual(result['format_version'], '1.2')
                self.assertEqual(result['package']['package_id'], identity)
                validate(self, result['output'])

    @uses_validator
    def test_float_skin_conversion_is_native_v12(self):
        source, recipe = self.conversion(float_skin=True)
        output = self.root / 'float.bem'
        result = convert(source, recipe, output)
        self.assertEqual(result['format_version'], '1.2')
        manifest, payloads = bem.read_package(output)
        skin = manifest['meshes'][0]['streams'][2]
        self.assertEqual(skin['stride'], 32)
        self.assertEqual(struct.unpack_from('<4f4I', payloads[skin['payload']]), (.5, .5, 0, 0, 0, 1, 0, 0))
        validate(self, output)

    @uses_validator
    def test_texture_slots_receive_capability_on_project_export(self):
        from test_bem_v12 import Bem12Tests
        from test_bem_v11 import fixture as composable_fixture
        helper = Bem12Tests()
        helper.builder = composable_fixture()
        manifest = helper.slot_manifest()
        manifest['required_capabilities'].remove('texture-slots')
        manifest, payloads = prepare_export(manifest, helper.builder.payloads)
        output = self.root / 'slots.bem'
        bem.write_package(output, manifest, payloads)
        self.assertEqual(bem.package_minor(output), 2)
        self.assertIn('texture-slots', manifest['required_capabilities'])
        validate(self, output)


if __name__ == '__main__': unittest.main()
