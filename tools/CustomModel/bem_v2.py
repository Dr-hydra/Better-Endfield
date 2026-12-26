"""BEM 2.0 authoring. Model data retains its established 1.x encoding.

The Prefab plan is declarative data. A payload key anywhere inside a plan
references this package's directory, including extension objects.
"""
from __future__ import annotations

import bem_v1 as bem

CAPABILITY = 'prefab-assembly-v1'


def model_present(m):
    return bool(m.get('meshes') or m.get('appearances') or m.get('component_rules'))


def defaults(m):
    """Supply empty tables for a plan-only project, without creating dummy geometry."""
    if m.get('schema') != 2:
        return
    m.setdefault('required_capabilities', [])
    target = m.get('target')
    bem.require(isinstance(target, dict), 'BEM 2.0 requires a target object')
    target.setdefault('components', [])
    if target.get('character_id') and 'resources' not in target:
        key = bem.identity(target['character_id'])
        target.setdefault('world_resource', key + '_postmodel')
        target.setdefault('ui_resource', key + '_uimodel')
    if model_present(m):
        return
    for field in ('meshes', 'textures', 'option_groups', 'component_rules'):
        m.setdefault(field, [])


def payload_refs(value, path='prefab_plan'):
    if isinstance(value, dict):
        for key, child in value.items():
            if key == 'payload':
                yield value, key, path + '.payload'
            else:
                yield from payload_refs(child, path + '.' + key)
    elif isinstance(value, list):
        for i, child in enumerate(value):
            yield from payload_refs(child, f'{path}[{i}]')


def _text(value, path):
    bem.require(isinstance(value, str) and value.strip(), f'{path} requires a non-empty string')


def _items(parent, key, path):
    items = parent.get(key, [])
    bem.require(isinstance(items, list), f'{path}.{key} must be an array')
    seen = set()
    for i, item in enumerate(items):
        prefix = f'{path}.{key}[{i}]'
        bem.require(isinstance(item, dict), f'{prefix} must be an object')
        if key != 'operations':
            _text(item.get('id'), prefix + '.id')
            bem.require(item['id'] not in seen, f'Duplicate ID in {path}.{key}: {item["id"]}')
            seen.add(item['id'])
        if 'platforms' in item:
            platforms = item['platforms']
            bem.require(isinstance(platforms, list) and all(isinstance(p, str) and p for p in platforms),
                        f'{prefix}.platforms must be an array of platform IDs')
        yield item, prefix


def validate_plan(plan, payload_count):
    bem.require(isinstance(plan, dict) and type(plan.get('version')) is int and plan['version'] == 1,
                'Expected prefab_plan.version 1')
    bem.require('entries' in plan, 'Expected prefab_plan.entries array')
    for obj, key, path in payload_refs(plan):
        n = obj[key]
        bem.require(type(n) is int and 0 <= n < payload_count, f'{path} is outside the payload directory')
    for resource, path in _items(plan, 'resources', 'prefab_plan'):
        if 'kind' in resource:
            _text(resource['kind'], path + '.kind')
    for entry, path in _items(plan, 'entries', 'prefab_plan'):
        _text(entry.get('target'), path + '.target')
        for node, location in _items(entry, 'nodes', path):
            _text(node.get('name'), location + '.name')
            if node.get('parent') is not None:
                bem.require(isinstance(node['parent'], str), f'{location}.parent must be a path or node ID')
            for name, size in (('position', 3), ('rotation', 4), ('scale', 3)):
                if name in node:
                    vector = node[name]
                    bem.require(isinstance(vector, list) and len(vector) == size and
                                all(type(n) in (int, float) for n in vector),
                                f'{location}.{name} requires {size} numbers')
            if 'active' in node:
                bem.require(type(node['active']) is bool, f'{location}.active must be a boolean')
        for group, location in _items(entry, 'cloth', path):
            roots = group.get('roots')
            bem.require(isinstance(roots, list) and roots and all(isinstance(r, str) and r for r in roots),
                        f'{location}.roots requires bone paths')
            if 'template' in group:
                _text(group['template'], location + '.template')
            if 'parameters' in group:
                bem.require(isinstance(group['parameters'], dict), f'{location}.parameters must be an object')
        for op, location in _items(entry, 'operations', path):
            _text(op.get('op'), location + '.op')
        if 'bundle' in entry:
            b = entry['bundle']
            bem.require(isinstance(b, dict) and 'payload' in b, f'{path}.bundle requires a payload')
            _text(b.get('asset_path'), path + '.bundle.asset_path')
            _text(b.get('platform'), path + '.bundle.platform')


