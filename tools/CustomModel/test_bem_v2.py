"""BEM 2.0 conversion, optional assembly and directory-identity regressions."""
import contextlib
import io
import json
import math
from pathlib import Path
import tempfile
import unittest
import zipfile

import bem_assets
import bem_projects as projects
import bem_tool
import bem_v1 as bem
from test_bem_v1 import fixture as fixed
from test_bem_v11 import fixture as composable


class Bem20Tests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.plan = dict(version=1, entries=[dict(
            id='bells', target='world', nodes=[dict(id='bell', name='Bell', parent='Root',
                                                     position=[0, -0.125, 0])],
            cloth=[dict(id='swing', roots=['Root/Bell'], template='MC_Skirt', parameters={'damping': 0.25})],
            operations=[dict(op='future-op', path='Root/Bell', extension=[1, 2, 3])])])

    def cli(self, *args, ok=True):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            rc = bem_tool.main(list(map(str, args)))
        result = json.loads(out.getvalue())
        self.assertEqual(rc, 0 if ok else 2, result['issues'])
        self.assertEqual(result['success'], ok)
        return result

    def test_legacy_layouts_upgrade_without_rewriting_the_source(self):
        path = self.root/'plan.json'
        path.write_text(json.dumps(self.plan), encoding='utf8')
        for suffix, builder in [('1.0', fixed()), ('1.1', composable())]:
            source, output = self.root/(suffix+'.bem'), self.root/(suffix+'-new.bem')
            builder.m['format_version'] = suffix
            builder.write(source)
            before = source.read_bytes()
            report = self.cli('upgrade', source, output, '--prefab-plan', path)
            self.assertEqual(report['source_format_version'], suffix)
            self.assertEqual(bem.package_version(output), (2, 0))
            self.assertEqual(bem.geometry_minor(report['package']), 0 if suffix == '1.0' else 6)
            manifest, data = projects.validated(output)
            old, original = projects.validated(source)
            self.assertEqual(data, original)
            old.pop('format_version')
            self.assertEqual(manifest, dict(old, schema=2, prefab_plan=self.plan))
            archive = self.root/(suffix+'.zip')
            projects.pack_zip(source, archive)
            for installed in (source, archive):
                model, payloads, version = projects.read_model(installed)
                self.assertEqual(version, bem.package_version(source))
                self.assertEqual(payloads, original)
                self.assertEqual(projects.prefab_manifest(model),
                                 dict(old, schema=2, prefab_plan=dict(version=1, entries=[])))
                self.assertEqual(projects.read_model(installed, decode=False), (model, [], version))
                self.assertEqual(model['schema'], 1)
            self.assertEqual(self.cli('validate', output)['format_version'], '2.0')
            self.assertEqual(self.cli('inspect', output, '--resource', 'world')['selection_plan']['prefab_entries'],
                             self.plan['entries'])
            self.cli('upgrade', source, '-o', source, ok=False)
            self.assertEqual(before, source.read_bytes())

    def test_plan_without_geometry_or_payloads(self):
        manifest = dict(schema=2, package_id='pkg', name='饰品', author='creator', version='1',
                        target={'character_id': 'chr_test'}, prefab_plan=self.plan)
        (self.root/'project.json').write_text(json.dumps(dict(manifest=manifest)), encoding='utf8')
        p = self.root/'light.bem'
        self.cli('pack', self.root, '-o', p)
        self.assertEqual(bem.read_package(p)[1], [])
        zip_path = self.root/'light.zip'
        self.cli('pack-zip', p, '-o', zip_path)
        with zipfile.ZipFile(zip_path) as z:
            self.assertEqual(z.namelist(), ['manifest.json'])
            self.assertEqual(json.loads(z.read('manifest.json'))['format_version'], '2.0')
        self.assertFalse(self.cli('validate', zip_path)['prefab_summary']['model'])
        self.cli('unpack', zip_path, '-o', self.root/'project')
        self.cli('pack', self.root/'project', '-o', self.root/'copy.bem')
        self.assertEqual(p.read_bytes(), (self.root/'copy.bem').read_bytes())

        # Inspect a borrowed UI node on both platforms. A missing optional
        # profile is a local warning and cannot invalidate a working node.
        source = Path(__file__).parent/'examples/native-head-fx/project.json'
        example = self.root/'borrow.bem'
        self.cli('pack', source, '-o', example)
        for platform in ('android-arm64', 'windows-x64'):
            row = self.cli('inspect', example, '--platform', platform, '--resource', 'ui')['prefab_summary']
            self.assertEqual(row['native_sources'][0]['resource'], 'chr_0036_jsspsi_uimodel')
            self.assertEqual(row['source_warnings'], [])
            self.assertFalse(self.cli('inspect', example, '--platform', platform, '--resource',
                                      'world')['prefab_summary']['native_sources'])
        project, _ = bem.read_package(example)
        project['prefab_plan']['entries'][0]['operations'].append(
            dict(op='set_material', path='glow', profile='unknown', platforms=['android-arm64']))
        bem.write_package(example, project, [])
        self.assertEqual(self.cli('validate', example, '--platform', 'android-arm64')
                         ['prefab_summary']['source_warnings'][0]['id'], 'unknown')
        self.assertFalse(self.cli('validate', example, '--platform', 'windows-x64')['prefab_summary']['source_warnings'])

        # A resource ID may itself be called "world". Never alias it with a missing UI root.
        resource = dict(id='world', name='part', asset_path='assets/part.prefab', platforms=['windows-x64'],
                        lod=0, extra='preserved')
        manifest['target'] = dict(kind='character', id='chr_test', resources=[resource])
        self.plan['entries'][0]['scope'] = 'global'
        bem.write_package(p, manifest, [])
        report = self.cli('inspect', p, '--resource', 'part', '--platform', 'windows-x64')
        self.assertTrue(report['prefab_summary']['global_scope'])
        self.assertEqual(report['selection_plan']['prefab_entries'], self.plan['entries'])
        self.assertFalse(self.cli('inspect', p, '--resource', 'ui')['prefab_summary']['entries'])
        self.assertFalse(self.cli('inspect', p, '--platform', 'android-arm64')['prefab_summary']['entries'])
        self.plan['entries'] = [dict(id='light', target='world',
                                     events=dict(rules=[dict(on='enter', actions=[dict(op='active', path='Lamp', value=True)])]))]
        bem.write_package(p, manifest, [])
        summary = self.cli('inspect', p)['prefab_summary']
        self.assertTrue(summary['events'])
        self.assertFalse(summary['local_assembly'])
        for kind in ('effect', 'object', 'npc', 'enemy', 'scene'):
            manifest['target']['kind'] = kind
            bem.write_package(p, manifest, [])
            self.assertEqual(bem.read_package(p, decode=False)[0]['target']['kind'], kind)
            self.assertEqual(self.cli('inspect', p)['prefab_summary']['global_scope'], kind == 'effect')
        resource['asset_path'] = 'assets/gameplay/effects/prefabs/part.prefab'
        entry, = self.plan['entries']
        entry['events']['scope'] = {'caster': 'chr_test', 'target': 'enemy'}
        bem.write_package(p, manifest, [])
        scoped = self.cli('inspect', p)['prefab_summary']
        self.assertFalse(scoped['global_scope'])
        self.assertEqual(scoped['event_scopes'][0]['scope'], entry['events']['scope'])
        entry['operations'] = [dict(op='hide', path='Lamp')]
        bem.write_package(p, manifest, [])
        mixed = self.cli('inspect', p)['prefab_summary']
        self.assertEqual(mixed['shared_effects'], ['part'])
        self.assertEqual(mixed['scope_warnings'][0]['reason'], 'scope_only_applies_to_events')
        resource['asset_path'] = 'assets/unrelated.prefab'
        with self.assertRaisesRegex(ValueError, 'path/root mismatch'):
            bem.write_package(p, manifest, [])

    def test_bundle_payloads_survive_deduplication_and_ui_detach(self):
        ui = bem_assets.encode_ui({'index.html': b'hello'})
        self.plan['entries'][0]['bundle'] = dict(payload=2, asset_path='assets/bell.prefab', platform='windows-x64')
        self.plan['resources'] = [dict(id='fx', payload=1, kind='bundle', extension={'payload': 2})]
        manifest = dict(schema=2, package_id='pkg', name='挂件', author='creator', version='1', ui=0,
                        target={'character_id': 'chr_test'}, required_capabilities=['prefab-assembly-v1'],
                        prefab_plan=self.plan)
        binary, archive, copy = self.root/'a.bem', self.root/'a.zip', self.root/'b.bem'
        bem.write_package(binary, manifest, [ui, b'archive', b'archive'])
        self.assertEqual(bem.read_package(binary)[0]['prefab_plan']['entries'][0]['bundle']['payload'], 1)
        projects.pack_zip(binary, archive)
        projects.import_zip(archive, copy)
        saved, data = bem.read_package(copy)
        self.assertEqual(data[saved['ui']], ui)
        self.assertEqual(saved['prefab_plan']['entries'][0]['bundle']['payload'], 0)
        self.assertEqual(saved['prefab_plan']['resources'][0]['extension']['payload'], 0)
        self.assertEqual(data[0], b'archive')
        self.plan['resources'][0]['extension']['payload'] = 3
        with self.assertRaisesRegex(ValueError, r'extension\.payload'):
            bem.write_package(binary, manifest, [ui, b'archive', b'archive'])

    def test_motion_delta_keeps_local_right_rotation_and_neutral_edges(self):
        ref, edit, output = (self.root/name for name in ('reference.json', 'edited.json', 'plan.json'))
        a = {'Root/Hand': [dict(t=0, position=[0, 0, 0], rotation=[0, 2, 0, 2], scale=[2, 1, 0]),
                           dict(t=1, position=[1, 0, 0])],
             'Root/Missing': [dict(t=0, position=[1, 2, 3])]}
        b = {'Root/Hand': [dict(t=0, position=[0, 0, 0], rotation=[-1, -1, 1, -1], scale=[2, 2, 0]),
                           dict(t=.25, position=[.25, 0, 0]), dict(t=.5, position=[.5, .2, 0]),
                           dict(t=.75, position=[.75, 0, 0]), dict(t=1, position=[1, 0, 0])]}
        ref.write_text(json.dumps(dict(bones=a)), encoding='utf-8')
        edit.write_text(json.dumps(dict(bones=b)), encoding='utf-8')
        result = self.cli('motion-delta', ref, edit, '--state-id', -2147483648, '--target', 'ui',
                          '--animator', 'Actor', '--layer', 1, '-o', output)
        self.assertTrue(any('Root/Missing' in warning for warning in result['warnings']))
        self.assertEqual(result['motion_summary'], dict(tracks=1, keys=4))
        plan = json.loads(output.read_text(encoding='utf-8'))
        self.assertEqual(plan, result['prefab_plan'])
        entry, = plan['entries']
        self.assertNotIn('rules', entry['events'])
        motion = entry['events']['motion']
        self.assertNotIn('loop', motion)
        self.assertEqual((entry['target'], motion['animator'], motion['layer']), ('ui', 'Actor', 1))
        track, = motion['tracks']
        self.assertEqual((track['path'], track['state_id']), ('Root/Hand', -2147483648))
        constant, start, middle, end = track['keys']
        self.assertEqual(constant['scale'], [1, 2, 1])
        self.assertNotIn('position', constant)
        for component, expected in zip(constant['rotation'], [math.sqrt(.5), 0, 0, math.sqrt(.5)]):
            self.assertAlmostEqual(component, expected)
        self.assertEqual([start, middle, end], [dict(t=.25, position=[0, 0, 0]), dict(t=.5, position=[0, .2, 0]),
                                               dict(t=.75, position=[0, 0, 0])])
        source = self.root/'base.bem'
        fixed().write(source)
        package = self.cli('upgrade', source, '-o', self.root/'motion.bem', '--prefab-plan', output)['package']
        self.assertEqual(package['prefab_plan'], plan)
        self.assertFalse(self.cli('motion-delta', ref, edit, '--state-id', 2**31, ok=False)['success'])
        self.cli('motion-delta', ref, edit, '--state-id', 1, '-o', edit, ok=False)
        self.assertEqual(json.loads(edit.read_text(encoding='utf-8'))['bones'], b)
        self.assertEqual(set(track), {'path', 'state_id', 'keys'})
        override = self.cli('motion-delta', ref, edit, '--state-id', 1, '--motion-mode', 'override',
                            '--weight', .4, '--fade-in', .2, '--fade-out', .1, '--motion-loop', '-o', output)
        self.assertIs(override['prefab_plan']['entries'][0]['events']['motion']['loop'], True)
        once = self.cli('motion-delta', ref, edit, '--state-id', 1, '--no-motion-loop')
        self.assertIs(once['prefab_plan']['entries'][0]['events']['motion']['loop'], False)
        absolute, = override['prefab_plan']['entries'][0]['events']['motion']['tracks']
        self.assertEqual([absolute[k] for k in ('mode', 'weight', 'fade_in', 'fade_out')], ['override', .4, .2, .1])
        self.assertEqual(absolute['keys'][0]['scale'], [2, 2, 0])
        self.assertEqual(absolute['keys'][0]['rotation'], [-.5, -.5, .5, -.5])
        self.assertEqual(absolute['keys'][2]['position'], [.5, .2, 0])
        saved = self.cli('upgrade', source, '-o', self.root/'absolute.bem', '--prefab-plan', output)
        self.assertEqual(saved['package']['prefab_plan'], override['prefab_plan'])

    def test_motion_delta_resamples_each_channel_and_ignores_antipodal_keys(self):
        ref, edit = self.root/'ref.json', self.root/'edit.json'
        a = [dict(t=0, rotation=[0, 0, 0, 2]), dict(t=.2, position=[0, 0, 0]),
             dict(t=.8, position=[6, 0, 0]), dict(t=1, rotation=[0, 0, 1, 0])]
        b = [dict(t=0, rotation=[0, 0, 0, -3]), dict(t=.1, position=[1, 0, 0]),
             dict(t=.25, rotation=[0, 0, -math.sin(math.pi/8), -math.cos(math.pi/8)]),
             dict(t=.6, position=[6, 0, 0]), dict(t=.9, position=[9, 0, 0]), dict(t=1, rotation=[0, 0, 1, 0])]
        ref.write_text(json.dumps(dict(bones={'Joint': a})))
        edit.write_text(json.dumps(dict(bones={'Joint': b})))
        result = self.cli('motion-delta', ref, edit, '--state-id', 0)
        motion = result['prefab_plan']['entries'][0]['events']['motion']
        self.assertEqual((motion['animator'], motion['layer']), ('', 0))
        keys = motion['tracks'][0]['keys']
        self.assertEqual([key['t'] for key in keys], [.2, .8])
        for key in keys:
            self.assertNotIn('rotation', key)
            self.assertAlmostEqual(key['position'][0], 2)
        self.assertEqual(self.cli('motion-delta', ref, ref, '--state-id', 0)['motion_summary']['tracks'], 0)
        absolute = self.cli('motion-delta', ref, edit, '--state-id', 0, '--motion-mode', 'override',
                            '--weight', 3, '--fade-in', 'nan')
        self.assertEqual(len(absolute['warnings']), 2)
        track, = absolute['prefab_plan']['entries'][0]['events']['motion']['tracks']
        self.assertEqual(set(track), {'path', 'state_id', 'keys', 'mode'})
        self.assertTrue(all('rotation' not in key for key in track['keys']))
        self.assertAlmostEqual(track['keys'][0]['position'][0], 2)
        self.assertAlmostEqual(track['keys'][-1]['position'][0], 8)


if __name__ == '__main__':
    unittest.main()
