import { useEffect, useRef, useState } from "preact/hooks";
import { draftKeys, readLocal, saveLocal } from "./storage";
import type { JSX } from "preact";
import categories from "../shared/types.json";
import { ApiError, authRequest, base, blankDraft, request, updateProfile, write, type Catalog, type Draft, type Release, type Resource, type Session } from "./api";
import { TargetPicker, EditCategory, targetLabel } from './Targets';
import { Announcements } from './Announcements';
import { Community } from './Community';
import { UploadEditor } from './UploadEditor';
import { VisibilityControls, visibilityLabel } from './VisibilityControls';
import { BanDialog, type BanTarget } from './BanDialog';
import { UserManagement } from './UserManagement';
import { localizeMessage, type Language } from "./messages";
import { supporterCutoffDate, supporterNames } from "./supporters.generated";

const text = (lang: Language, zh: string, en: string) => lang === "zh" ? zh : en;
const category = (id: string) => categories.find(item => item.id === id) || categories[categories.length - 1];
const categoryName = (item: ReturnType<typeof category>, lang: Language) => lang === "zh" ? item.name : item.nameEn;
const categoryHint = (item: ReturnType<typeof category>, lang: Language) => lang === "zh" ? item.hint : item.hintEn;
const date = (value: number, lang: Language) => new Intl.DateTimeFormat(lang === "zh" ? "zh-CN" : "en-US", { year: "numeric", month: "short", day: "numeric" }).format(value);
const hostname = (value: string, lang: Language) => { try { return new URL(value).hostname; } catch { return text(lang, "下载地址", "download link"); } };
const releaseName = (release: Release, lang: Language) => release.version || (release.number === 1 ? text(lang, "初次发布", "Initial release") : text(lang, `第 ${release.number} 次发布`, `Release ${release.number}`));
const routeOf = () => location.hash.replace(/^#\/?/, "").split("?")[0] || "explore";
const go = (route: string) => { location.hash = `#/${route}`; };
const emptyCatalog: Catalog = { items: [], counts: {}, total: 0, page: 1, pages: 1 };
const formatCutoffDate = (value: string, lang: Language) => {
  const [year, month, day] = value.split("-").map(Number);
  return lang === "zh" ? `${year}年${month}月${day}日` : `${month}/${day}/${year}`;
};

function Icon({ name, size = 20 }: { name: string; size?: number }) {
  const paths: Record<string, string> = {
    discover: "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18ZM16 8l-3 5-5 3 3-5 5-3Z",
    plus: "M12 5v14M5 12h14", user: "M8 7a4 4 0 1 0 8 0 4 4 0 0 0-8 0ZM4 21v-2a8 8 0 0 1 16 0v2",
    arrow: "M5 12h14m-6-6 6 6-6 6", external: "M14 3h7v7m0-7L10 14M10 3H4v17h17v-6",
    search: "M10 3a7 7 0 1 0 0 14 7 7 0 0 0 0-14Zm5 12 6 6", chevron: "m9 5 7 7-7 7",
    layers: "m12 3 10 5-10 5L2 8l10-5ZM2 12l10 5 10-5M2 16l10 5 10-5",
    edit: "m15 3 6 6-12 12H3v-6L15 3Zm-3 3 6 6", back: "M19 12H5m6-6-6 6 6 6",
    moon: "M20 15a9 9 0 0 1-11-11 9 9 0 1 0 11 11Z", sun: "M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8ZM12 1v3m0 16v3M1 12h3m16 0h3M4 4l2 2m12 12 2 2M20 4l-2 2M6 18l-2 2",
    github: "M9 19c-4 1-4-2-6-2m12 5v-4a4 4 0 0 0-1-3c3 0 6-1 6-5a4 4 0 0 0-1-3c0-1 0-2-1-3l-3 1a12 12 0 0 0-6 0L6 4c-1 1-1 2-1 3a4 4 0 0 0-1 3c0 4 3 5 6 5a4 4 0 0 0-1 3v4",
    mail: "M3 5h18v14H3zM3 6l9 7 9-7",
    heart: "M20.8 8.7c0 5.1-8.8 10.3-8.8 10.3S3.2 13.8 3.2 8.7A4.7 4.7 0 0 1 12 6.1a4.7 4.7 0 0 1 8.8 2.6Z",
  };
  return <svg width={size} height={size} viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="1.6" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true"><path d={paths[name] || paths.layers} /></svg>;
}

function ResourceCover({ resource, large = false, lang }: { resource: Resource; large?: boolean; lang: Language }) {
  const source = large ? resource.cover : resource.thumbnail;
  const [broken, setBroken] = useState(false);
  useEffect(() => setBroken(false), [source]);
  const kind = category(resource.type);
  return <div class={`resource-cover type-${resource.type} ${large ? "large" : ""}`}>
    {source && !broken ? <img src={source} decoding="async" alt={`${resource.name} ${text(lang, "封面", "cover")}`} loading="lazy" referrerPolicy="no-referrer" onError={() => setBroken(true)} /> : <div class="cover-placeholder"><Icon name="layers" size={large ? 72 : 48} /><span>{kind.code}</span><small>ENDFIELD COMMUNITY</small></div>}
    <span class="cover-type">{categoryName(kind, lang)}</span>
  </div>;
}

export default function App() {
  const [route, setRoute] = useState(routeOf);
  const scrollToCatalog = useRef(false);
  const [theme, setTheme] = useState(() => readLocal("be-theme") || "light");
  const [lang, setLang] = useState<Language>(() => readLocal("be-lang") === "en" ? "en" : "zh");
  const [session, setSession] = useState<Session>({ user: null, csrf: "", githubEnabled: false, emailEnabled: false, email: "", canUploadFiles: false, isAdmin: false });
  const [sessionLoading, setSessionLoading] = useState(true);
  const [loadedCatalog, setCatalog] = useState<{ scope: string; data: Catalog } | null>(null);
  const [selectedType, selectType] = useState("");
  const [targets, setTargets] = useState<string[]>([]);
  const [weaponGroup, setWeaponGroup] = useState("");
  function setSelectedType(type: string) {
    selectType(type); setTargets([]); setWeaponGroup("");
  }
  const [search, setSearch] = useState("");
  const [debounced, setDebounced] = useState("");
  const [sort, setSort] = useState("updated");
  const [page, setPage] = useState(1);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState("");
  const [notice, setNotice] = useState("");
  const [resource, setResource] = useState<Resource | null>(null);
  const [hiddenStatus, setHiddenStatus] = useState<{ visibility: string; reason: string } | null>(null);
  const [visibilityFilter, setVisibilityFilter] = useState('');
  const [revision, setRevision] = useState(0);
  const [deletePrompt, setDeletePrompt] = useState(false);
  const [manageTab, setManageTab] = useState<'works' | 'users'>('works');
  const [banTarget, setBanTarget] = useState<BanTarget | null>(null);
  const [authOpen, setAuthOpen] = useState(false);
  const [authPurpose, setAuthPurpose] = useState<"login" | "bind">("login");
  const mine = route === "mine";
  const manage = route === 'manage';
  const listing = route === "explore" || mine || manage;
  // A failed refresh can keep a list only in the same account and view.
  const scope = JSON.stringify([route, session.user?.id, session.isAdmin, manageTab, visibilityFilter]);
  const catalog = loadedCatalog?.scope === scope ? loadedCatalog.data : emptyCatalog;
  const editor = route === "publish" || route.startsWith("edit/") || route.startsWith("release/");
  const editing = route.startsWith("edit/");
  const releasing = route.startsWith("release/");
  const resourceId = route.includes("/") ? route.split("/")[1] : "";
  const total = Object.values(catalog.counts).reduce((sum, value) => sum + value, 0);
  const t = (zh: string, en: string) => text(lang, zh, en);

  useEffect(() => {
    const changed = () => { setRoute(routeOf()); setError(""); setNotice(""); setDeletePrompt(false); setBanTarget(null); if (!scrollToCatalog.current) window.scrollTo(0, 0); };
    addEventListener("hashchange", changed); return () => removeEventListener("hashchange", changed);
  }, []);
  useEffect(() => {
    if (route === "explore" && scrollToCatalog.current) {
      scrollToCatalog.current = false;
      document.getElementById("catalog")?.scrollIntoView();
    }
  }, [route, selectedType]);
  useEffect(() => { document.documentElement.dataset.theme = theme; saveLocal("be-theme", theme); }, [theme]);
  useEffect(() => { document.documentElement.lang = lang === "zh" ? "zh-CN" : "en"; document.title = lang === "zh" ? "终末地下载站 · Better Endfield" : "Better Endfield Downloads"; saveLocal("be-lang", lang); }, [lang]);
  useEffect(() => {
    request<Session>("session").then(setSession).catch(reason => setError(reason.message)).finally(() => setSessionLoading(false));
  }, []);
  useEffect(() => { const timer = setTimeout(() => setDebounced(search), 250); return () => clearTimeout(timer); }, [search]);
  useEffect(() => setPage(1), [selectedType, targets, weaponGroup, debounced, sort, mine, manage, visibilityFilter]);
  useEffect(() => {
    if (!listing || (mine && !session.user) || (manage && (!session.isAdmin || manageTab !== 'works'))) return;
    let stale = false;
    setLoading(true); setError("");
    const params = new URLSearchParams({ type: selectedType, q: debounced, sort, page: String(page), mine: mine ? "1" : "0", manage: manage ? '1' : '0', visibility: manage ? visibilityFilter : '' });
    if (weaponGroup) params.set("weaponGroup", weaponGroup);
    for (const id of targets) params.append("target", id);
    request<Catalog>(`resources?${params}`).then(result => { if (!stale) { if (page > result.pages) setPage(result.pages); setCatalog({ scope, data: result }); } }).catch(reason => { if (!stale) setError(reason.message); }).finally(() => { if (!stale) setLoading(false); });
    return () => { stale = true; };
  }, [listing, mine, manage, manageTab, session.isAdmin, session.user?.id, selectedType, targets, weaponGroup, debounced, sort, page, revision, visibilityFilter]);
  useEffect(() => {
    if (!resourceId) { setResource(null); setHiddenStatus(null); return; }
    let stale = false;
    setResource(null); setHiddenStatus(null); setLoading(true); setError("");
    request<Resource>(`resources/${resourceId}`).then(result => { if (!stale) setResource(result); }).catch(reason => { if (!stale) { if (reason instanceof ApiError && reason.details.visibility) setHiddenStatus({ visibility: reason.details.visibility, reason: reason.details.reason || '' }); else setError(reason.message); } }).finally(() => { if (!stale) setLoading(false); });
    return () => { stale = true; };
  }, [resourceId, revision, session.user?.id]);
  useEffect(() => {
    const hint = location.hash.split("?")[1];
    if (hint === "login=unavailable") setNotice("登录暂未开放。你可以先浏览作品和预览发布表单。");
    if (hint === "login=failed") setError("GitHub 登录未完成，请重试。");
    if (hint === "login=banned") setError("该账号已被封禁，无法登录。");
  }, [route]);

  function login() {
    if (session.githubEnabled && !session.emailEnabled) { location.href = `${base}auth/github`; return; }
    if (!session.githubEnabled && !session.emailEnabled) { setNotice("登录暂未开放。你可以先浏览作品和预览发布表单。"); return; }
    setAuthPurpose("login"); setAuthOpen(true);
  }
  function filter(id: string) {
    if (route === "explore") document.getElementById("catalog")?.scrollIntoView();
    else scrollToCatalog.current = true;
    setSelectedType(id); setPage(1);
    if (route !== "explore") go("explore");
  }
  function turnPage(next: number) {
    setPage(next); document.getElementById('catalog')?.scrollIntoView();
  }
  async function logout() {
    try { await write("logout", "POST", {}, session.csrf); setSession({ ...session, user: null, csrf: "", email: "", canUploadFiles: false, isAdmin: false }); go("explore"); } catch (reason) { setError((reason as Error).message); }
  }
  async function remove() {
    if (!resource) return;
    try { await write(`resources/${resource.id}`, "DELETE", {}, session.csrf); setDeletePrompt(false); setRevision(value => value + 1); go(owned ? "mine" : "manage"); } catch (reason) { setError((reason as Error).message); }
  }
  const nav = [ { id: "explore", title: text(lang, "发现作品", "Explore"), icon: "discover" }, { id: "mine", title: text(lang, "我的发布", "My works"), icon: "user" }, { id: "publish", title: text(lang, "发布作品", "Publish"), icon: "plus" }, { id: "thanks", title: text(lang, "感谢名单", "Thanks"), icon: "heart" }, ...(session.isAdmin ? [{ id: "manage", title: t("管理作品", "Manage"), icon: "edit" }] : []) ];
  const navButtons = nav.map(item => <button key={item.id} class={(item.id === route || (item.id === "publish" && editor)) ? "active" : ""} onClick={() => go(item.id)}><Icon name={item.icon} /><span>{item.title}</span></button>);
  const owned = resource?.author.id === session.user?.id;

  return <div class="app-shell mod-center">
    <aside class="side-rail">
      <button class="brand" onClick={() => go("explore")} aria-label={t("下载站首页", "Download site home")}><span>BE</span><b>BETTER ENDFIELD<br />{t("下载站", "DOWNLOADS")}</b></button>
      <nav aria-label={t("主导航", "Main navigation")}>{navButtons}<div class="rail-divider" /><span class="rail-label">{t("按类型发现", "BROWSE BY TYPE")}</span>{categories.map(item => <button key={item.id} class={`type-nav ${listing && !mine && selectedType === item.id ? "active" : ""}`} onClick={() => filter(item.id)}><i>{item.code.slice(0, 2)}</i><span>{categoryName(item, lang)}</span></button>)}</nav>
      <div class="rail-bottom"><div class="rail-tools"><button class="theme-toggle" aria-label={theme === "light" ? t("切换深色模式", "Switch to dark mode") : t("切换浅色模式", "Switch to light mode")} onClick={() => setTheme(theme === "light" ? "dark" : "light")}><Icon name={theme === "light" ? "moon" : "sun"} size={17} /></button><button class="language-toggle" aria-label={t("切换语言", "Switch language")} onClick={() => setLang(lang === "zh" ? "en" : "zh")}>{lang === "zh" ? "EN" : "中"}</button></div><span>ENDFIELD COMMUNITY<br /><b>CREATE. SHARE. DISCOVER.</b></span></div>
    </aside>
    <header class="mobile-header"><button class="brand compact" onClick={() => go("explore")}><span>BE</span><b>{t("下载站", "DOWNLOADS")}</b></button><button class="mobile-language" aria-label={t("切换语言", "Switch language")} onClick={() => setLang(lang === "zh" ? "en" : "zh")}>{lang === "zh" ? "EN" : "中"}</button><button class="mobile-theme" aria-label={t("切换主题", "Switch theme")} onClick={() => setTheme(theme === "light" ? "dark" : "light")}><Icon name={theme === "light" ? "moon" : "sun"} /></button><button class="mobile-login" onClick={session.user ? logout : login}>{session.user?.login || t("登录", "Sign in")}</button></header>
    <div class="top-status"><span><i class="status-dot" />ENDFIELD / {t("下载站", "DOWNLOADS")}</span><div class="account-actions"><button class="language-toggle top-language" onClick={() => setLang(lang === "zh" ? "en" : "zh")} aria-label={t("切换语言", "Switch language")}>{lang === "zh" ? "EN" : "中"}</button>{session.user && <button onClick={logout}>{t("退出", "Sign out")}</button>}<button class="profile-button" onClick={session.user ? () => go("mine") : login}>{session.user?.avatar ? <img src={session.user.avatar} alt="" referrerPolicy="no-referrer" /> : <Icon name={session.user ? "user" : "github"} size={18} />}{sessionLoading ? t("正在连接…", "Connecting…") : session.user?.login || t("登录", "Sign in")}</button></div></div>
    <div class="page-content">
      {notice && <div class="portal-notice" role="status"><span>{localizeMessage(notice, lang)}</span><button onClick={() => setNotice("")} aria-label={t("关闭提示", "Dismiss notice")}>×</button></div>}
      {error && <div class="portal-notice error" role="alert"><span>{localizeMessage(error, lang)}</span><button onClick={() => setError("")} aria-label={t("关闭错误", "Dismiss error")}>×</button></div>}
      {hiddenStatus && <section class="hidden-work-notice panel" role="status"><Icon name="layers" size={38} /><h2>{hiddenStatus.visibility === 'admin-hidden' ? t('此作品已被管理员隐藏', 'This work is hidden by an administrator') : t('此作品已被作者隐藏', 'This work is hidden by the author')}</h2><p>{t('暂时无法查看、评论或下载此作品。', 'This work cannot currently be viewed, commented on, or downloaded.')}</p>{hiddenStatus.reason && <p class="visibility-reason">{t('原因：', 'Reason: ')}{hiddenStatus.reason}</p>}{!session.user && <button class="button secondary" onClick={login}>{t('作者或管理员登录', 'Sign in as author or administrator')}</button>}</section>}
      {resource && (editor || route.startsWith('resource/')) && <VisibilityControls key={`${resource.id}-${revision}`} resource={resource} session={session} lang={lang} onChanged={() => setRevision(value => value + 1)} />}
      {listing && <>
        {manage && session.isAdmin && <div class="manage-bar"><div class="manage-tabs" role="tablist" aria-label={t('管理分类', 'Management sections')}><button class={`filter-chip ${manageTab === 'works' ? 'active' : ''}`} role="tab" aria-selected={manageTab === 'works'} onClick={() => setManageTab('works')}>{t('作品管理', 'Works')}</button><button class={`filter-chip ${manageTab === 'users' ? 'active' : ''}`} role="tab" aria-selected={manageTab === 'users'} onClick={() => setManageTab('users')}>{t('用户封禁', 'Users')}</button></div>{manageTab === 'works' && <label class="manage-visibility-filter"><span>{t('展示状态', 'Visibility')}</span><select value={visibilityFilter} onChange={event => setVisibilityFilter(event.currentTarget.value)}><option value="">{t('全部状态', 'All states')}</option><option value="public">{t('公开展示', 'Public')}</option><option value="author-hidden">{t('作者隐藏', 'Hidden by author')}</option><option value="admin-hidden">{t('管理员隐藏', 'Hidden by admin')}</option></select></label>}</div>}
        {!mine && !manage && <section class="portal-hero panel"><Announcements lang={lang} /><div class="hero-index"><div class="hero-index-heading"><span>COMMUNITY / {t("创作目录", "CATALOG")}</span><Icon name="layers" size={23} /></div>{categories.map((item, index) => <button key={item.id} onClick={() => filter(item.id)}><span class="index-number">0{index + 1}</span><span><strong>{categoryName(item, lang)}</strong><small>{categoryHint(item, lang)}</small></span><Icon name="chevron" size={16} /></button>)}<div class="hero-index-foot"><span>{t("全部作品", "All works")} · {total}</span><i class="status-dot" /></div></div></section>}
        <section id="catalog" class="catalog-heading"><div><span class="eyebrow">{manage ? t("MANAGE / 作品管理", "MANAGE") : mine ? t("YOUR COLLECTION / 创作管理", "YOUR COLLECTION") : t("EXPLORE / 作品目录", "EXPLORE")}</span><h2>{manage ? t("管理作品", "Manage works") : mine ? t("我的发布", "My works") : t("浏览作品", "Browse works")}<span>{catalog.total}</span></h2></div>{mine ? <button class="button primary" onClick={() => go("publish")}><Icon name="plus" size={17} />{t("发布作品", "Publish")}</button> : <span class="catalog-caption">{t("每一个想法，都可以从这里开始。", "Every idea can start here.")}</span>}</section>
        {mine && session.user && <ProfileEditor session={session} lang={lang} onSaved={setSession} onError={setError} onNotice={setNotice} />}
        {mine && session.user && session.emailEnabled && <section class="account-email panel"><div><strong>{t("邮箱登录", "Email sign-in")}</strong><p>{session.email ? t(`已绑定 ${session.email}`, `Linked: ${session.email}`) : t("绑定邮箱后，也可以用验证码登录并管理这些作品。", "Link an email to sign in with a code and manage these works.")}</p></div>{!session.email && <button class="button secondary" onClick={() => { setAuthPurpose("bind"); setAuthOpen(true); }}><Icon name="mail" size={16} />{t("绑定邮箱", "Link email")}</button>}</section>}
        {((mine && !session.user) || (manage && !session.isAdmin)) ? <section class="portal-empty panel"><Icon name="user" size={44} /><h3>{manage ? t("需要管理员账号", "Administrator account required") : t("在这里管理你的创作", "Manage your creations here")}</h3><p>{manage ? t("只有管理员可以查看所有作品及其隐藏状态。", "Only administrators can view all works and their visibility.") : t("使用 GitHub 或邮箱登录后，发布作品、修改介绍或添加新版本。", "Sign in with GitHub or email to publish, edit, or add releases.")}</p><button class="button primary" onClick={login}><Icon name="user" size={18} />{t("登录", "Sign in")}</button></section> : (manage && manageTab === 'users') ? <UserManagement session={session} lang={lang} revision={revision} onSelectBan={setBanTarget} /> : <>
          <section class="catalog-toolbar panel"><label class="search-field"><Icon name="search" size={19} /><input aria-label={t("搜索作品", "Search works")} placeholder={t("搜索作品、介绍或作者…", "Search works, descriptions, or authors…")} value={search} maxLength={120} onInput={event => setSearch(event.currentTarget.value)} />{search && <button aria-label={t("清空搜索", "Clear search")} onClick={() => setSearch("")}>×</button>}</label><label class="sort-field"><span>{t("排序", "Sort")}</span><select aria-label={t("排序方式", "Sort order")} value={sort} onChange={event => setSort(event.currentTarget.value)}><option value="updated">{t("最近更新", "Recently updated")}</option><option value="newest">{t("最新发布", "Newest")}</option><option value="downloads">{t("下载最多", "Most downloaded")}</option></select></label></section>
          <nav class="type-filters" aria-label={t("资源类型筛选", "Filter by type")}><button class={`filter-chip ${!selectedType ? "active" : ""}`} onClick={() => setSelectedType("")}>{t("全部", "All")}<span>{total}</span></button>{categories.map(item => <button key={item.id} class={`filter-chip ${selectedType === item.id ? "active" : ""}`} onClick={() => setSelectedType(item.id)}>{categoryName(item, lang)}<span>{catalog.counts[item.id] || 0}</span></button>)}</nav>
          <TargetPicker key={selectedType} type={selectedType} lang={lang} ids={targets} change={setTargets} filter group={weaponGroup} onGroup={setWeaponGroup} />
          {loading ? <div class="resource-grid" aria-label={t("正在读取作品", "Loading works")} aria-busy="true">{[0, 1, 2].map(value => <div key={value} class="resource-skeleton panel"><div /><span /><span /></div>)}</div> : catalog.items.length ? <div class="resource-grid">{catalog.items.map(item => <article class="resource-card panel" key={item.id}><a class="card-main" href={`#/resource/${item.id}`}><ResourceCover resource={item} lang={lang} /><div class="card-copy"><span class="card-version">{releaseName(item.latest, lang)}</span>{(mine || manage) && <span class={`visibility-badge ${item.visibility}`}>{visibilityLabel(item.visibility, lang)}</span>}<h3>{item.name}</h3>{item.target_ids.length > 0 && <div class="card-targets">{item.target_ids.map(id => targetLabel(id, lang)).join(" · ")}</div>}<p>{item.description ? item.description.slice(0, 160) : t("打开作品，查看作者提供的下载链接。", "Open the work to see the author's download link.")}</p></div></a><div class="card-footer"><a href={item.author.profile_url} target="_blank" rel="noopener noreferrer" class="author-name">{item.author.avatar ? <img src={item.author.avatar} alt="" loading="lazy" referrerPolicy="no-referrer" /> : <Icon name="user" size={14} />}<span>{item.author.login}</span></a><span>{date(item.updated_at, lang)}</span><span class="card-social">♡ {item.likes} · {t("评论", "Comments")} {item.comments} · {t("下载", "Downloads")} {item.downloads}</span></div></article>)}</div> : <section class="portal-empty panel"><div class="empty-mark"><Icon name={search || selectedType ? "search" : "layers"} size={44} /></div><span class="eyebrow">{search || selectedType ? "NO RESULTS" : "THE FIRST CHAPTER"}</span><h3>{search || selectedType ? t("暂时没有匹配的作品", "No matching works yet") : mine ? t("你的第一份作品，从这里开始", "Start with your first work") : t("成为这里的第一位创作者", "Be the first creator here")}</h3><p>{search || selectedType ? t("试试其他关键词，或换一个资源类型。", "Try another keyword or type.") : t("只需填写名字、类型和下载链接，就能分享作品。", "Share a work by filling in a name, type, and download link.")}</p><button class="button secondary" onClick={search || selectedType ? () => { setSearch(""); setSelectedType(""); } : () => go("publish")}>{search || selectedType ? t("清除筛选", "Clear filters") : t("发布第一份作品", "Publish the first work")}<Icon name="arrow" size={17} /></button></section>}
          {catalog.pages > 1 && <nav class="pagination" aria-label={t("分页", "Pagination")}><button class="button secondary" disabled={page <= 1} onClick={() => turnPage(page - 1)}>{t("上一页", "Previous")}</button><span>{page} / {catalog.pages}</span><button class="button secondary" disabled={page >= catalog.pages} onClick={() => turnPage(page + 1)}>{t("下一页", "Next")}</button></nav>}
        </>}
      </>}
      {editor && <>
        <button class="back-link" onClick={() => go(resourceId ? `resource/${resourceId}` : "explore")}><Icon name="back" size={17} />{resourceId ? t("返回作品", "Back to work") : t("返回作品目录", "Back to catalog")}</button>
        {sessionLoading || (resourceId && loading) ? <div class="portal-empty panel">{t("正在读取作品…", "Loading work…")}</div> : resourceId && (!resource || !owned) ? <div class="portal-empty panel"><h3>{t("暂时无法编辑这份作品", "This work cannot be edited right now")}</h3><p>{t("请使用发布者的账号登录。", "Sign in with the author's account.")}</p><button class="button primary" onClick={login}>{t("登录", "Sign in")}</button></div> : <PublishForm key={`${route}-${resourceId}-${session.user?.id || "guest"}`} resource={resourceId ? resource : null} editing={editing} releasing={releasing} session={session} lang={lang} onLogin={login} onNotice={setNotice} onPublished={result => { setRevision(value => value + 1); go(`resource/${result.id}`); }} />}
      </>}
      {route === "thanks" && <ThanksPage lang={lang} />}
      {route.startsWith("resource/") && <>
        <button class="back-link" onClick={() => { scrollToCatalog.current = true; go("explore"); }}><Icon name="back" size={17} />{t("返回作品目录", "Back to catalog")}</button>
        {loading ? <div class="portal-empty panel">{t("正在读取作品…", "Loading work…")}</div> : resource && <>
          {(owned || session.isAdmin) && <EditCategory key={resource.id} resource={resource} session={session} lang={lang} onChanged={() => setRevision(value => value + 1)} />}
          <section class="resource-detail-hero panel"><ResourceCover resource={resource} lang={lang} large /><div class="detail-copy"><span class="eyebrow">{category(resource.type).code} / {categoryName(category(resource.type), lang)}</span><h1>{resource.name}</h1>{resource.target_ids.length > 0 && <div class="detail-targets">{resource.target_ids.map(id => targetLabel(id, lang)).join(" · ")}</div>}<div class="detail-author-row"><a class="detail-author" href={resource.author.profile_url} target="_blank" rel="noopener noreferrer">{resource.author.avatar && <img src={resource.author.avatar} alt="" referrerPolicy="no-referrer" />}<span>{t("由", "By")} <b>{resource.author.login}</b>{lang === "zh" && " 发布"}</span><Icon name="external" size={13} /></a>{resource.authorBanned && <span class="visibility-badge admin-hidden">{t("已封禁", "Banned")}</span>}{resource.canBanAuthor && <button class="admin-inline-action" onClick={() => setBanTarget({ id: resource.author.id, login: resource.author.login, banned: Boolean(resource.authorBanned), reason: resource.authorBanReason })}>{resource.authorBanned ? t("解封作者", "Unban author") : t("封禁作者", "Ban author")}</button>}</div><div class="detail-meta"><span>{releaseName(resource.latest, lang)}</span><span>{t("更新于", "Updated")} {date(resource.updated_at, lang)}</span></div><a class="button primary large download-link" href={resource.latest.url} target="_blank" rel="noopener noreferrer">{t("前往下载", "Download")}<Icon name="external" size={18} /></a><small class="download-host">{resource.latest.file ? `${resource.latest.file.filename} · ${(resource.latest.file.size / 1024 / 1024).toFixed(1)} MB` : hostname(resource.latest.url, lang)} · {resource.latest.file ? t("本站文件下载", "Hosted download") : t("作者提供的外部链接", "External link provided by the author")}</small>{owned && <div class="owner-actions"><button class="button secondary" onClick={() => go(`edit/${resource.id}`)}><Icon name="edit" size={15} />{t("编辑作品", "Edit")}</button><button class="button secondary" onClick={() => go(`release/${resource.id}`)}><Icon name="plus" size={15} />{t("发布新版本", "New release")}</button></div>}</div></section>
          <div class="detail-columns"><section class="description-panel panel"><div class="block-heading"><span class="eyebrow">{t("ABOUT / 关于作品", "ABOUT")}</span><h2>{t("作品介绍", "About this work")}</h2></div><div class="author-content">{resource.description || t("作者暂未填写介绍。", "The author has not added a description yet.")}</div></section>
            <ReleaseHistory key={resource.id} resource={resource} lang={lang} session={session}
              onChanged={updated => setResource(current => current?.id === updated.id ? updated : current)} />
          </div>
          {resource.images.length > 1 && <section class="gallery-panel panel"><div class="block-heading"><h2>{t('展示图片', 'Gallery')}</h2></div><div class="work-gallery">{resource.images.map(image => <a key={image.id} href={image.url} target="_blank" rel="noopener noreferrer"><img src={image.url} alt={resource.name} loading="lazy" /></a>)}</div></section>}
          <Community key={`${resource.id}-${revision}`} resource={resource} session={session} lang={lang} onLogin={login} onBan={setBanTarget} />
          {(owned || session.isAdmin) && <div class="delete-area"><button onClick={() => setDeletePrompt(true)}>{session.isAdmin && !owned ? t("管理员删除作品", "Delete work as admin") : t("删除作品", "Delete work")}</button></div>}
        </>}
      </>}
      <footer class="portal-footer"><span>BETTER ENDFIELD / {t("下载站", "DOWNLOADS")}</span><a href="https://github.com/Dr-hydra/Endfield-Mod-Loader" target="_blank" rel="noopener noreferrer">Endfield Mod Loader <Icon name="external" size={12} /></a><span>{t("社区创作 · 作者自助发布", "Community creations · Self-service publishing")}</span></footer>
    </div>
    <nav class={`mobile-nav ${session.isAdmin ? "has-management" : ""}`} aria-label={t("移动导航", "Mobile navigation")}>{navButtons}</nav>
    {authOpen && <EmailDialog session={session} purpose={authPurpose} lang={lang} onClose={() => setAuthOpen(false)} onVerified={next => { setSession(next); setAuthOpen(false); setNotice(authPurpose === "bind" ? "邮箱绑定成功。" : "登录成功。"); }} />}
    {deletePrompt && <div class="dialog-overlay"><section class="delete-dialog panel" role="dialog" aria-modal="true" aria-labelledby="delete-title"><span class="eyebrow">DELETE WORK</span><h2 id="delete-title">{t("删除这份作品？", "Delete this work?")}</h2><p>{session.isAdmin && !owned ? t(`将永久删除「${resource?.name}」及其版本记录、评论、点赞和站内上传文件，此操作不可恢复（若只需下架可使用上方的「管理隐藏」）。`, `“${resource?.name}”, its releases, comments, likes, and hosted files will be permanently deleted. Use “Hide as admin” above if you only want to delist it.`) : t(`「${resource?.name}」及其发布记录会从目录中移除。`, `“${resource?.name}” and its releases will be removed from the catalog.`)}</p><div><button class="button secondary" autoFocus onClick={() => setDeletePrompt(false)}>{t("取消", "Cancel")}</button><button class="button danger" onClick={remove}>{t("确认删除", "Delete")}</button></div></section></div>}
    {banTarget && <BanDialog target={banTarget} session={session} lang={lang} onClose={() => setBanTarget(null)} onDone={(_user, action) => { setBanTarget(null); setRevision(value => value + 1); setNotice(action.banned ? "已封禁该账号。" : "已解封该账号。"); }} />}
  </div>;
}

function ReleaseHistory({ resource, lang, session, onChanged }: {
  resource: Resource; lang: Language; session: Session; onChanged: (updated: Resource) => void;
}) {
  const t = (zh: string, en: string) => text(lang, zh, en);
  const owned = session.user?.id === resource.author.id;
  const [pending, setPending] = useState<Release | null>(null);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const [removed, setRemoved] = useState<Release | null>(null);
  const dialog = useRef<HTMLDialogElement>(null);
  useEffect(() => { if (pending) dialog.current?.showModal(); }, [pending]);

  async function removeRelease() {
    if (!pending || busy) return;
    setError(""); setBusy(true);
    try {
      const updated = await write<Resource>(`resources/${resource.id}/releases/${pending.id}`, "DELETE", {}, session.csrf);
      dialog.current?.close();
      setRemoved(pending); setPending(null);
      onChanged(updated);
    } catch (reason) {
      setError((reason as Error).message);
    } finally {
      setBusy(false);
    }
  }

  return <aside class="versions-panel panel">
    <div class="block-heading"><span class="eyebrow">{t("RELEASES / 发布记录", "RELEASES")}</span>
      <h2>{t("版本记录", "Releases")}<span>{resource.releases?.length || 1}</span></h2>
    </div>
    {removed && <div class="portal-notice" role="status">
      <span>{t(`已删除「${releaseName(removed, lang)}」。`, `Deleted “${releaseName(removed, lang)}”.`)}
        {removed.file && t("公开网盘副本将在同步时移除。", " Public drive copies will be removed on sync.")}</span>
      <button onClick={() => setRemoved(null)} aria-label={t("关闭提示", "Dismiss notice")}>×</button>
    </div>}
    {resource.releases?.map(item => {
      const latest = item.id === resource.latest.id;
      const name = releaseName(item, lang);
      return <article class="release-item" key={item.id}>
        <div><strong>{name}</strong>{latest && <span class="latest-label">{t("最新", "Latest")}</span>}</div>
        <time>{date(item.created_at, lang)}</time>
        {item.notes && <p class="author-content">{item.notes}</p>}
        <div class="release-actions">
          <a href={item.url} target="_blank" rel="noopener noreferrer">{t("下载此版本", "Download this release")}<Icon name="external" size={13} /></a>
          {owned && !latest && <button aria-label={t(`删除版本「${name}」`, `Delete release “${name}”`)}
            onClick={() => { setError(""); setPending(item); }}>{t("删除此版本", "Delete release")}</button>}
        </div>
      </article>;
    })}
    {pending && <dialog ref={dialog} class="delete-dialog release-dialog panel" aria-labelledby="release-delete-title"
      onCancel={event => { if (busy) event.preventDefault(); else setPending(null); }}>
      <span class="eyebrow">DELETE RELEASE</span>
      <h2 id="release-delete-title">{t(`删除版本「${releaseName(pending, lang)}」？`, `Delete release “${releaseName(pending, lang)}”?`)}</h2>
      <p>{pending.file
        ? t(`将移除该版本的公开网盘副本。若其他版本或作品未使用「${pending.file.filename}」，本站也会删除该文件。私有备份保留。`,
            `Public drive copies of this release will be removed. The hosted file “${pending.file.filename}” will be deleted unless another release or work uses it. Private backups are kept.`)
        : t("仅删除这条版本记录，外部链接指向的文件不受影响。", "Only this release record will be deleted. The external file will stay where it is.")}</p>
      <p>{t("最新版本不受影响。删除后无法撤销。", "The latest release will stay available. This action cannot be undone.")}</p>
      {error && <p class="form-error" role="alert">{localizeMessage(error, lang)}</p>}
      <div>
        <button class="button secondary" autoFocus disabled={busy} onClick={() => { dialog.current?.close(); setPending(null); }}>{t("取消", "Cancel")}</button>
        <button class="button danger" disabled={busy} onClick={removeRelease}>{busy ? t("删除中…", "Deleting…") : t("确认删除", "Delete")}</button>
      </div>
    </dialog>}
  </aside>;
}

function ThanksPage({ lang }: { lang: Language }) {
  const t = (zh: string, en: string) => text(lang, zh, en);
  return <main class="thanks-page">
    <section class="thanks-hero panel">
      <div>
        <span class="eyebrow">COMMUNITY / {t("鸣谢", "THANKS")}</span>
        <h1>{t("感谢每一份支持。", "Thank you for every bit of support.")}</h1>
        <p>{t("这些名字来自愿意让 Better Endfield 继续走下去的玩家。", "These names belong to players who help Better Endfield keep moving forward.")}</p>
      </div>
      <div class="thanks-mark" aria-hidden="true"><Icon name="heart" size={74} /></div>
    </section>
    <section class="thanks-panel panel" aria-labelledby="thanks-title">
      <div class="block-heading"><span class="eyebrow">LIST / {t("感谢名单", "THANKS LIST")}</span><h2 id="thanks-title">{t("支持者", "Supporters")}</h2><p>{t(`名单截至 ${formatCutoffDate(supporterCutoffDate, lang)}`, `List updated through ${formatCutoffDate(supporterCutoffDate, lang)}`)}</p></div>
      <div class="thanks-grid" aria-label={t("支持者名单", "Supporter list")}>
        {supporterNames.map(supporter => <div class="thanks-name" key={supporter.name}><Icon name="heart" size={17} /><span>{supporter.name === "anonymous" ? t("匿名", "Anonymous") : supporter.name}</span></div>)}
      </div>
    </section>
  </main>;
}

function EmailDialog({ session, purpose, lang, onClose, onVerified }: { session: Session; purpose: "login" | "bind"; lang: Language; onClose: () => void; onVerified: (value: Session) => void }) {
  const t = (zh: string, en: string) => text(lang, zh, en);
  const [email, setEmail] = useState("");
  const [code, setCode] = useState("");
  const [sent, setSent] = useState(false);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const dialog = useRef<HTMLElement>(null);
  const binding = purpose === "bind";
  useEffect(() => {
    const previous = document.activeElement as HTMLElement | null;
    dialog.current?.querySelector<HTMLInputElement>("input")?.focus();
    const onKey = (event: KeyboardEvent) => {
      if (event.key === "Escape" && !busy) onClose();
      if (event.key !== "Tab") return;
      const targets = [...(dialog.current?.querySelectorAll<HTMLElement>("button:not(:disabled),input:not(:disabled),a[href]") || [])];
      const first = targets[0], last = targets[targets.length - 1];
      if (event.shiftKey && document.activeElement === first) { event.preventDefault(); last?.focus(); }
      else if (!event.shiftKey && document.activeElement === last) { event.preventDefault(); first?.focus(); }
    };
    document.addEventListener("keydown", onKey);
    return () => { document.removeEventListener("keydown", onKey); previous?.focus(); };
  }, [busy]);
  useEffect(() => { if (sent) dialog.current?.querySelector<HTMLInputElement>("input[name=code]")?.focus(); }, [sent]);
  async function submit(event: SubmitEvent) {
    event.preventDefault(); setBusy(true); setError("");
    try {
      const init = { method: "POST", headers: { "Content-Type": "application/json", "X-CSRF-Token": session.csrf }, body: JSON.stringify(sent ? { code } : { email, purpose, lang }) };
      if (sent) onVerified(await authRequest<Session>("email/verify", init));
      else { await authRequest("email/request", init); setSent(true); }
    } catch (reason) { setError((reason as Error).message); }
    finally { setBusy(false); }
  }
  return <div class="dialog-overlay" onClick={event => { if (event.target === event.currentTarget && !busy) onClose(); }}><section ref={dialog} class="auth-dialog panel" role="dialog" aria-modal="true" aria-labelledby="auth-title">
    <button class="auth-close" disabled={busy} onClick={onClose} aria-label={t("关闭登录窗口", "Close sign-in dialog")}>×</button><span class="eyebrow">ACCOUNT / {t("邮箱", "EMAIL")}</span>
    <h2 id="auth-title">{binding ? t("绑定邮箱", "Link an email") : t("登录下载站", "Sign in to Downloads")}</h2><p>{binding ? t("验证后可用这个邮箱登录当前账号。", "Verify this email to sign in to your current account.") : t("发布和管理作品需要登录。", "Sign in to publish and manage works.")}</p>
    {!binding && session.githubEnabled && <><button class="button secondary auth-provider" disabled={busy} onClick={() => { location.href = `${base}auth/github`; }}><Icon name="github" size={18} />{t("使用 GitHub 登录", "Continue with GitHub")}</button><div class="auth-divider"><span>{t("或者", "OR")}</span></div></>}
    <form class="email-login-form" onSubmit={submit}>
      {sent ? <><p class="email-code-hint" role="status">{t(`验证码已发送至 ${email}，10 分钟内有效。`, `Code sent to ${email}. It expires in 10 minutes.`)}</p><label><span>{t("六位验证码", "6-digit code")}</span><input name="code" inputMode="numeric" autoComplete="one-time-code" pattern="[0-9]{6}" required minLength={6} maxLength={6} value={code} onInput={event => setCode(event.currentTarget.value)} disabled={busy} /></label></> : <label><span>{t("邮箱地址", "Email address")}</span><input name="email" type="email" required maxLength={254} autoComplete="email" placeholder="you@example.com" value={email} onInput={event => setEmail(event.currentTarget.value)} disabled={busy} /></label>}
      {error && <p class="form-error" role="alert">{localizeMessage(error, lang)}</p>}
      <button class="button primary" type="submit" disabled={busy}><Icon name="mail" size={18} />{busy ? t("请稍候…", "Please wait…") : sent ? binding ? t("验证并绑定", "Verify and link") : t("验证并登录", "Verify and sign in") : t("发送验证码", "Send code")}</button>
      {sent && <button class="auth-restart" type="button" disabled={busy} onClick={() => { setSent(false); setCode(""); setError(""); }}>{t("修改邮箱或重新发送", "Change email or send again")}</button>}
    </form>
  </section></div>;
}

function ProfileEditor({ session, lang, onSaved, onError, onNotice }: { session: Session; lang: Language; onSaved: (value: Session) => void; onError: (value: string) => void; onNotice: (value: string) => void }) {
  const t = (zh: string, en: string) => text(lang, zh, en);
  const [login, setLogin] = useState(session.user?.login || "");
  const [avatar, setAvatar] = useState(session.user?.avatar || "");
  const [busy, setBusy] = useState(false);
  useEffect(() => { setLogin(session.user?.login || ""); setAvatar(session.user?.avatar || ""); }, [session.user?.id, session.user?.login, session.user?.avatar]);
  async function submit(event: SubmitEvent) {
    event.preventDefault(); setBusy(true); onError("");
    try { onSaved(await updateProfile({ login, avatar }, session.csrf)); onNotice(t("个人资料已更新。", "Profile updated.")); }
    catch (reason) { onError(reason instanceof Error ? reason.message : t("个人资料更新失败。", "Could not update profile.")); }
    finally { setBusy(false); }
  }
  return <section class="profile-editor panel"><div class="profile-editor-heading"><div><span class="eyebrow">ACCOUNT / PROFILE</span><h3>{t("个人资料", "Profile")}</h3><p>{t("修改创意工坊中显示的名字和头像。", "Change the name and avatar shown in the Workshop.")}</p></div>{avatar ? <img src={avatar} alt="" onError={event => { event.currentTarget.style.visibility = "hidden"; }} /> : <Icon name="user" size={28} />}</div><form onSubmit={submit} class="profile-editor-form"><label><span>{t("显示名字", "Display name")}</span><input required maxLength={100} value={login} onInput={event => setLogin(event.currentTarget.value)} /></label><label><span>{t("头像地址", "Avatar URL")}</span><input type="url" maxLength={2048} placeholder="https://…" value={avatar} onInput={event => setAvatar(event.currentTarget.value)} /><small>{t("请输入 HTTPS 图片地址。", "Use an HTTPS image URL.")}</small></label><button class="button primary" disabled={busy}>{busy ? t("保存中…", "Saving…") : t("保存资料", "Save profile")}</button></form></section>;
}

function PublishForm({ resource, editing, releasing, session, lang, onLogin, onNotice, onPublished }: { resource: Resource | null; editing: boolean; releasing: boolean; session: Session; lang: Language; onLogin: () => void; onNotice: (value: string) => void; onPublished: (value: Resource) => void }) {
  const t = (zh: string, en: string) => text(lang, zh, en);
  const { current: storageKey, recoverable } = draftKeys(session.user?.id,
    editing ? "edit" : releasing ? "release" : "new", resource?.id);
  function loadDraft(key: string): Draft | undefined {
    try {
      const saved = readLocal(key);
      if (!saved) return;
      const old = JSON.parse(saved);
      if (!old || typeof old !== "object" || Array.isArray(old)) return;
      const type = categories.some(c => c.id === old.type) ? old.type : resource?.type || (['bem', 'skin'].includes(old.type) ? 'character' : old.type ? 'other' : '');
      const value = { ...blankDraft(), ...old, type, target_ids: old.target_ids ?? (type === resource?.type ? resource?.target_ids : []) };
      if (!Object.entries(blankDraft()).every(([field, example]) => Array.isArray(example)
          ? Array.isArray(value[field]) && value[field].every((part: unknown) => typeof part === "string")
          : typeof value[field] === "string")) return;
      return value;
    } catch { return; }
  }
  const [restoreFrom, setRestoreFrom] = useState(() => recoverable.find(key => {
    const previous = loadDraft(key);
    return previous && Object.values(previous).some(value => value?.length);
  }));
  const [draft, setDraft] = useState<Draft>(() => {
    const saved = loadDraft(storageKey);
    if (saved) return saved;
    return resource ? { name: resource.name, type: resource.type, target_ids: resource.target_ids, description: resource.description, cover: resource.cover_link, version: releasing ? "" : resource.latest.version, url: releasing || resource.latest.file ? "" : resource.latest.url, notes: "", file_id: releasing ? "" : resource.latest.file?.id || "", image_ids: resource.images.map(image => image.id) } : blankDraft();
  });
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const [uploading, setUploading] = useState(false);
  const [optional, setOptional] = useState(editing || releasing || Boolean(draft.cover || draft.version || draft.description));
  const [persistent, setPersistent] = useState(true);
  const saveDraft = () => saveLocal(storageKey, JSON.stringify(draft));
  useEffect(() => { setPersistent(saveDraft()); }, [draft, storageKey]);
  const newRelease = !editing || draft.version.trim() !== resource?.latest.version ||
    draft.file_id !== (resource?.latest.file?.id || "") ||
    (!draft.file_id && draft.url.trim() !== resource?.latest.url);
  function restoreDraft() {
    if (!restoreFrom) return;
    const previous = loadDraft(restoreFrom);
    if (previous) {
      setDraft(previous);
      setOptional(true);
      if (saveLocal(storageKey, JSON.stringify(previous))) saveLocal(restoreFrom, null);
    }
    setRestoreFrom(undefined);
  }
  const change = (key: keyof Draft): JSX.GenericEventHandler<HTMLInputElement | HTMLSelectElement | HTMLTextAreaElement> => event => setDraft({ ...draft, [key]: event.currentTarget.value });
  async function submit(event: SubmitEvent) {
    event.preventDefault();
    if (uploading || busy) return;
    if (!session.user) { onLogin(); return; }
    setBusy(true); setError("");
    try {
      const target = releasing ? `resources/${resource!.id}/releases` : editing ? `resources/${resource!.id}` : "resources";
      const result = await write<Resource>(target, editing ? "PUT" : "POST", draft, session.csrf);
      if (!result || typeof result.id !== "string" || !result.id.trim() || result.author?.id !== session.user.id ||
          ((editing || releasing) && result.id !== resource?.id)) {
        throw new Error(t("未能确认发布结果，已保留草稿。请先检查我的发布。", "Could not confirm publication. Your draft was kept. Check My works before trying again."));
      }
      saveLocal(storageKey, null);
      onPublished(result);
    } catch (reason) { setError((reason as Error).message); } finally { setBusy(false); }
  }
  return <div class="publish-layout"><section class="publish-panel panel"><div class="publish-heading"><span class="eyebrow">{releasing ? "NEW RELEASE" : editing ? "EDIT WORK" : "SHARE YOUR CREATION"}</span><h1>{releasing ? t("发布新版本", "Publish a release") : editing ? t("编辑作品", "Edit work") : t("分享你的创作", "Share your creation")}</h1><p>{releasing ? t(`为「${resource?.name}」添加新的下载地址，历史记录会保留。`, `Add a download link for “${resource?.name}”; release history is kept.`) : t("名字、类型、下载链接。剩下的，由你自由发挥。", "Name, type, and download link. The rest is up to you.")}</p></div><form onSubmit={submit}>
    {restoreFrom && <div class="publish-login-note">
      <p>{t("发现未绑定账号的草稿。恢复会替换当前表单，请核对文件归属。", "An unassigned draft is available. Restoring it replaces this form. Check file ownership before publishing.")}</p>
      <button type="button" class="button secondary" onClick={restoreDraft}>{t("恢复草稿", "Restore draft")}</button>
      <button type="button" class="button secondary" onClick={() => setRestoreFrom(undefined)}>{t("暂不恢复", "Not now")}</button>
    </div>}
    {!persistent && <p role="status">{t("浏览器无法保存草稿，刷新或离开页面后内容可能丢失。", "Your browser cannot save this draft. Refreshing or leaving the page may lose changes.")}</p>}
    {!releasing && <div class="required-fields"><label><span>{t("作品名字", "Work name")} <b>*</b></span><input name="name" required maxLength={120} placeholder={t("给你的作品起个名字", "Name your work")} value={draft.name} onInput={change("name")} /></label><label><span>{t("资源类型", "Type")} <b>*</b></span><select name="type" required value={draft.type} onChange={e => setDraft({ ...draft, type: e.currentTarget.value, target_ids: [] })}><option value="" disabled>{t("请选择资源类型", "Select a type")}</option>{categories.map(item => <option key={item.id} value={item.id}>{categoryName(item, lang)}</option>)}</select></label></div>}
    {!releasing && <TargetPicker key={draft.type} type={draft.type} ids={draft.target_ids} change={ids => setDraft({ ...draft, target_ids: ids })} lang={lang} />}
    <UploadEditor draft={draft} setDraft={setDraft} session={session} resource={resource} releasing={releasing} lang={lang} onBusy={setUploading} onLogin={onLogin} />
    {!draft.file_id && <label><span>{t("下载链接", "Download link")} <b>*</b></span><input name="url" type="url" required maxLength={2048} placeholder="https://…" value={draft.url} onInput={change("url")} /><small>{t("填写作者发布页、网盘或文件下载地址。提取码可以写在作品介绍中。", "Add an author page, cloud drive, or file download URL. Put access codes in the description.")}</small></label>}
    <button class="optional-toggle" type="button" aria-expanded={optional} onClick={() => setOptional(!optional)}><span><Icon name="plus" size={16} />{releasing ? t("版本与更新说明", "Release notes") : t("多介绍一点你的作品", "Tell people more about your work")}<small>{t("选填", "Optional")}</small></span><span>{optional ? t("收起 −", "Collapse −") : t("展开 +", "Expand +")}</span></button>
    {optional && <div class="optional-fields"><label><span>{t("版本名字", "Version name")} <small>{t("选填", "Optional")}</small></span><input name="version" maxLength={80} placeholder={t("例如 1.0、秋季更新；也可以留空", "e.g. 1.0 or Autumn update; can be blank")} value={draft.version} onInput={change("version")} /></label>{!releasing && <><label><span>{t("封面链接", "Cover URL")} <small>{t("选填", "Optional")}</small></span><input name="cover" type="url" maxLength={2048} placeholder="https://…" value={draft.cover} onInput={change("cover")} /></label><label><span>{t("作品介绍", "Description")} <small>{t("选填", "Optional")}</small></span><textarea name="description" rows={10} maxLength={16000} placeholder={t("介绍作品、安装方法、兼容版本、提取码，或任何你想说的话…", "Describe the work, installation, compatibility, access codes, or anything else…")} value={draft.description} onInput={change("description")} /><small>{t("换行会保留。介绍与说明由你自由填写。", "Line breaks are preserved. Write anything you like.")}</small></label></>}{(releasing || editing) && <label><span>{t("更新说明", "Update notes")} <small>{t("选填", "Optional")}</small></span><textarea name="notes" disabled={!newRelease && !draft.notes} rows={5} maxLength={4000} placeholder={t("这一次有哪些变化？", "What changed in this release?")} value={draft.notes} onInput={change("notes")} />{editing && <small>{t("更新说明随新版本发布。修改下载链接、上传文件或更改版本名后即可填写。", "Notes are published with a new release. Change the link, upload a file or edit the version name to add notes.")}</small>}</label>}</div>}
    {error && <p class="form-error" role="alert">{localizeMessage(error, lang)}</p>}
    {!session.user && <div class="publish-login-note"><Icon name="user" size={20} /><p>{session.githubEnabled || session.emailEnabled ? t("使用 GitHub 或邮箱登录后即可发布，登录后可选择恢复草稿。", "Sign in with GitHub or email to publish. You can choose to restore your draft after signing in.") : t("登录暂未开放。可以先填写表单。", "Sign-in is not available yet. You can still fill out the form.")}</p></div>}
    <div class="form-actions"><button class="button primary large" disabled={busy || uploading} type="submit">{uploading ? t("正在上传…", "Uploading…") : busy ? t("正在保存…", "Saving…") : session.user ? releasing ? t("发布新版本", "Publish release") : editing ? t("保存更新", "Save changes") : t("发布作品", "Publish work") : t("登录后发布", "Sign in to publish")}<Icon name={session.user ? "arrow" : "github"} size={18} /></button><button class="button secondary" type="button" onClick={() => onNotice(saveDraft() ? "草稿已保存在当前浏览器中。" : "浏览器无法保存草稿，刷新或离开页面后内容可能丢失。")}>{t("保存草稿", "Save draft")}</button></div>
  </form></section><aside class="publish-aside"><section class="publish-guide panel"><span class="eyebrow">YOUR SPACE / {t("自由创作", "CREATE FREELY")}</span><h2>{t("从一个链接开始。", "Start with a link.")}</h2><p>{t("为角色和武器作品选择适用对象，方便玩家筛选。", "Tag characters or weapons to help players find your work.")}</p><ol><li><span>01</span><div><strong>{t("给作品一个名字", "Name your work")}</strong><p>{t("让大家知道你做了什么。", "Tell people what you made.")}</p></div></li><li><span>02</span><div><strong>{t("选择合适的类型", "Choose a type")}</strong><p>{t("作品会出现在对应的分类中。", "It will appear in the matching category.")}</p></div></li><li><span>03</span><div><strong>{t("贴上下载链接", "Add a download link")}</strong><p>{t("用户可以直接前往原地址下载。", "Users can download from the original link.")}</p></div></li></ol></section><div class="publish-side-note"><Icon name="layers" size={20} /><p>{t("文件由你选择的平台托管。", "Files are hosted by your chosen platform.")}<br />{t("介绍、封面和版本名字都可以留空。", "Descriptions, covers, and version names are optional.")}</p></div></aside></div>;
}
