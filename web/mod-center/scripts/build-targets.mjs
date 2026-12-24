import { readFile, writeFile, mkdir, access } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import sharp from 'sharp';

const root = new URL('../', import.meta.url);
const read = async name => JSON.parse(await readFile(new URL(name, root), 'utf8'));
const { c, w } = await read('../src/data/combat-dict.min.json');
const models = '../../ui/BetterEndfieldNext.Core/Assets/model/';
const zh = await read(models + 'character-names.json');
const en = await read(models + 'character-names-en.json');
const out = new URL('public/targets/', root);
await mkdir(out, { recursive: true });
const targets = [];

async function add(id, type, name, nameEn, group, icon) {
  const source = new URL('../public/' + icon, root);
  const available = await access(source).then(() => true, () => false);
  if (available) {
    await sharp(fileURLToPath(source)).resize(88, 88, { fit: 'contain', background: '#0000' })
      .webp({ quality: 82 }).toFile(fileURLToPath(new URL(id + '.webp', out)));
  }
  targets.push({ id, type, name, nameEn, group, icon: available ? 'targets/' + id + '.webp' : '' });
}

for (const [id, entry] of Object.entries(c)) {
  await add(id, 'character', id === 'chr_0002_endminm' || id === 'chr_0003_endminf' ? zh[id] : entry.n, en[id] || entry.n, '', /^chr_000[23]_/.test(id) ? c.chr_9000_endmin.i : entry.i);
}
for (const [id, entry] of Object.entries(w)) {
  // A cosmetic variant can share its base weapon's name and icon.
  if (entry.i !== id && w[entry.i]?.n === entry.n) continue;
  await add(id, 'weapon', entry.n, entry.n, id.split('_')[1], 'icons/items/' + entry.i + '.png');
}
await writeFile(new URL('shared/targets.json', root), '[\n  ' + targets.map(item => JSON.stringify(item)).join(',\n  ') + '\n]\n');
