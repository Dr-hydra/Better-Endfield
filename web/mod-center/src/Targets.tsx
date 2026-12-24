import { useState } from 'preact/hooks';
import categories from '../shared/types.json';
import targets from '../shared/targets.json';
import groups from '../shared/weapon-groups.json';
import { base, write, type Session, type Resource } from './api';
import { localizeMessage, type Language } from './messages';

const names = new Map(targets.map(item => [item.id, item]));
export function targetLabel(id: string, lang: Language) {
  if (id === 'universal') return lang === 'zh' ? '通用' : 'Universal';
  if (id === 'unassigned') return lang === 'zh' ? '未分类' : 'Unassigned';
  const item = names.get(id);
  return (lang === 'zh' ? item?.name : item?.nameEn) || id;
}

export function TargetPicker({ type, ids, lang, change, filter = false, group = '', onGroup }: {
  type: string; ids: string[]; lang: Language; change: (ids: string[]) => void;
  filter?: boolean; group?: string; onGroup?: (id: string) => void;
}) {
  const [expanded, setExpanded] = useState(!filter);
  const [search, setSearch] = useState('');
  const [editorGroup, setEditorGroup] = useState('');
  const t = (zh: string, en: string) => lang === 'zh' ? zh : en;
  if (type !== 'weapon' && type !== 'character') return null;
  const weapon = type === 'weapon';
  const selectedGroup = filter ? group : editorGroup;
  const label = weapon ? t('武器', 'Weapons') : t('角色', 'Characters');
  const query = search.trim().toLowerCase();
  const available = targets.filter(item => item.type === type && (!selectedGroup || item.group === selectedGroup)
    && (!query || [item.name, item.nameEn, item.id].some(name => name.toLowerCase().includes(query))));
  function toggle(id: string) {
    if (ids.includes(id)) change(ids.filter(value => value !== id));
    else if (!filter && id === 'universal') change([id]);
    else change([...ids.filter(value => filter || value !== 'universal'), id]);
  }
  function chooseGroup(value: string) {
    if (filter) { change([]); onGroup?.(value); }
    else setEditorGroup(value);
    setSearch(''); setExpanded(true);
  }
  const used = filter && (ids.length > 0 || group);
  return <div class={'target-picker panel' + (filter ? ' target-filter' : '')}>
    <div class="target-bar">
      <button type="button" class="target-toggle" aria-expanded={expanded} onClick={() => setExpanded(!expanded)}>
        {filter ? (weapon ? t('筛选武器', 'Filter weapons') : t('筛选角色', 'Filter characters')) : label}
        <span>{t('可多选', 'Multi-select')}</span><i aria-hidden="true">{expanded ? '−' : '+'}</i>
      </button>
      {weapon && <select aria-label={t('武器类型', 'Weapon type')} value={selectedGroup} onChange={e => chooseGroup(e.currentTarget.value)}>
        <option value="">{t('所有武器类型', 'All weapon types')}</option>
        {groups.map(g => <option key={g.id} value={g.id}>{lang === 'zh' ? g.name : g.nameEn}</option>)}
      </select>}
      {ids.map(id => <button key={id} type="button" class="target-chip" onClick={() => toggle(id)}>{targetLabel(id, lang)} ×</button>)}
      {used && <button type="button" class="target-clear" onClick={() => { change([]); onGroup?.(''); setSearch(''); }}>{t('重置', 'Reset')}</button>}
    </div>
    {expanded && <div class="target-options">
      <div class="target-tools">
        <input type="search" placeholder={weapon ? t('搜索武器', 'Search weapons') : t('搜索角色', 'Search characters')} aria-label={label} value={search} onInput={e => setSearch(e.currentTarget.value)} />
        {!selectedGroup && (filter ? ['universal', 'unassigned'] : ['universal']).map(id =>
          <button key={id} type="button" class={'filter-chip' + (ids.includes(id) ? ' active' : '')} aria-pressed={ids.includes(id)} onClick={() => toggle(id)}>{targetLabel(id, lang)}</button>)}
      </div>
      <div class="target-grid">
        {available.map(item => <button type="button" key={item.id} aria-pressed={ids.includes(item.id)} onClick={() => toggle(item.id)}>
          {item.icon ? <img loading="lazy" src={base + item.icon} alt="" /> : <i>{item.name[0]}</i>}
          <span>{targetLabel(item.id, lang)}</span></button>)}
        {!available.length && <small>{t('没有匹配项', 'No matches')}</small>}
      </div>
    </div>}
  </div>;
}

export function EditCategory({ resource, session, lang, onChanged }: {
  resource: Resource; session: Session; lang: Language; onChanged: () => void;
}) {
  const [type, setType] = useState(resource.type);
  const [ids, setIds] = useState(resource.target_ids);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const t = (zh: string, en: string) => lang === 'zh' ? zh : en;
  async function save() {
    setBusy(true); setError('');
    try { await write('resources/' + resource.id + '/category', 'PUT', { type, target_ids: ids }, session.csrf); onChanged(); }
    catch (e) { setError((e as Error).message); } finally { setBusy(false); }
  }
  return <details class="category-editor panel"><summary>{t('调整作品分类', 'Change category')}</summary>
    <select aria-label={t('资源类型', 'Type')} value={type} onChange={e => { setType(e.currentTarget.value); setIds([]); }}>
      {categories.map(item => <option value={item.id} key={item.id}>{lang === 'zh' ? item.name : item.nameEn}</option>)}
    </select>
    <TargetPicker key={type} type={type} lang={lang} ids={ids} change={setIds} />
    {error && <p role="alert">{localizeMessage(error, lang)}</p>}
    <button class="button primary" disabled={busy} onClick={save}>{t('保存分类', 'Save category')}</button>
  </details>;
}
