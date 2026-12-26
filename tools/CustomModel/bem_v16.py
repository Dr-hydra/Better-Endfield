"""BEM 1.6 complete skeleton metadata and payload validation."""
from __future__ import annotations

import copy

import bem_v1 as bem

PROP_OFFSETS_CAPABILITY = 'prop-offsets-v1'
CAPABILITIES = ('skeleton-v1', 'skeleton-animation-retarget-v1', PROP_OFFSETS_CAPABILITY)
TRS_BYTES = 40
MATRIX_BYTES = 64
MAX_NODES = 65536


def used(manifest):
    target = manifest.get('target', {})
    return ('skeletons' in target or 'prop_offsets' in target or
            PROP_OFFSETS_CAPABILITY in manifest.get('required_capabilities', []))


def _path(value, label):
    bem.require(isinstance(value, str) and value and '\\' not in value and ':' not in value and
                '\0' not in value and not value.startswith('/') and not value.endswith('/'),
                f'Invalid {label}')
    parts = value.split('/')
    bem.require(all(part not in ('', '.', '..') for part in parts), f'Invalid {label}')
    return value


def _validate_skeleton(resource, payload_count, payload_lengths):
    skeleton = resource['skeleton']
    bem.require(isinstance(skeleton, dict) and set(skeleton) ==
                {'coordinate_system', 'root_path', 'rest_poses', 'nodes'},
                'Invalid skeleton fields')
    bem.require(skeleton['coordinate_system'] == 'unity-y-up-left-handed',
                'Unsupported skeleton coordinate system')
    root_path = _path(skeleton['root_path'], 'skeleton root path')
    nodes = skeleton['nodes']
    bem.require(isinstance(nodes, list) and 0 < len(nodes) <= MAX_NODES,
                'Invalid skeleton node count')

    paths = set()
    source_paths = set()
    source_nodes = set()
    needs_animation = False
    roots = []
    for index, node in enumerate(nodes):
        bem.require(isinstance(node, dict) and set(node) ==
                    {'path', 'parent', 'source_path', 'driver'}, 'Invalid skeleton node fields')
        path = _path(node['path'], 'skeleton node path')
        bem.require(path not in paths, 'Duplicate skeleton node path')
        paths.add(path)
        parent = node['parent']
        if parent is None:
            roots.append(path)
            bem.require(path == root_path, 'Skeleton root path differs from root node')
        else:
            parent = _path(parent, 'skeleton parent path')
            bem.require(parent in paths and parent != path and path.startswith(parent + '/'),
                        'Skeleton parent must precede its child')

        source_path = node['source_path']
        if source_path is not None:
            source_path = _path(source_path, 'source skeleton path')
            bem.require(source_path not in source_paths, 'Duplicate source skeleton path')
            source_paths.add(source_path)
            source_nodes.add(index)

        driver = node['driver']
        bem.require(isinstance(driver, dict) and 'mode' in driver, 'Invalid skeleton driver')
        mode = driver['mode']
        bem.require(mode in ('identity', 'retarget_source', 'follow_source'), 'Unknown skeleton driver mode')
        if mode == 'follow_source':
            bem.require(set(driver) == {'mode', 'source_path'} and source_path is None,
                        'follow_source requires a new node and source_path')
            follow_path = _path(driver['source_path'], 'driver source path')
            bem.require(follow_path in source_paths, 'Driver source must precede and identify a native node')
            needs_animation = True
        else:
            bem.require(set(driver) == {'mode'}, 'Unexpected skeleton driver fields')
            bem.require(mode != 'retarget_source' or source_path is not None,
                        'retarget_source must identify a native node')
            needs_animation |= mode == 'retarget_source'

    bem.require(len(roots) == 1 and roots[0] == root_path, 'Skeleton must have exactly one root')
    poses = skeleton['rest_poses']
    bem.require(isinstance(poses, dict) and set(poses) ==
                {'encoding', 'source_payload', 'source_count', 'target_payload', 'target_count'},
                'Invalid rest pose fields')
    bem.require(poses['encoding'] == 'trs-f32-le-v1', 'Unsupported rest pose encoding')
    bem.require(type(poses['source_count']) is int and poses['source_count'] == len(source_nodes) and
                type(poses['target_count']) is int and poses['target_count'] == len(nodes),
                'Rest pose record count differs from skeleton node count')
    for field, count_field in (('source_payload', 'source_count'), ('target_payload', 'target_count')):
        payload = poses[field]
        bem.require(type(payload) is int and 0 <= payload < payload_count, 'Rest pose payload reference is invalid')
        expected = poses[count_field] * TRS_BYTES
        if payload_lengths is not None:
            bem.require(payload_lengths[payload] == expected, 'Rest pose payload length differs from record count')
    return paths, needs_animation


