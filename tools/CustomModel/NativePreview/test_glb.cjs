// Compare dense and optimized exports of the same character and game build.
// node test_glb.cjs original.glb optimized.glb
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const {inflateSync, crc32} = require('node:zlib');
global.window = global;
require('../../../resources/bem-preview/gltf.js');
require('../../../resources/bem-preview/rig.js');

const [before, after] = process.argv.slice(2);
if (!after) throw Error('Expected two GLBs: original and optimized');
const load = path => new BemGltf('test', {}, fs.readFileSync(path));
const a = load(before), b = load(after);
const raw = (model, index) => model.view(model.doc.accessors[index].bufferView);
for (const key of ['nodes', 'scenes', 'skins', 'meshes', 'textures', 'materials', 'images'])
  assert.deepEqual(b.doc[key], a.doc[key], key);

// PNG chunk sizes may change when streaming rows to zlib. Compare scanlines.
const geometry = new Set(a.doc.skins.map(s => s.inverseBindMatrices));
for (const mesh of a.doc.meshes) for (const p of mesh.primitives) {
  geometry.add(p.indices);
  for (const index of Object.values(p.attributes)) geometry.add(index);
}
for (const index of geometry) {
  assert.deepEqual(b.doc.accessors[index], a.doc.accessors[index]);
  assert(raw(a,index).equals(raw(b,index)), 'geometry accessor ' + index);
}
function png(data) {
  const chunks = [];
  for (let at = 8; at < data.length;) {
    const length = data.readUInt32BE(at);
    if (crc32) assert.equal(crc32(data.subarray(at+4,at+8+length)), data.readUInt32BE(at+8+length));
    if (data.toString('ascii',at+4,at+8) === 'IDAT') chunks.push(data.subarray(at+8,at+8+length));
    at += length + 12;
  }
  return inflateSync(Buffer.concat(chunks));
}
for (const {bufferView, name} of a.doc.images) {
  const x = a.view(bufferView), y = b.view(bufferView);
  assert(x.subarray(0,33).equals(y.subarray(0,33)) && png(x).equals(png(y)), name);
}

const original = new BemRig({},a), optimized = new BemRig({},b);
let reduced = 0, tracks = 0;
assert.equal(b.doc.animations.length, a.doc.animations.length);
for (const [i, clip] of a.doc.animations.entries()) {
  const next = b.doc.animations[i];
  assert.equal(next.name, clip.name);
  assert.deepEqual(next.channels, clip.channels);
  assert.equal(next.samplers.length, clip.samplers.length);
  for (const [j, s] of clip.samplers.entries()) {
    const t = next.samplers[j];
    assert.equal(t.interpolation, s.interpolation);
    const times = raw(a,s.input), values = raw(a,s.output);
    const width = a.doc.accessors[s.output].type === 'VEC4' ? 16 : 12;
    const constant = times.length > 8 && values.subarray(width).equals(values.subarray(0,-width));
    const expected = constant ? Buffer.concat([times.subarray(0,4),times.subarray(-4)]) : times;
    assert(raw(b,t.input).equals(expected), clip.name + ' timeline ' + j);
    assert(raw(b,t.output).equals(constant ? values.subarray(0,width*2) : values), clip.name + ' values ' + j);
    if (constant) reduced++;
    tracks++;
  }
  const x = original.animation(a,i), y = optimized.animation(b,i);
  assert.equal(y.duration, x.duration);
  assert.equal(y.tracks, x.tracks);
  assert.equal(y.unbound, x.unbound);
  for (const f of [0, .13, .5, .87, 1]) {
    const pose = x.sample(f*x.duration), test = y.sample(f*y.duration);
    assert(test.length === pose.length && test.every((v,k) => Math.abs(v-pose[k]) < 1e-6), clip.name + ' pose ' + f);
  }
}
const beforeBytes = fs.statSync(before).size, afterBytes = fs.statSync(after).size;
console.log(after, b.doc.animations.length, 'clips,', tracks, 'tracks,', beforeBytes, '->', afterBytes, 'bytes');
if (reduced) {
  assert(afterBytes < beforeBytes, 'expected smaller GLB');
  console.log(reduced, 'constant tracks compressed,', beforeBytes - afterBytes, 'bytes saved');
} else {
  console.log('skip: 0 reducible constant tracks, size reduction was not tested');
}
