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


def matches_platform(item, platform):
    return not platform or (item.get('platform', platform) == platform and
                            ('platforms' not in item or platform in item['platforms']))


def select_entries(m, resource=None, platform=None):
    """Report target applicability. Actual attachment is resolved on the player's machine."""
    target = m['target']
    resources = target.get('resources', [])
    names = {r['id']: r['name'] for r in resources}
    if not resources:
        names = {key: target[key + '_resource'] for key in ('world', 'ui') if key + '_resource' in target}
    available = {key for r in resources if not platform or platform in r['platforms']
                 for key in (r['id'], r['name'])}

    def applicable(entry):
        key = entry['target']
        if resource and names.get(key, key) != names.get(resource, resource):
            return False
        if resources and platform and key not in available:
            return False
        if 'bundle' in entry and not any(entry.get(field) for field in ('nodes', 'cloth', 'operations', 'events')):
            return matches_platform(entry, platform) and matches_platform(entry['bundle'], platform)
        return matches_platform(entry, platform)

    def selected(entry):
        if not platform:
            return entry
        row = dict(entry)
        for key in ('cloth', 'operations', 'nodes'):
            if key in row:
                row[key] = [x for x in row[key] if matches_platform(x, platform)]
        if 'bundle' in row and not matches_platform(row['bundle'], platform):
            del row['bundle']
        return row

    return [selected(item) for item in m.get('prefab_plan', {}).get('entries', []) if applicable(item)]


def event_scopes(m, entries, platform=None, resource=None):
    """Report scope separately for live actions and shared template edits."""
    plan, target = m.get('prefab_plan', {}), m['target']
    effects, shared, scopes, warnings = {}, set(), [], []
    for row in target.get('resources', []):
        if (target.get('kind') != 'effect' and '/gameplay/effects/' not in row['asset_path']):
            continue
        if not matches_platform(row, platform) or (resource and resource not in (row['id'], row['name'])):
            continue
        effects[row['id']] = effects[row['name']] = row['name']
    for part in target.get('components', []):
        key = part.get('resource')
        if key in effects:
            shared.add(effects[key])
    for entry in entries:
        events = entry.get('events')
        limited = isinstance(events, dict) and 'scope' in events
        if limited:
            scope = events['scope']
            label = dict(entry=entry['id'], target=entry['target'])
            if (isinstance(scope, dict) and scope and
                    scope.keys() <= {'caster', 'target', 'attached_to', 'mount'} and
                    all(isinstance(value, str) and value for value in scope.values()) and
                    ('mount' not in scope or 'attached_to' in scope)):
                scopes.append(dict(label, scope=scope))
            else:
                warnings.append(dict(label, reason='invalid_event_scope'))
        if entry['target'] not in effects:
            continue
        template = any(entry.get(k) for k in ('nodes', 'operations', 'cloth', 'bundle'))
        if template or (isinstance(events, dict) and not limited):
            shared.add(effects[entry['target']])
        if template and limited:
            warnings.append(dict(label, reason='scope_only_applies_to_events'))
    declared = plan.get('scope') == 'global' or any(e.get('scope') == 'global' for e in plan.get('entries', []))
    return dict(global_scope=declared or bool(shared), shared_effects=sorted(shared), event_scopes=scopes,
                scope_warnings=warnings)


def native_sources(m, entries, platform=None):
    """Describe the dependencies actually referenced by this selection.

    Missing optional sources are reported, never used to reject the rest of
    the plan. No attempt is made to load an installed game from the CLI.
    """
    target = m['target']
    catalog = {item['id']: item for item in m.get('prefab_plan', {}).get('resources', [])}
    targets = {r['id']: r['name'] for r in target.get('resources', [])}
    if not targets:
        targets.update({role: target.get(role + '_resource', role) for role in ('world', 'ui')})
    refs, notes = [], []
    needs_game = False
    for entry in entries:
        receiver = targets.get(entry['target'], entry['target'])
        for op in entry.get('operations', []) + entry.get('cloth', []):
            kind = op.get('op', 'cloth')
            if kind in ('set_light', 'set_particle', 'set_trail'):
                needs_game = True
            if kind == 'copy' and 'source' in op:
                ref, expected = op['source'], 'native-node'
                needs_game = True
            elif kind in ('set_material', 'cloth', 'set_cloth') and 'profile' in op:
                ref = op['profile']
                expected = 'native-material' if kind == 'set_material' else 'native-cloth'
            else:
                continue
            spec = catalog.get(ref) if isinstance(ref, str) else None
            label = dict(entry=entry['id'], id=ref, kind=expected, target=receiver)
            if not spec or spec.get('kind') != expected or not isinstance(spec.get('source'), str) or not spec['source']:
                notes.append(dict(label, reason='missing_or_mismatched_source'))
                continue
            if not matches_platform(spec, platform):
                notes.append(dict(label, reason='source_on_other_platform'))
                continue
            source = spec['source']
            role = spec.get('resource', 'auto' if expected == 'native-node' else 'world')
            if role in ('', 'auto'):
                role = 'ui' if receiver == 'ui' or receiver.endswith('_uimodel') else 'world'
            if role in ('ui', 'world'):
                role = source + ('_uimodel' if role == 'ui' else '_postmodel')
            row = dict(label, source=source, resource=role)
            if expected == 'native-node':
                row['path'] = op.get('path', spec.get('path'))
                if not row['path']:
                    notes.append(dict(label, reason='source_node_path_missing'))
            if expected == 'native-cloth' and not spec.get('name'):
                notes.append(dict(label, reason='source_template_missing'))
            if expected == 'native-material' and not (spec.get('name') or spec.get('path')):
                notes.append(dict(label, reason='source_material_missing'))
            if expected == 'native-material' and (spec.get('textures') or spec.get('path')):
                needs_game = True
            if row not in refs:
                refs.append(row)
    return dict(native_sources=refs, source_warnings=notes, requires_game_assembly=needs_game)
