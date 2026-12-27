"""Create a BEM 2.0 client-side motion overlay from two local TRS recordings."""
from __future__ import annotations

from bisect import bisect_left
import json
import math
from pathlib import Path

import bem_v1 as bem


NEUTRAL = {'position': (0., 0., 0.), 'rotation': (0., 0., 0., 1.), 'scale': (1., 1., 1.)}
EPSILON = 1e-6


def _path(value):
    return (isinstance(value, str) and '\\' not in value and '\0' not in value and
            all(part not in ('', '.', '..') for part in value.split('/')))


def _unit(q):
    size = math.hypot(*q)
    bem.require(size > 0 and math.isfinite(size), 'Invalid zero or non-finite quaternion')
    return tuple(v / size for v in q)


def _interpolate(channel, a, b, u):
    if channel != 'rotation':
        return tuple((1-u)*x + u*y for x, y in zip(a, b))
    dot = sum(x*y for x, y in zip(a, b))
    if dot < 0:
        b, dot = tuple(-v for v in b), -dot
    if dot > 0.9995:
        return _unit(tuple((1-u)*x + u*y for x, y in zip(a, b)))
    angle = math.acos(dot)
    left, right = math.sin((1-u)*angle), math.sin(u*angle)
    return _unit(tuple(left*x + right*y for x, y in zip(a, b)))


def _delta(channel, a, b):
    if channel == 'position':
        return tuple(y-x for x, y in zip(a, b))
    if channel == 'scale':
        bem.require(all(x != 0 or y == 0 for x, y in zip(a, b)), 'Cannot express nonzero scale relative to zero')
        return tuple(y/x if x else 1. for x, y in zip(a, b))
    # q_base * q_delta = q_edited, in Unity xyzw component order.
    x, y, z, w = a
    i, j, k, r = b
    q = _unit((w*i-x*r-y*k+z*j, w*j+x*k-y*r-z*i, w*k-x*j+y*i-z*r, w*r+x*i+y*j+z*k))
    return tuple(-n for n in q) if q[3] < 0 else q


def _same(channel, a, b):
    sign = -1 if channel == 'rotation' and sum(x*y for x, y in zip(a, b)) < 0 else 1
    return all(abs(x-sign*y) <= EPSILON for x, y in zip(a, b))


def _curve(frames, channel):
    values = {}
    for frame in frames:
        bem.require(isinstance(frame, dict), 'Expected a key object')
        if channel not in frame:
            continue
        t, value = frame.get('t'), frame[channel]
        bem.require(type(t) in (int, float) and 0 <= t <= 1, 'Expected t in [0, 1]')
        bem.require(isinstance(value, list) and len(value) == len(NEUTRAL[channel]) and
                    all(type(v) in (int, float) and math.isfinite(v) for v in value), 'Invalid local TRS values')
        values[t] = _unit(value) if channel == 'rotation' else tuple(value)
    return sorted(values.items())


def _sample(channel, curve, t):
    if len(curve) == 1:
        return curve[0][1]
    index = bisect_left(curve, (t,))
    end, b = curve[index]
    if t == end:
        return b
    start, a = curve[index-1]
    return _interpolate(channel, a, b, (t-start)/(end-start))


def _changes(channel, reference, edited, mode='delta'):
    a, b = _curve(reference, channel), _curve(edited, channel)
    if mode == 'override' and (not a or not b):
        # Absolute keys are meaningful even on a newly added bone. A channel
        # absent from the edited recording remains under the game's control.
        return b
    if not a and not b:
        return []
    bem.require(a and b, 'Channel missing from one recording')
    # A single key is constant. For two sampled curves, never extrapolate past
    # either one's active interval, and sample both on the union of their keys.
    first = max(curve[0][0] if len(curve) > 1 else 0 for curve in (a, b))
    last = min(curve[-1][0] if len(curve) > 1 else 1 for curve in (a, b))
    bem.require(first < last, 'No common sampling interval')
    times = sorted({first, last, *(t for curve in (a, b) for t, _ in curve if first < t < last)})
    if mode == 'override':
        if all(_same(channel, _sample(channel, a, t), _sample(channel, b, t)) for t in times):
            return []
        # Use the reference only for change detection. Include the edited
        # curve's boundary values without computing a ratio or a rest delta.
        result = [(first, _sample(channel, b, first)), *((t, v) for t, v in b if first < t < last),
                  (last, _sample(channel, b, last))]
        if first == 0 and last == 1 and all(_same(channel, v, result[0][1]) for _, v in result):
            return result[:1]
        return result
    values = [_delta(channel, _sample(channel, a, t), _sample(channel, b, t)) for t in times]
    bem.require(all(math.isfinite(v) for key in values for v in key), 'Non-finite motion delta')
    changed = [not _same(channel, value, NEUTRAL[channel]) for value in values]
    if not any(changed):
        return []
    if first == 0 and last == 1 and all(changed) and all(_same(channel, v, values[0]) for v in values):
        return [(0, values[0])]
    # Preserve both neutral edges around each changed span. Keep separate
    # channels sparse so a rotation key cannot extend a translation interval.
    result = []
    for i, (t, value) in enumerate(zip(times, values)):
        if not any(changed[max(0, i-1):i+2]):
            continue
        if not changed[i]:
            value = NEUTRAL[channel]
        while len(result) >= 2:
            start, left = result[-2]
            middle, point = result[-1]
            if _same(channel, point, NEUTRAL[channel]):
                break
            if not _same(channel, point, _interpolate(channel, left, value, (middle-start)/(t-start))):
                break
            result.pop()
        result.append((t, value))
    return result