def validate_manifest(m, payload_count, payload_lengths=None):
    bem.require(type(m.get('schema')) is int and m['schema'] == 2, 'Expected BEM 2.0 schema 2')
    bem.require(m.get('format_version', '2.0') == '2.0', 'BEM 2.0 requires format_version 2.0')
    caps = m.get('required_capabilities', [])
    bem.require(isinstance(caps, list) and all(isinstance(c, str) and c for c in caps),
                'Invalid BEM capabilities')
    if 'prefab_plan' in m:
        validate_plan(m['prefab_plan'], payload_count)
    if model_present(m):
        # Never mutate the saved manifest or pass plan-only capabilities to
        # legacy geometry validators. 1.6 skeleton validation remains opt-in.
        geometry = dict(m, schema=1, required_capabilities=[c for c in caps if c != CAPABILITY])
        geometry.pop('prefab_plan', None)
        if 'resources' in geometry['target']:
            # Keep the new owner kind in the authored manifest. The legacy
            # validator below only needs receiver and draw contracts.
            import bem_v14
            target = geometry['target']
            bem_v14.validate_resources(target, extended=True)
            rows = [{k: row[k] for k in ('id', 'name', 'asset_path', 'platforms', 'lod')}
                    for row in target['resources']]
            geometry['target'] = dict(target, kind='character', resources=rows)
        if 'skeletons' in geometry['target']:
            import bem_v16
            return bem_v16.validate_manifest(geometry, payload_count, 6, payload_lengths, single_root=True)
        return bem.validate_manifest(geometry, payload_count, payload_lengths=payload_lengths)
    bem.identity(m['package_id'])
    for key in ('name', 'author', 'version'):
        _text(m.get(key), key)
    target = m.get('target')
    bem.require(isinstance(target, dict), 'BEM 2.0 requires a target object')
    if 'resources' in target:
        import bem_v14
        bem_v14.validate_resources(target, extended=True)
    else:
        bem.require('kind' not in target and 'id' not in target, 'Explicit targets require resources')
        owner = bem.identity(target.get('character_id'))
        world = bem.identity(target.get('world_resource', owner + '_postmodel'))
        ui = bem.identity(target.get('ui_resource', owner + '_uimodel'))
        bem.require(world != ui, 'Duplicate target resource roots')
    bem.require(m.get('prefab_plan', {}).get('entries'), 'BEM 2.0 needs geometry or a Prefab entry')
    for field in ('meshes', 'textures', 'option_groups', 'component_rules'):
        bem.require(isinstance(m.get(field, []), list), f'{field} must be an array')


def select_entries(m, resource=None, platform=None):
    """Report target applicability. Actual attachment is resolved on the player's machine."""
    target = m['target']
    resources = target.get('resources', [])
    names = {r['id']: r['name'] for r in resources}
    if not resources:
        names = {key: target[key + '_resource'] for key in ('world', 'ui') if key + '_resource' in target}
    available = {key for r in resources if not platform or platform in r['platforms']
                 for key in (r['id'], r['name'])}

    def matches_platform(item):
        return (not platform or (item.get('platform', platform) == platform and
                ('platforms' not in item or platform in item['platforms'])))

    def applicable(entry):
        key = entry['target']
        if resource and names.get(key, key) != names.get(resource, resource):
            return False
        if resources and platform and key not in available:
            return False
        if 'bundle' in entry and not any(entry.get(field) for field in ('nodes', 'cloth', 'operations', 'events')):
            return matches_platform(entry) and matches_platform(entry['bundle'])
        return matches_platform(entry)

    return [item for item in m.get('prefab_plan', {}).get('entries', []) if applicable(item)]
