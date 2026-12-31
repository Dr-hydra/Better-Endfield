import copy
import json
import re
from pathlib import Path
import tempfile
import unittest

import bem_v1 as bem
import bem_v11
from bem_test_support import requires_validator, uses_validator, validate
from bem_tool import check_geometry
from test_bem_v11 import fixture


def colour_group(count):
    return dict(id='colour', name='颜色', default='c0',
                choices=[dict(id=f'c{i}', name=f'颜色 {i}') for i in range(count)])


class Bem12Tests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / 'test.bem'
        self.builder = fixture()

    def tearDown(self):
        self.tmp.cleanup()

    def native_loading(self, enabled, reject=None):
        options = ['--compare-loading']
        if enabled:
            options.append('--loading-optimization')
        result = validate(self, self.path, *options, reject=reject)
        return [tuple(map(int, fields)) for fields in re.findall(
            r'memory cache_peak=(\d+) cache_remaining=(\d+) copied=(\d+) moved=(\d+)', result.stdout)]

    @requires_validator
    def test_loading_optimization_shared_payloads_and_concatenated_indices(self):
        m = self.builder.m
        mesh = m['meshes'][0]
        # Equal-sized stream buffers can intentionally share a directory entry.
        mesh['streams'][1]['payload'] = mesh['streams'][2]['payload']
        for draw in mesh['draws']:
            draw.pop('when', None)
            draw['indices'] = mesh['draws'][0]['indices']
        m['textures'][1]['payload'] = m['textures'][0]['payload']
        self.write(m)
        baseline = self.native_loading(False)
        optimized = self.native_loading(True)
        self.assertTrue(baseline and optimized)
        self.assertEqual(len(baseline), len(optimized))
        for before, after in zip(baseline, optimized):
            self.assertEqual(after[1], 0, 'last consumer did not release decoded cache')
            self.assertLess(after[0], before[0], 'decoded cache peak did not decrease')
            self.assertLess(after[2], before[2], 'owned payload transfers did not decrease copying')
            self.assertGreater(after[3], 0, 'no payload ownership was transferred')

    @requires_validator
    def test_loading_optimization_keep_overrides_and_null_texture_slots(self):
        m = self.slot_manifest()
        m['required_capabilities'].append('keep-material-textures')
        m['component_rules'][1]['candidates'][1]['material_overrides'] = [
            dict(material_slot=0, material_name='material1', textures=[{'slot': 'dress_d'}])]
        self.write(m)
        self.native_loading(False)
        self.native_loading(True)

    @requires_validator
    def test_loading_optimization_preserves_v10_and_multi_component_references(self):
        from test_bem_v1 import fixture as v10_fixture
        builder = v10_fixture()
        builder.m['appearances'][0]['components'][1] = dict(target=1, operation='replace', mesh=0)
        builder.write(self.path)
        self.native_loading(False)
        self.native_loading(True)
        self.path.write_bytes(self.path.read_bytes()[:-1])
        self.native_loading(False, reject='Invalid BEM directory sizes')
        self.native_loading(True, reject='Invalid BEM directory sizes')

    def write(self, m):
        bem.write_package(self.path, m, self.builder.payloads)
        return bem.package_minor(self.path)

    def mutate_manifest(self, change):
        raw = self.path.read_bytes()
        header = list(bem.HEADER.unpack_from(raw))
        begin = bem.HEADER.size
        old_size, count = header[5], header[6]
        manifest = json.loads(raw[begin:begin + old_size])
        change(manifest)
        encoded = json.dumps(manifest, separators=(',', ':')).encode()
        delta = len(encoded) - old_size
        table = bytearray()
        for i in range(count):
            entry = list(bem.ENTRY.unpack_from(raw, begin + old_size + i * bem.ENTRY.size))
            entry[2] += delta
            table.extend(bem.ENTRY.pack(*entry))
        header[4] += delta
        header[5] = len(encoded)
        self.path.write_bytes(bem.HEADER.pack(*header) + encoded + table + raw[begin + old_size + count * bem.ENTRY.size:])

    @requires_validator
    def test_developer_mode_allows_large_palette_and_draw_count(self):
        for field in ('bones', 'draws'):
            with self.subTest(field=field):
                self.write(self.builder.m)
                def enlarge(manifest):
                    table = manifest['meshes'][0][field]
                    # The fixture has two mutually exclusive draws, so 258
                    # candidates yield 257 active draws for one outfit.
                    table.extend(copy.deepcopy(table[0]) for _ in range(258 - len(table)))
                self.mutate_manifest(enlarge)
                validate(self, self.path, reject='Invalid palette' if field == 'bones' else 'Selected draw limit exceeded')
                validate(self, self.path, '--skip-validation')

    @requires_validator
    def test_developer_mode_allows_invalid_vertex_indices(self):
        import struct
        mesh = self.builder.m['meshes'][0]
        self.builder.payloads[mesh['draws'][0]['indices']] = struct.pack('<3H', 65535, 0, 1)
        self.write(self.builder.m)
        validate(self, self.path, reject='Index outside vertex buffer')
        validate(self, self.path, '--skip-validation')

    @requires_validator
    def test_developer_mode_still_requires_complete_payloads(self):
        self.write(self.builder.m)
        self.path.write_bytes(self.path.read_bytes()[:-1])
        validate(self, self.path, reject='Invalid BEM directory sizes')
        validate(self, self.path, '--skip-validation', reject='Invalid BEM directory sizes')

    def slot_manifest(self, colours=3):
        m = copy.deepcopy(self.builder.m)
        m['option_groups'].append(colour_group(colours))
        for i in range(2, colours):
            m['textures'].append(dict(width=4, height=4, mips=1, format=10, srgb=False, original_name='original',
                                      payload=self.builder.payload(bytes([i + 1]) * 8)))
        m['required_capabilities'].append('texture-slots')
        # c0 keeps the native texture, the other colours pick their own texture.
        m['texture_slots'] = [dict(id='dress_d', candidates=[
            dict(when={'eq': ['colour', 'c0']}, texture=None),
            *(dict(when={'eq': ['colour', f'c{i}']}, texture=i) for i in range(1, colours))])]
        m['meshes'][0]['draws'][0]['textures'] = [{'slot': 'dress_d'}]
        return m

    @uses_validator
    def test_within_v11_limits_stays_v11(self):
        self.assertEqual(self.write(self.builder.m), 1)
        validate(self, self.path)

    @uses_validator
    def test_supported_unused_capabilities_are_allowed(self):
        for capabilities, minor in ((['keep-material-textures'], 1),
                                    (['texture-slots'], 2),
                                    (['resource-bone-aliases'], 2),
                                    (['keep-material-textures', 'texture-slots', 'resource-bone-aliases'], 2)):
            with self.subTest(capabilities=capabilities):
                manifest = copy.deepcopy(self.builder.m)
                manifest['required_capabilities'].extend(capabilities)
                self.assertEqual(self.write(manifest), minor)
                validate(self, self.path)
                _, plan, _ = bem_v11.read_selected_payloads(self.path)
                self.assertEqual(len(plan['components']), len(manifest['target']['components']))

    @uses_validator
    def test_unknown_capability_is_still_rejected(self):
        manifest = copy.deepcopy(self.builder.m)
        manifest['required_capabilities'].append('unsupported-future-feature')
        with self.assertRaisesRegex(ValueError, 'capabilities'):
            bem.validate_manifest(manifest, len(self.builder.payloads))
        manifest['required_capabilities'][-1] = 'texture-slots'
        self.write(manifest)
        # Equal-length metadata mutation keeps the directory intact, so this
        # checks the native capability guard rather than a container size error.
        self.path.write_bytes(self.path.read_bytes().replace(b'"texture-slots"', b'"unknown-slots"'))
        validate(self, self.path, reject='Unsupported required capability')
        validate(self, self.path, '--skip-validation')

    @uses_validator
    def test_more_than_sixteen_choices_needs_v12(self):
        m = copy.deepcopy(self.builder.m)
        m['option_groups'].append(colour_group(20))
        with self.assertRaisesRegex(ValueError, 'Invalid group choices'):
            bem.validate_manifest(m, len(self.builder.payloads), 1)
        self.assertEqual(self.write(m), 2)
        manifest, payloads = bem.read_package(self.path)
        self.assertEqual(check_geometry(manifest, payloads, 2)['required_minor'], 2)
        validate(self, self.path)
        # A 1.1 header must not carry 1.2 content.
        raw = bytearray(self.path.read_bytes())
        raw[10:12] = (1).to_bytes(2, 'little')
        self.path.write_bytes(bytes(raw))
        with self.assertRaisesRegex(ValueError, 'Invalid group choices'):
            bem.read_package(self.path)
        validate(self, self.path, reject='Invalid group choices')

    def test_sixty_five_choices_rejected(self):
        m = copy.deepcopy(self.builder.m)
        m['option_groups'].append(colour_group(65))
        with self.assertRaisesRegex(ValueError, 'Invalid group choices'):
            bem.validate_manifest(m, len(self.builder.payloads))

    @uses_validator
    def test_texture_slot_selects_texture_without_duplicating_draws(self):
        m = self.slot_manifest()
        self.assertEqual(self.write(m), 2)
        validate(self, self.path)
        for colour, expected in (('c0', []), ('c1', [1]), ('c2', [2])):
            _, plan, selected = bem_v11.read_selected_payloads(self.path, {'colour': colour})
            draw = plan['components'][0]['draws'][0]
            self.assertEqual(draw['textures'], expected)
            self.assertEqual(plan['texture_slots'], {'dress_d': expected[0] if expected else None})
            for texture in expected:
                self.assertIn(m['textures'][texture]['payload'], selected)
        summary = bem_v11.analyze_selection_space(m, self.builder.payloads)
        plans = list(bem_v11.reachable_plans(m))
        self.assertEqual(summary['max_selected_textures'], max(len(p['textures']) for p in plans))

    def test_texture_slot_rules(self):
        m = self.slot_manifest()
        broken = copy.deepcopy(m)
        broken['required_capabilities'].remove('texture-slots')
        with self.assertRaisesRegex(ValueError, 'Texture slot capability'):
            bem.validate_manifest(broken, len(self.builder.payloads))
        broken = copy.deepcopy(m)
        broken['texture_slots'][0]['candidates'][0]['when'] = True
        with self.assertRaisesRegex(ValueError, 'exactly one selected candidate'):
            bem.validate_manifest(broken, len(self.builder.payloads))
        broken = copy.deepcopy(m)
        del broken['texture_slots'][0]['candidates'][2]
        with self.assertRaisesRegex(ValueError, 'exactly one selected candidate'):
            bem.validate_manifest(broken, len(self.builder.payloads))
        broken = copy.deepcopy(m)
        broken['textures'][2]['original_name'] = 'other'
        with self.assertRaisesRegex(ValueError, 'one original texture'):
            bem.validate_manifest(broken, len(self.builder.payloads))
        broken = copy.deepcopy(m)
        broken['meshes'][0]['draws'][0]['textures'] = [{'slot': 'dress_d'}, 0]
        with self.assertRaisesRegex(ValueError, 'replace one original twice'):
            bem.validate_manifest(broken, len(self.builder.payloads))
        broken = copy.deepcopy(m)
        broken['meshes'][0]['draws'][0]['textures'] = [{'slot': 'missing'}]
        with self.assertRaisesRegex(ValueError, 'texture slot reference'):
            bem.validate_manifest(broken, len(self.builder.payloads))
        with self.assertRaisesRegex(ValueError, 'capabilities'):
            bem.validate_manifest(m, len(self.builder.payloads), 1)

    @uses_validator
    def test_keep_override_can_use_texture_slot(self):
        m = self.slot_manifest()
        m['required_capabilities'].append('keep-material-textures')
        keep = next(c for c in m['component_rules'][1]['candidates'] if c['operation'] == 'keep')
        keep['material_overrides'] = [dict(material_slot=0, material_name='material1', textures=[{'slot': 'dress_d'}])]
        self.write(m)
        validate(self, self.path)
        _, plan, _ = bem_v11.read_selected_payloads(self.path, {'colour': 'c2'})
        self.assertEqual(plan['components'][1]['material_overrides'][0]['textures'], [2])

    @uses_validator
    def test_bone_name_alias(self):
        m = copy.deepcopy(self.builder.m)
        m['target']['components'][0]['bone_name_aliases'] = [dict(index=0, resource='world', name='bone0_typo')]
        with self.assertRaisesRegex(ValueError, 'alias capability'):
            bem.validate_manifest(m, len(self.builder.payloads))
        m['required_capabilities'].append('resource-bone-aliases')
        self.assertEqual(self.write(m), 2)
        validate(self, self.path)
        for alias in (dict(index=1, resource='world', name='x'), dict(index=0, resource='phone', name='x'),
                      dict(index=0, resource='world', name='bone0')):
            broken = copy.deepcopy(m)
            broken['target']['components'][0]['bone_name_aliases'] = [alias]
            with self.assertRaises(ValueError):
                bem.validate_manifest(broken, len(self.builder.payloads))

    @uses_validator
    def test_uncompressed_float_skin_layout_needs_v12(self):
        import struct
        m = copy.deepcopy(self.builder.m)
        mesh = m['meshes'][0]
        mesh['attributes'] = [[0, 0, 3, 0, 0], [1, 0, 3, 0, 12], [2, 0, 4, 0, 24], [4, 0, 2, 1, 0],
                              [6, 0, 2, 1, 8], [12, 0, 4, 2, 0], [13, 10, 4, 2, 16]]
        strides = (40, 16, 32)
        skin = b''.join(struct.pack('<4f4I', 0.75, 0.25, 0, 0, i % 2, 1 - i % 2, 0, 0) for i in range(3))
        for stream, stride, raw in zip(mesh['streams'], strides, (bytes(120), bytes(48), skin)):
            stream.update(stride=stride, payload=self.builder.payload(raw))
        with self.assertRaisesRegex(ValueError, 'Unsupported native declaration'):
            bem.validate_manifest(m, len(self.builder.payloads), 1)
        self.assertEqual(check_geometry(m, self.builder.payloads)['required_minor'], 2)
        self.assertEqual(self.write(m), 2)
        validate(self, self.path)
        bad = b''.join(struct.pack('<4f4I', 0.5, 0.25, 0, 0, 0, 1, 0, 0) for _ in range(3))
        m['meshes'][0]['streams'][2]['payload'] = self.builder.payload(bad)
        with self.assertRaisesRegex(ValueError, 'sum to 1'):
            check_geometry(m, self.builder.payloads)
        bad = b''.join(struct.pack('<4f4I', 1, 0, 0, 0, 7, 0, 0, 0) for _ in range(3))
        m['meshes'][0]['streams'][2]['payload'] = self.builder.payload(bad)
        with self.assertRaisesRegex(ValueError, 'outside palette'):
            check_geometry(m, self.builder.payloads)

    @uses_validator
    def test_texture_over_64_mib_needs_v12(self):
        m = copy.deepcopy(self.builder.m)
        texture = m['textures'][0]
        texture.update(width=8192, height=8192, mips=2, format=25)
        size = bem_v11.texture_bytes(texture)
        self.assertGreater(size, 64 * 1024**2)
        texture['payload'] = self.builder.payload(bytes(size))
        with self.assertRaisesRegex(ValueError, 'Texture exceeds 64 MiB'):
            bem_v11.check_geometry(m, self.builder.payloads, 1)
        self.assertEqual(check_geometry(m, self.builder.payloads)['required_minor'], 2)
        self.assertEqual(self.write(m), 2)
        validate(self, self.path)


if __name__ == '__main__':
    unittest.main()
