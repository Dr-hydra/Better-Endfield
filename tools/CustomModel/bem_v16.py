"""BEM 1.6 complete skeleton metadata and payload validation."""
from __future__ import annotations

import copy

import bem_v1 as bem

CAPABILITIES = ('skeleton-v1', 'skeleton-animation-retarget-v1')
TRS_BYTES = 40
MATRIX_BYTES = 64
MAX_NODES = 65536


def used(manifest):
    target = manifest.get('target', {})
    return 'skeletons' in target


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
    for component in lowered['target']['components']:
        component.pop('bone_paths', None)
        component.pop('bind_space', None)
    return lowered


def validate_manifest(manifest, payload_count, minor=None, payload_lengths=None):
    bem.require(minor in (None, 6), 'Skeleton packages require BEM 1.6')
    bem.require('option_groups' in manifest, 'BEM 1.6 requires a composable project')
    target = manifest.get('target', {})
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
        component_resources = {
            component['id']: (target_resource_ids if component.get('bone_names') else [])
            for component in target['components']
        }
    bem.require(len(target_resource_ids) == len(set(target_resource_ids)),
                'Duplicate skeleton resource ID')
    required_skeletons = {resource_id for resources in component_resources.values()
                          for resource_id in resources}
    skeletons = target.get('skeletons')
    bem.require(isinstance(skeletons, dict) and set(skeletons) == required_skeletons,
                'BEM 1.6 requires a skeleton for every skinned target resource')

    declared = set(manifest.get('required_capabilities', []))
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
    downgraded = lower_for_v15(manifest)
    import bem_v15
    bem_v15.validate_manifest(downgraded, payload_count, 5)

def used_minor(manifest):
    return 6 if used(manifest) else None