def export(reference, edited, state_id, target='world', animator='', layer=0, output=None, *,
           mode='delta', weight=1., fade_in=0., fade_out=0., loop=None):
    reference, edited = Path(reference), Path(edited)
    bem.require(mode in ('delta', 'override'), 'Expected delta or override motion mode')
    bem.require(type(state_id) is int and -(2**31) <= state_id < 2**31, '--state-id requires a signed 32-bit integer')
    bem.require(type(layer) is int and 0 <= layer < 2**31, '--layer requires a nonnegative 32-bit integer')
    bem.require(animator == '' or _path(animator), 'Expected an Animator path relative to the prefab root')
    bem.identity(target)
    if output:
        bem.require(Path(output).resolve() not in (reference.resolve(), edited.resolve()), 'Output cannot overwrite a recording')
    def bones(path):
        raw = bem.load_json(path)
        bem.require(isinstance(raw, dict) and isinstance(raw.get('bones'), dict), f'{path}: expected a bones object')
        return raw['bones']
    before, after = bones(reference), bones(edited)
    tracks, warnings = [], []
    options = {} if mode == 'delta' else {'mode': mode}
    for key, value, default in (('weight', weight, 1), ('fade_in', fade_in, 0), ('fade_out', fade_out, 0)):
        if type(value) not in (int, float) or (type(value) is float and not math.isfinite(value)):
            warnings.append(f'{key}: expected a finite number, using {default}')
            continue
        if not 0 <= value <= 1:
            warnings.append(f'{key}: clamped to [0,1]')
            value = min(1, max(0, value))
        if value != default:
            options[key] = value
    for path in sorted(after if mode == 'override' else before.keys() | after.keys()):
        if not _path(path):
            warnings.append(f'{path}: expected a child path relative to the prefab root')
            continue
        base = before.get(path, [])
        if (not isinstance(base, list) or (not base and mode != 'override') or
                not isinstance(after.get(path), list) or not after[path]):
            warnings.append(f'{path}: missing or empty bone recording')
            continue
        keys = {}
        for channel in NEUTRAL:
            try:
                changes = _changes(channel, base, after[path], mode)
            except (ValueError, ArithmeticError) as exc:
                warnings.append(f'{path}.{channel}: {exc}')
                continue
            for t, value in changes:
                keys.setdefault(t, {'t': t})[channel] = [0 if v == 0 else v for v in value]
        if keys:
            tracks.append(dict(state_id=state_id, path=path, keys=[keys[t] for t in sorted(keys)], **options))
    if not tracks:
        warnings.append('No changed motion channels')
    motion = dict(animator=animator, layer=layer, tracks=tracks)
    if isinstance(loop, bool):
        motion['loop'] = loop
    entry = dict(id=f'motion.{target}.{state_id}.{layer}', target=target, events=dict(motion=motion))
    plan = dict(version=1, entries=[entry])
    if output:
        bem.atomic_write(output, (json.dumps(plan, ensure_ascii=False, indent=2, allow_nan=False)+'\n').encode('utf-8'))
    return dict(format_version='2.0', conversion_ready=bool(tracks), prefab_plan=plan,
                output=str(output) if output else None, warnings=warnings,
                motion_summary=dict(tracks=len(tracks), keys=sum(len(t['keys']) for t in tracks)))