def lower_for_v15(manifest):
    lowered = copy.deepcopy(manifest)
    lowered['required_capabilities'] = [cap for cap in lowered.get('required_capabilities', [])
                                        if cap not in CAPABILITIES]
    lowered['target'].pop('skeletons', None)
    lowered['target'].pop('prop_offsets', None)
    for component in lowered['target']['components']:
        component.pop('bone_paths', None)
        component.pop('bind_space', None)
    return lowered


def _validate_prop_offsets(target, declared):
    if 'prop_offsets' not in target:
        return
    bem.require(PROP_OFFSETS_CAPABILITY in declared, 'Prop offsets require prop-offsets-v1')
    resource_ids = ({resource['id'] for resource in target['resources']} if 'resources' in target
                    else {target['world_resource'], target['ui_resource']})
    offsets = target['prop_offsets']
    bem.require(isinstance(offsets, dict) and offsets and set(offsets) <= resource_ids,
                'Invalid prop offset resources')

    def vector(values, size):
        bem.require(isinstance(values, list) and len(values) == size and
                    all(type(value) in (int, float) and abs(value) <= 3.4028234663852886e38
                        for value in values), 'Invalid prop offset vector')
        return values

    for entries in offsets.values():
        bem.require(isinstance(entries, list) and 0 < len(entries) <= 64, 'Invalid prop offset count')
        selectors = {}
        for entry in entries:
            bem.require(isinstance(entry, dict) and ('translation' in entry or 'rotation' in entry),
                        'Prop offset requires translation or rotation')
            path = _path(entry.get('anchor_path'), 'prop anchor path')
            bem.require(len(path.encode('utf-8')) <= 4096, 'Prop anchor path too long')
            name = ''
            if 'prop_name' in entry:
                name = _path(entry['prop_name'], 'prop name')
                bem.require('/' not in name and not name.endswith('(Clone)') and
                            len(name.encode('utf-8')) <= 256, 'Invalid prop name')
            names = selectors.setdefault(path, set())
            bem.require('' not in names and (name or not names) and name not in names,
                        'Overlapping prop offset selectors')
            names.add(name)
            if 'translation' in entry:
                vector(entry['translation'], 3)
            if 'rotation' in entry:
                rotation = vector(entry['rotation'], 4)
                bem.require(abs(sum(value * value for value in rotation) - 1.0) <= 0.001,
                            'Prop offset rotation must be a unit quaternion')


