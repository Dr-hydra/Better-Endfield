import targets from '../shared/targets.json' with { type: 'json' };
import groups from '../shared/weapon-groups.json' with { type: 'json' };

const byId = new Map(targets.map(t => [t.id, t]));
const invalid = () => { throw Object.assign(new Error('请选择对应分类的角色或武器。'), { status: 400 }); };
export function validateTargets(type, ids) {
  if (ids === undefined) return undefined;
  if (!Array.isArray(ids) || (ids.length && !['character', 'weapon'].includes(type))) invalid();
  if (ids.includes('universal')) {
    if (ids.length !== 1) invalid();
    return ids;
  }
  if (ids.some(id => byId.get(id)?.type !== type)) invalid();
  return [...new Set(ids)];
}

const aliases = {
  chr_0002_endminm: ['男管', '男管理员', '男主', '管理员男'],
  chr_0003_endminf: ['女管', '女管理员', '女主', '管理员女'],
  chr_0031_mifu: ['弥弗', '彌弗'], chr_0004_pelica: ['佩莉卡', '佩利卡', '佩里卡'],
  chr_0013_aglina: ['杰尔佩塔'], chr_0016_laevat: ['莱万丁', '莱瓦汀'],
  chr_0032_lizhiyan: ['决', '李知言'], chr_0025_ardelia: ['小羊'], chr_0005_chen: ['陈千羽'],
};
const normalize = s => s.normalize('NFKC').toLowerCase();
const names = targets.map(t => ({
  ...t, labels: [...new Set([t.id, t.name, t.nameEn, ...aliases[t.id] || []].map(normalize))],
}));

// Only for pre-catalog data. Prefer explicit titles, then original filenames,
// then descriptions. A signature weapon is often preceded by its wielder.
export function classify({ type, name, filenames = '', description = '' }) {
  if (type === 'module') return { type: 'module', ids: [] };
  if (!['skin', 'bem', 'character', 'weapon'].includes(type)) return { type: 'other', ids: [] };
  let weapon = type === 'weapon';
  for (const [index, source] of [name, filenames, description].entries()) {
    const s = normalize(source || '');
    weapon ||= /武器(?:mod|模型|替换|皮肤)|^武器|wpn_/.test(s);
    const matches = names.filter(t => t.labels.some(label => {
      if (/^[a-z]/.test(label)) return label.length > 2 && new RegExp('(^|[^a-z])' + RegExp.escape(label) + '([^a-z]|$)').test(s);
      if (label.length === 1) return s.startsWith(label) || s.split(/[\s、,，+&/_-]+/).includes(label);
      return s.includes(label);
    }));
    const weapons = matches.filter(t => t.type === 'weapon');
    if (weapons.length && (index < 2 || weapon)) return { type: 'weapon', ids: weapons.map(t => t.id) };
    if (weapon) continue;
    if (/全角色|全干员|角色通用/.test(s)) return { type: 'character', ids: ['universal'] };
    const characters = matches.filter(t => t.type === 'character').map(t => t.id);
    if (characters.some(id => /^chr_000[23]_/.test(id))) {
      return { type: 'character', ids: characters.filter(id => id !== 'chr_9000_endmin') };
    }
    if (characters.length) return { type: 'character', ids: characters };
  }
  return { type: weapon ? 'weapon' : 'character', ids: [] };
}

export function createCategories(db, transaction) {
  const save = (id, type, ids) => {
    db.prepare('UPDATE resources SET type=? WHERE id=?').run(type, id);
    db.prepare('DELETE FROM resource_targets WHERE resource_id=?').run(id);
    const add = db.prepare('INSERT INTO resource_targets(resource_id,target_id) VALUES (?,?)');
    for (const target of ids) add.run(id, target);
  };
  if (!db.prepare("SELECT 1 FROM sqlite_master WHERE type='table' AND name='resource_targets'").get()) {
    transaction(() => {
      db.exec('CREATE TABLE resource_targets (resource_id TEXT NOT NULL REFERENCES resources(id) ON DELETE CASCADE, target_id TEXT NOT NULL, PRIMARY KEY(resource_id,target_id)); CREATE INDEX target_resources ON resource_targets(target_id,resource_id)');
      const rows = db.prepare("SELECT r.*, (SELECT group_concat(u.filename,' ') FROM releases l JOIN uploads u ON l.file_id=u.id WHERE l.resource_id=r.id) AS filenames FROM resources r").all();
      for (const row of rows) {
        const result = classify(row);
        save(row.id, result.type, result.ids);
      }
    });
  }
  return {
    save,
    list: id => db.prepare('SELECT target_id FROM resource_targets WHERE resource_id=? ORDER BY rowid').all(id).map(r => r.target_id),
  };
}

export function applyTargetFilter(search, where, params) {
  const group = search.get('weaponGroup') || '';
  const ids = [...new Set(search.getAll('target').filter(Boolean))];
  if (!group && !ids.length) return;
  const clauses = [];
  if (group) {
    if (!groups.some(g => g.id === group)) invalid();
    where.push("r.type='weapon'");
  }
  const inGroup = targets.filter(t => t.group === group).map(t => t.id);
  if (ids.includes('unassigned') && !group) clauses.push("(r.type IN ('character','weapon') AND NOT EXISTS(SELECT 1 FROM resource_targets rt WHERE rt.resource_id=r.id))");
  for (const id of ids) if (id !== 'unassigned' && id !== 'universal' && !byId.has(id)) invalid();
  const selected = ids.length ? ids.filter(id => id !== 'unassigned' && (!group || inGroup.includes(id))) : inGroup;
  if (selected.length) {
    clauses.push('EXISTS(SELECT 1 FROM resource_targets rt WHERE rt.resource_id=r.id AND rt.target_id IN (' + selected.map(() => '?').join(',') + '))');
    params.push(...selected);
  }
  where.push(clauses.length ? '(' + clauses.join(' OR ') + ')' : '0');
}
