from __future__ import annotations

import copy
import json
import zipfile
import importlib.util
import struct
import tempfile
import unittest
from pathlib import Path

import bem_v1 as bem
import bem_projects
from test_bem_v11 import fixture as legacy_fixture

fixture_module_spec = importlib.util.spec_from_file_location(
    'multi_resource_fixture', Path(__file__).parent / 'examples/multi-resource/create_project.py')
fixture_module = importlib.util.module_from_spec(fixture_module_spec)
fixture_module_spec.loader.exec_module(fixture_module)


class Bem16Tests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / 'skeleton.bem'
        self.builder = fixture_module.fixture()
        manifest = self.builder.m
        manifest['required_capabilities'].append('skeleton-v1')
        skeleton = {
            'coordinate_system': 'unity-y-up-left-handed',
            'root_path': 'ActorRoot/Bip001',
            'rest_poses': {
                'encoding': 'trs-f32-le-v1',
                'source_payload': self.builder.payload(struct.pack('<10f', 0, 0, 0, 0, 0, 0, 1, 1, 1, 1)),
                'source_count': 1,
                'target_payload': self.builder.payload(struct.pack('<20f',
                    0, 0, 0, 0, 0, 0, 1, 1, 1, 1,
                    0, 1, 0, 0, 0, 0, 1, 1, 1, 1)),
                'target_count': 2,
            },
            'nodes': [
                {'path': 'ActorRoot/Bip001', 'parent': None, 'source_path': 'ActorRoot/Bip001',
                 'driver': {'mode': 'identity'}},
                {'path': 'ActorRoot/Bip001/Custom', 'parent': 'ActorRoot/Bip001', 'source_path': None,
                 'driver': {'mode': 'identity'}},
            ],
        }
        manifest['target']['skeletons'] = {'body': skeleton, 'ultimate': copy.deepcopy(skeleton)}
        for component, resource_id in zip(manifest['target']['components'], ('body', 'ultimate')):
            if component['renderer_kind'] == 'static':
                continue
            component['bone_paths'] = {resource_id: ['ActorRoot/Bip001']}
            component['bind_space'] = {resource_id: {
                'mode': 'package', 'count': 1, 'encoding': 'matrix4x4-f32-colmajor',
                'poses': self.builder.payload(struct.pack('<16f', *([1.0] * 16))),
            }}

    def test_skeleton_package_round_trips_as_minor_six(self):
        bem.write_package(self.path, self.builder.m, self.builder.payloads)
        self.assertEqual(bem.package_minor(self.path), 6)
        manifest, _ = bem.read_package(self.path, decode=False)
        self.assertEqual(manifest['target']['skeletons']['body']['nodes'][1]['path'],
                         'ActorRoot/Bip001/Custom')
        zipped = self.path.with_suffix('.zip')
        bem_projects.pack_zip(self.path, zipped)
        archive = bem_projects.read_zip_package(zipped)
        self.assertEqual(archive['manifest']['format_version'], '1.6')
        self.assertEqual(len(archive['payloads']), len(self.builder.payloads))
        unmarked = self.path.with_name('unmarked.zip')
        with zipfile.ZipFile(zipped) as src, zipfile.ZipFile(unmarked, 'w') as dst:
            for entry in src.infolist():
                raw = src.read(entry)
                if entry.filename == 'manifest.json':
                    m = json.loads(raw)
                    del m['format_version']
                    raw = json.dumps(m).encode()
                dst.writestr(entry, raw)
        from bem_tool import inspect_source
        self.assertEqual(inspect_source(unmarked)['format_version'], '1.6')
        self.assertEqual(bem_projects.unpack(unmarked, self.path.with_name('editable'))['format_version'], '1.6')

    def test_web_payload_does_not_change_skeleton_version_or_bindings(self):
        import bem_assets
        m, payloads = self.builder.m, self.builder.payloads
        page = {'index.html': b'<main>1.6</main>', 'main.js': b'bem.getSchema()'}
        bem_assets.attach(m, payloads, {'ui': bem_assets.encode_ui(page)})
        bem.write_package(self.path, m, payloads)
        self.assertEqual(bem.package_minor(self.path), 6)
        zipped = self.path.with_suffix('.zip')
        bem_projects.pack_zip(self.path, zipped)
        restored = self.path.with_name('resource-roundtrip.bem')
        bem_projects.import_zip(zipped, restored)
        manifest, raw = bem.read_package(restored)
        self.assertEqual(bem_assets.decode_ui(raw[manifest['ui']]), page)
        self.assertEqual(restored.read_bytes(), self.path.read_bytes())

    def test_invalid_skeleton_parent_is_rejected(self):
        manifest = copy.deepcopy(self.builder.m)
        manifest['target']['skeletons']['body']['nodes'][1]['parent'] = 'missing'
        with self.assertRaisesRegex(ValueError, 'parent'):
            bem.validate_manifest(manifest, len(self.builder.payloads),
                                  payload_lengths=[len(payload) for payload in self.builder.payloads])

    def test_world_prop_offset_with_fractional_rotation_round_trips(self):
        builder = legacy_fixture()
        builder.m['required_capabilities'].append('prop-offsets-v1')
        target = builder.m['target']
        offsets = {target['world_resource']: [{
            'anchor_path': 'Root/Hand/wep_R',
            'prop_name': 'example_prop',
            'translation': [0.0, -0.02, 0.01],
            'rotation': [-0.1, 0.0, 0.0, 0.99 ** 0.5],
        }]}
        target['prop_offsets'] = offsets
        bem.write_package(self.path, builder.m, builder.payloads)
        self.assertEqual(bem.package_minor(self.path), 6)
        manifest, _ = bem.read_package(self.path, decode=False)
        self.assertEqual(manifest['target']['prop_offsets'], offsets)

    def test_legacy_world_ui_target_round_trips_with_resource_scoped_skeletons(self):
        builder = legacy_fixture()
        builder.m['required_capabilities'].append('skeleton-v1')
        target = builder.m['target']
        target['skeletons'] = {}
        for resource_id in (target['world_resource'], target['ui_resource']):
            source_payload = builder.payload(struct.pack('<10f', 0, 0, 0, 0, 0, 0, 1, 1, 1, 1))
            target_payload = builder.payload(struct.pack('<10f', 0, 0, 0, 0, 0, 0, 1, 1, 1, 1))
            target['skeletons'][resource_id] = {
                'coordinate_system': 'unity-y-up-left-handed',
                'root_path': 'ActorRoot/Bip001',
                'rest_poses': {'encoding': 'trs-f32-le-v1', 'source_payload': source_payload,
                               'source_count': 1, 'target_payload': target_payload, 'target_count': 1},
                'nodes': [{'path': 'ActorRoot/Bip001', 'parent': None,
                           'source_path': 'ActorRoot/Bip001', 'driver': {'mode': 'identity'}}],
            }
        for component in target['components']:
            component['bone_paths'] = {
                resource_id: ['ActorRoot/Bip001']
                for resource_id in (target['world_resource'], target['ui_resource'])
            }
            component['bind_space'] = {}
            for resource_id in (target['world_resource'], target['ui_resource']):
                component['bind_space'][resource_id] = {
                    'mode': 'package', 'count': 1, 'encoding': 'matrix4x4-f32-colmajor',
                    'poses': builder.payload(struct.pack('<16f', *([1.0] * 16))),
                }

        path = Path(self.temp.name) / 'legacy-skeleton.bem'
        bem.write_package(path, builder.m, builder.payloads)
        self.assertEqual(bem.package_minor(path), 6)
        readback, _ = bem.read_package(path, decode=False)
        self.assertNotIn('resources', readback['target'])
        self.assertEqual(set(readback['target']['skeletons']), {'world', 'ui'})


if __name__ == '__main__':
    unittest.main()