def validate_manifest(manifest, payload_count, minor=None, payload_lengths=None, *, single_root=False):
    bem.require(minor in (None, 6), 'Skeleton and prop offset packages require BEM 1.6')
    bem.require('option_groups' in manifest, 'BEM 1.6 requires a composable project')
    target = manifest.get('target', {})
    declared = set(manifest.get('required_capabilities', []))
    _validate_prop_offsets(target, declared)
    import bem_v15
    if 'skeletons' not in target and 'prop_offsets' in target and not (
            declared & {'skeleton-v1', 'skeleton-animation-retarget-v1'}):
        bem.require(not any('bone_paths' in component or 'bind_space' in component
                            for component in target['components']),
                    'Skeleton palettes require target.skeletons')
        bem_v15.validate_manifest(lower_for_v15(manifest), payload_count, 5)
        return
    if 'resources' in target:
        target_resource_ids = [resource['id'] for resource in target['resources']]
        skinned_components = {component['id'] for component in target['components']
                              if component['renderer_kind'] == 'skinned'}
        component_resources = {
            component['id']: ([component['resource']]
                              if component['renderer_kind'] == 'skinned' else [])
            for component in target['components']
        }
    else:
        target_resource_ids = [target['world_resource'], target['ui_resource']]
        skinned_components = {component['id'] for component in target['components']
                              if component.get('bone_names')}
        # BEM 2.0 can supply a package palette to just one legacy root. Its
        # sibling must keep its own native binding and never borrow that palette.
        applicable = target_resource_ids
        if single_root and isinstance(target.get('skeletons'), dict):
            applicable = [rid for rid in target_resource_ids if rid in target['skeletons']]
            bem.require(not skinned_components or applicable, 'No skeleton for a declared resource')
        component_resources = {
            component['id']: (applicable if component.get('bone_names') else [])
            for component in target['components']
        }
    bem.require(len(target_resource_ids) == len(set(target_resource_ids)),
                'Duplicate skeleton resource ID')
    required_skeletons = {resource_id for resources in component_resources.values()
                          for resource_id in resources}
    skeletons = target.get('skeletons')
    bem.require(isinstance(skeletons, dict) and set(skeletons) == required_skeletons,
                'BEM 1.6 requires a skeleton for every skinned target resource')

    resource_nodes = {}
    needs_animation = False
    for resource_id, skeleton in skeletons.items():
        resource_nodes[resource_id], animated = _validate_skeleton(
            {'skeleton': skeleton}, payload_count, payload_lengths)
        needs_animation |= animated
    for component in manifest['target']['components']:
        paths = component.get('bone_paths')
        bind_space = component.get('bind_space')
        if paths is None and bind_space is None:
            bem.require(component['id'] not in skinned_components,
                        'Skinned component requires bone_paths and bind_space')
            continue
        bem.require(paths is not None and bind_space is not None,
                    'bone_paths and bind_space must be declared together')
        applicable_resources = component_resources[component['id']]
        bem.require(bool(applicable_resources),
                    'Static component must not declare bone_paths or bind_space')
        bem.require(isinstance(paths, dict) and set(paths) == set(applicable_resources) and
                    isinstance(bind_space, dict) and set(bind_space) == set(applicable_resources),
                    'Component bone_paths and bind_space must cover its target resources')
        for resource_id in applicable_resources:
            palette = paths[resource_id]
            valid_paths = resource_nodes[resource_id]
            bem.require(isinstance(palette, list) and 0 < len(palette) <= MAX_NODES and
                        len(palette) == len(set(palette)) and
                        all(path in valid_paths for path in palette),
                        'Invalid component bone_paths')
            binding = bind_space[resource_id]
            bem.require(isinstance(binding, dict) and set(binding) ==
                        {'mode', 'count', 'encoding', 'poses'} and binding['mode'] == 'package' and
                        binding['encoding'] == 'matrix4x4-f32-colmajor' and
                        type(binding['count']) is int and binding['count'] == len(palette),
                        'Invalid component bind_space')
            payload = binding['poses']
            bem.require(type(payload) is int and 0 <= payload < payload_count,
                        'Bindpose payload reference is invalid')
            if payload_lengths is not None:
                bem.require(payload_lengths[payload] == len(palette) * MATRIX_BYTES,
                            'Bindpose payload length differs from palette count')
    bem.require('skeleton-v1' in declared, 'Skeleton data requires skeleton-v1 capability')
    bem.require(not needs_animation or 'skeleton-animation-retarget-v1' in declared,
                'Animated skeleton drivers require skeleton-animation-retarget-v1 capability')
    bem_v15.validate_manifest(lower_for_v15(manifest), payload_count, 5)


def used_minor(manifest):
    return 6 if used(manifest) else None
