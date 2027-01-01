import http from 'node:http';
import { DatabaseSync } from 'node:sqlite';
import { randomBytes, randomInt, randomUUID, createHash, timingSafeEqual } from 'node:crypto';
import { readFileSync, mkdirSync, createReadStream } from 'node:fs';
import { stat } from 'node:fs/promises';
import { fileURLToPath, pathToFileURL } from 'node:url';
import path from 'node:path';
import nodemailer from 'nodemailer';
import { createUploads, uploadLimits } from './uploads.mjs';
import { applyTargetFilter, createCategories, validateTargets } from './categories.mjs';
import { createSocial } from './social.mjs';
import { createVisibility, visibilityOf } from './visibility.mjs';
import { createModeration } from './moderation.mjs';

const root = fileURLToPath(new URL('..', import.meta.url));
const types = JSON.parse(readFileSync(path.join(root, 'shared/types.json'), 'utf8'));
const typeIds = new Set(types.map(item => item.id));
const digest = value => createHash('sha256').update(value).digest('hex');
const token = () => randomBytes(32).toString('base64url');
const fail = (status, message) => { throw Object.assign(new Error(message), { status }); };
const text = (value, maximum, label, required = false) => {
  if (value === undefined || value === null) value = '';
  if (typeof value !== 'string') fail(400, `${label}格式不正确。`);
  value = value.trim();
  if ((required && !value) || value.length > maximum) fail(400, `${label}${required && !value ? '不能为空' : `不能超过 ${maximum} 个字符`}。`);
  return value;
};
const link = (value, label, required = false) => {
  value = text(value, 2048, label, required);
  if (!value) return '';
  try {
    const parsed = new URL(value);
    if (!['http:', 'https:'].includes(parsed.protocol) || parsed.username || parsed.password || !parsed.hostname) throw new Error();
    return parsed.href;
  } catch { fail(400, `${label}需要填写完整的 HTTP 或 HTTPS 地址。`); }
};
const emailAddress = value => {
  const email = text(value, 254, '邮箱', true).toLowerCase();
  if (!/^[^\s@]+@[^\s@]+\.[^\s@]{2,}$/u.test(email)) fail(400, '邮箱地址格式不正确。');
  return email;
};
function validateRelease(body) {
  if (!body || typeof body !== 'object' || Array.isArray(body)) fail(400, '表单格式不正确。');
  const fileId = text(body.file_id, 36, '上传文件');
  if (fileId && !/^[a-f0-9-]{36}$/.test(fileId)) fail(400, '上传文件格式不正确。');
  return {
    url: fileId ? '' : link(body.url, '下载链接', true),
    file_id: fileId, version: text(body.version, 80, '版本'),
    notes: text(body.notes, 4000, '更新说明'),
  };
}
export function validateDraft(body) {
  if (!body || typeof body !== 'object' || Array.isArray(body)) fail(400, '表单格式不正确。');
  const category = text(body.type, 40, '类型', true);
  if (!typeIds.has(category)) fail(400, '请选择列表中的资源类型。');
  const imageIds = body.image_ids;
  if (imageIds !== undefined && (!Array.isArray(imageIds) || imageIds.length > uploadLimits.imagesPerWork || new Set(imageIds).size !== imageIds.length || imageIds.some(id => typeof id !== 'string' || !/^[a-f0-9-]{36}$/.test(id)))) fail(400, '每个作品最多上传 6 张图片。');
  return {
    name: text(body.name, 120, '名字', true), type: category, target_ids: validateTargets(category, body.target_ids),
    ...validateRelease(body), image_ids: imageIds,
    cover: link(body.cover, '封面链接'), description: text(body.description, 16000, '作品介绍'),
  };
}
export function makeSession(db, userId) {
  const value = token();
  const csrf = token();
  db.prepare('INSERT INTO sessions(token_hash,user_id,csrf,expires_at) VALUES (?,?,?,?)').run(digest(value), userId, csrf, Date.now() + 30 * 86400000);
  return { value, csrf };
}

export function createApp(options = {}) {
  const publicUrl = new URL(options.publicUrl || process.env.PUBLIC_URL || 'http://127.0.0.1:9017/endfield/');
  if (publicUrl.username || publicUrl.password || publicUrl.search || publicUrl.hash || !['http:', 'https:'].includes(publicUrl.protocol)) throw new Error('PUBLIC_URL must be a plain HTTP(S) site URL');
  const prefix = `${publicUrl.pathname.replace(/\/$/, '')}/`;
  const allowedOrigins = new Set([publicUrl.origin, ...String(options.allowedOrigins ?? process.env.ALLOWED_ORIGINS ?? '').split(',').map(value => value.trim()).filter(Boolean)]);
  const fileUploadGithubIds = new Set(String(options.fileUploadGithubIds ?? process.env.FILE_UPLOAD_GITHUB_IDS ?? '').split(',').map(value => value.trim()).filter(Boolean));
  const canUploadFiles = user => Boolean(user?.github_id && fileUploadGithubIds.has(user.github_id));
  const adminGithubIds = new Set(String(options.adminGithubIds ?? process.env.ADMIN_GITHUB_IDS ?? [...fileUploadGithubIds].join(',')).split(',').map(value => value.trim()).filter(Boolean));
  const canAdmin = user => Boolean(user?.github_id && adminGithubIds.has(user.github_id));
  const githubId = options.githubId ?? process.env.GITHUB_CLIENT_ID ?? '';
  const githubSecret = options.githubSecret ?? process.env.GITHUB_CLIENT_SECRET ?? '';
  const githubEnabled = Boolean(githubId && githubSecret);
  const smtpHost = options.smtpHost ?? process.env.SMTP_HOST ?? '';
  const smtpPort = Number(options.smtpPort ?? process.env.SMTP_PORT ?? 465);
  const smtpUser = options.smtpUser ?? process.env.SMTP_USER ?? '';
  const smtpPass = options.smtpPass ?? process.env.SMTP_PASS ?? '';
  const smtpFrom = options.smtpFrom ?? process.env.SMTP_FROM ?? smtpUser;
  const smtpSettings = { connectionTimeout: 5000, greetingTimeout: 5000, socketTimeout: 10000, requireTLS: true };
  const mailer = options.mailer || (smtpHost && smtpFrom ? nodemailer.createTransport({ ...smtpSettings, host: smtpHost, port: smtpPort, secure: smtpPort === 465, auth: smtpUser ? { user: smtpUser, pass: smtpPass } : undefined }) : null);
  const sendEmail = options.sendEmail || (mailer ? message => mailer.sendMail(message) : null);
  const emailEnabled = Boolean(sendEmail && smtpFrom);
  const databasePath = options.databasePath || process.env.DATABASE_PATH || path.join(root, 'data/catalog.sqlite');
  if (databasePath !== ':memory:') mkdirSync(path.dirname(databasePath), { recursive: true });
  const db = new DatabaseSync(databasePath);
  db.exec(`PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA busy_timeout=5000;
    CREATE TABLE IF NOT EXISTS users (id TEXT PRIMARY KEY, github_id TEXT UNIQUE, login TEXT NOT NULL, avatar TEXT NOT NULL, profile_url TEXT NOT NULL, email TEXT);
    CREATE TABLE IF NOT EXISTS sessions (token_hash TEXT PRIMARY KEY, user_id TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE, csrf TEXT NOT NULL, expires_at INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS oauth_states (state_hash TEXT PRIMARY KEY, verifier TEXT NOT NULL, expires_at INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS email_codes (challenge_hash TEXT PRIMARY KEY, code_hash TEXT NOT NULL, email TEXT NOT NULL, user_id TEXT REFERENCES users(id) ON DELETE CASCADE, expires_at INTEGER NOT NULL, attempts INTEGER NOT NULL DEFAULT 0);
    CREATE TABLE IF NOT EXISTS resources (id TEXT PRIMARY KEY, name TEXT NOT NULL, type TEXT NOT NULL, description TEXT NOT NULL, cover TEXT NOT NULL, owner_id TEXT NOT NULL REFERENCES users(id), created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS releases (id TEXT PRIMARY KEY, resource_id TEXT NOT NULL REFERENCES resources(id) ON DELETE CASCADE, number INTEGER NOT NULL, url TEXT NOT NULL, version TEXT NOT NULL, notes TEXT NOT NULL, created_at INTEGER NOT NULL, UNIQUE(resource_id,number));
    -- Independent drive workers may be offline when the work or upload is removed.
    CREATE TABLE IF NOT EXISTS deleted_release_files (resource_id TEXT NOT NULL, number INTEGER NOT NULL, file_id TEXT NOT NULL, PRIMARY KEY(resource_id,number));
    CREATE UNIQUE INDEX IF NOT EXISTS release_version ON releases(resource_id,version) WHERE version <> '';
    CREATE INDEX IF NOT EXISTS resource_type ON resources(type,updated_at DESC);
    CREATE INDEX IF NOT EXISTS resource_owner ON resources(owner_id,updated_at DESC);
    CREATE INDEX IF NOT EXISTS release_resource ON releases(resource_id,number DESC);`);
  if (!db.prepare('PRAGMA table_info(users)').all().some(column => column.name === 'email')) db.exec('ALTER TABLE users ADD COLUMN email TEXT');
  if (db.prepare('PRAGMA table_info(users)').all().find(column => column.name === 'github_id').notnull) {
    // Rebuild only the account table; child tables keep their references to users.
    db.exec(`PRAGMA foreign_keys=OFF;
      BEGIN IMMEDIATE;
      CREATE TABLE users_email_migration (id TEXT PRIMARY KEY, github_id TEXT UNIQUE, login TEXT NOT NULL, avatar TEXT NOT NULL, profile_url TEXT NOT NULL, email TEXT);
      INSERT INTO users_email_migration SELECT id,github_id,login,avatar,profile_url,email FROM users;
      DROP TABLE users;
      ALTER TABLE users_email_migration RENAME TO users;
      COMMIT;
      PRAGMA foreign_keys=ON;`);
  }
  db.exec('CREATE UNIQUE INDEX IF NOT EXISTS users_email ON users(email) WHERE email IS NOT NULL');
  if (!db.prepare('PRAGMA table_info(releases)').all().some(column => column.name === 'file_id')) db.exec('ALTER TABLE releases ADD COLUMN file_id TEXT REFERENCES uploads(id)');
  const visibility = createVisibility({ db, canAdmin });
  const secure = publicUrl.protocol === 'https:';
  const cookie = (name, value, age) => `${name}=${value}; Path=${prefix}; HttpOnly; SameSite=Lax; Max-Age=${age}${secure ? '; Secure' : ''}`;
  const cookies = req => Object.fromEntries(String(req.headers.cookie || '').split(';').map(part => part.trim().split('=')).filter(part => part.length === 2));
  // The site is reachable through more than one origin (the Cloudflare domain and
  // the direct IP:port entry). GitHub accepts a list of redirect URIs, so build
  // the callback from the origin the user is actually on, but only when that
  // origin is one we already trust for CSRF checks.
  const githubCallbackUrl = req => {
    const host = String(req.headers.host || '');
    const forwarded = String(req.headers['x-forwarded-proto'] || '').split(',')[0].trim();
    const origin = host ? `${forwarded || (secure ? 'https' : 'http')}://${host}` : '';
    return `${allowedOrigins.has(origin) ? origin : publicUrl.origin}${prefix}auth/github/callback`;
  };
  const session = req => {
    const value = cookies(req).be_session;
    if (!value || value.length > 128) return null;
    return db.prepare(`SELECT s.csrf,u.* FROM sessions s JOIN users u ON u.id=s.user_id WHERE s.token_hash=? AND s.expires_at>?`).get(digest(value), Date.now()) || null;
  };
  const userView = row => ({ id: row.id, login: row.login, avatar: row.avatar, profile_url: row.profile_url });
  const authorize = req => {
    const user = session(req);
    if (!user) fail(401, '请先登录。');
    if (!allowedOrigins.has(req.headers.origin)) fail(403, '请求来源不正确，请刷新页面后重试。');
    const supplied = String(req.headers['x-csrf-token'] || '');
    const suppliedBytes = Buffer.from(supplied), expectedBytes = Buffer.from(user.csrf);
    if (suppliedBytes.length !== expectedBytes.length || !timingSafeEqual(suppliedBytes, expectedBytes)) fail(403, '登录状态已变化，请刷新页面后重试。');
    moderation.requireNotBanned(user);
    return user;
  };
  const rateBuckets = new Map();
  const rate = (key, maximum, interval) => {
    const now = Date.now();
    let bucket = rateBuckets.get(key);
    if (!bucket || bucket.until < now) { bucket = { count: 0, until: now + interval }; rateBuckets.set(key, bucket); }
    if (++bucket.count > maximum) fail(429, '操作太频繁，请稍后再试。');
    if (rateBuckets.size > 10000) for (const [k, b] of rateBuckets) if (b.until < now) rateBuckets.delete(k);
    if (rateBuckets.size > 10000) fail(503, '服务繁忙，请稍后再试。');
  };
  const json = (res, status, body) => { res.writeHead(status, { 'Content-Type': 'application/json; charset=utf-8', 'Cache-Control': 'no-store' }); res.end(JSON.stringify(body)); };
  const redirect = (res, url, headers = {}) => { res.writeHead(302, { Location: url, 'Cache-Control': 'no-store', ...headers }); res.end(); };
  const bodyOf = async req => {
    if (!String(req.headers['content-type'] || '').startsWith('application/json')) fail(415, '请求需要使用 JSON 格式。');
    if (Number(req.headers['content-length'] || 0) > 98304) fail(413, '表单内容过长。');
    const chunks = []; let size = 0;
    for await (const chunk of req) { size += chunk.length; if (size > 98304) fail(413, '表单内容过长。'); chunks.push(chunk); }
    try { return JSON.parse(Buffer.concat(chunks).toString('utf8')); } catch { fail(400, '表单格式不正确。'); }
  };
  const transaction = action => {
    db.exec('BEGIN IMMEDIATE');
    try { const result = action(); db.exec('COMMIT'); return result; } catch (error) { db.exec('ROLLBACK'); throw error; }
  };
  const moderation = createModeration({ db, canAdmin, text, fail, rate, transaction });
  const uploads = createUploads({ db, directory: options.uploadDirectory || process.env.UPLOAD_DIRECTORY || path.join(path.dirname(databasePath === ':memory:' ? path.join(root, 'data/catalog.sqlite') : databasePath), 'uploads'), prefix, canUploadFiles, visibility, limits: options.uploadLimits || uploadLimits });
  const categories = createCategories(db, transaction);
  const social = createSocial({ db, session, authorize, rate, json, text, bodyOf, canAdmin, visibility, moderation });
  const sessionView = user => ({ user: user ? userView(user) : null, csrf: user?.csrf || '', githubEnabled, emailEnabled, email: user?.email || '', isAdmin: canAdmin(user), canUploadFiles: canUploadFiles(user), uploadLimits: uploads.limits });
  const releaseView = row => ({ id: row.id, number: row.number, url: row.file_id ? `${prefix}media/${row.file_id}` : row.url, version: row.version, notes: row.notes, created_at: row.created_at, file: uploads.file(row.file_id) });
  const resourceView = (row, history = false, viewerOrId = null) => {
    const viewer = viewerOrId && typeof viewerOrId === 'object' ? viewerOrId : null;
    const userId = viewer ? viewer.id : viewerOrId;
    const author = db.prepare('SELECT * FROM users WHERE id=?').get(row.owner_id);
    const latest = db.prepare('SELECT * FROM releases WHERE resource_id=? ORDER BY number DESC LIMIT 1').get(row.id);
    const images = uploads.gallery(row.id);
    return { id: row.id, name: row.name, type: row.type, target_ids: categories.list(row.id), thumbnail: images[0]?.thumbnail || "", description: row.description, cover: images[0]?.url || row.cover, cover_link: row.cover, images, visibility: visibilityOf(row), author_hidden: Boolean(row.author_hidden), admin_hidden: Boolean(row.admin_hidden), hide_reason: row.hide_reason, ...social.stats(row.id, userId), downloads: uploads.downloadCount(row.id), created_at: row.created_at, updated_at: row.updated_at, author: userView(author), ...(canAdmin(viewer) ? { authorBanned: moderation.isBanned(author), authorBanReason: author.ban_reason || '', canBanAuthor: moderation.canBanTarget(viewer, author) } : {}), latest: releaseView(latest), ...(history ? { releases: db.prepare('SELECT * FROM releases WHERE resource_id=? ORDER BY number DESC').all(row.id).map(releaseView) } : {}) };
  };
  const prepareDraft = (body, user, releaseOnly = false) => {
    const draft = releaseOnly ? validateRelease(body) : validateDraft(body);
    for (const id of draft.image_ids || []) uploads.getOwned(id, user, 'image');
    if (draft.file_id) {
      if (!canUploadFiles(user)) fail(403, '当前账号没有作品文件上传权限。');
      const file = uploads.getOwned(draft.file_id, user, 'file');
      draft.url = uploads.view(file).url;
    } else {
      const address = new URL(draft.url);
      if (allowedOrigins.has(address.origin) && address.pathname.startsWith(prefix + 'media/'))
        fail(400, '请选择上传的作品文件。');
    }
    return draft;
  };
  const owned = (id, user) => {
    const row = db.prepare('SELECT * FROM resources WHERE id=?').get(id);
    if (!row) fail(404, '作品不存在或已被删除。');
    if (row.owner_id !== user.id) fail(403, '只有发布者可以修改这份作品。');
    return row;
  };
  const addRelease = (id, draft) => {
    if (draft.version && db.prepare('SELECT 1 FROM releases WHERE resource_id=? AND version=?').get(id, draft.version)) fail(409, '这个版本已发布，请填写新版本名或留空。');
    const next = db.prepare('SELECT COALESCE(MAX(number),0)+1 AS number FROM releases WHERE resource_id=?').get(id).number;
    db.prepare('INSERT INTO releases(id,resource_id,number,url,version,notes,created_at,file_id) VALUES (?,?,?,?,?,?,?,?)').run(randomUUID(), id, next, draft.url, draft.version, draft.notes, Date.now(), draft.file_id || null);
  };
  const assets = path.resolve(options.assetsDir || path.join(root, 'dist'));
  const oauthFetch = options.oauthFetch || fetch;
  const mime = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8', '.svg': 'image/svg+xml', '.png': 'image/png', '.webp': 'image/webp', '.ico': 'image/x-icon' };
  const server = http.createServer(async (req, res) => {
    res.setHeader('X-Content-Type-Options', 'nosniff');
    res.setHeader('Referrer-Policy', 'no-referrer');
    res.setHeader('X-Frame-Options', 'DENY');
    res.setHeader('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' https: http: data:; connect-src 'self'; object-src 'none'; base-uri 'self'; frame-ancestors 'none'; form-action 'self'");
    try {
      const url = new URL(req.url, publicUrl);
      if (url.pathname === prefix.slice(0, -1)) return redirect(res, prefix);
      if (!url.pathname.startsWith(prefix)) return json(res, 404, { error: '页面不存在。' });
      const route = url.pathname.slice(prefix.length);
      if (route === 'api/health' && req.method === 'GET') return json(res, 200, { ok: true });
      if (route === 'api/session' && req.method === 'GET') {
        const current = session(req);
        if (moderation.isBanned(current)) {
          db.prepare('DELETE FROM sessions WHERE token_hash=?').run(digest(cookies(req).be_session));
          res.setHeader('Set-Cookie', cookie('be_session', '', 0));
          return json(res, 200, sessionView(null));
        }
        return json(res, 200, sessionView(current));
      }
      if (route === 'api/profile' && req.method === 'PUT') {
        const user = authorize(req);
        rate(`profile:${user.id}`, 20, 3600000);
        const body = await bodyOf(req);
        const login = text(body.login, 100, '显示名字', true);
        const avatar = link(body.avatar, '头像地址');
        if (avatar && !avatar.startsWith('https://')) fail(400, '头像地址必须使用 HTTPS。');
        db.prepare('UPDATE users SET login=?, avatar=? WHERE id=?').run(login, avatar, user.id);
        return json(res, 200, sessionView(session(req)));
      }
      if (route === 'api/uploads/sessions' && req.method === 'POST') {
        const user = authorize(req);
        rate(`upload-session:${user.id}`, 60, 3600000);
        const body = await bodyOf(req);
        return json(res, 201, await uploads.beginFile(user, body.filename, body.size));
      }
      const uploadSessionRoute = /^api\/uploads\/sessions\/([a-f0-9-]{36})(?:\/(complete))?$/.exec(route);
      if (uploadSessionRoute) {
        const id = uploadSessionRoute[1];
        if (req.method === 'GET' && !uploadSessionRoute[2]) {
          // Same-origin browser GETs may omit Origin. This endpoint is read-only,
          // so authenticate the session and owner without requiring CSRF headers.
          const viewer = session(req);
          if (!viewer) fail(401, '请先登录。');
          moderation.requireNotBanned(viewer);
          return json(res, 200, uploads.progress(id, viewer));
        }
        const user = authorize(req);
        if (req.method === 'PATCH' && !uploadSessionRoute[2]) {
          rate(`upload-chunks:${user.id}`, 600, 3600000); rate('upload-chunks-global', 6000, 3600000);
          const offset = Number(req.headers['upload-offset']);
          return json(res, 200, await uploads.appendFileChunk(req, id, user, offset));
        }
        if (req.method === 'POST' && uploadSessionRoute[2]) return json(res, 201, await uploads.finishFile(id, user));
      }
      if (route === 'api/uploads' && req.method === 'POST') {
        const user = authorize(req);
        const kind = url.searchParams.get('kind');
        if (kind === 'file' && !canUploadFiles(user)) fail(403, '当前账号没有作品文件上传权限。');
        rate(`upload:${user.id}`, 60, 3600000); rate('upload-global', 300, 3600000);
        return json(res, 201, await uploads.receive(req, user, kind));
      }
      const uploadRoute = /^api\/uploads\/([a-f0-9-]{36})$/.exec(route);
      if (uploadRoute && req.method === 'DELETE') { await uploads.remove(uploadRoute[1], authorize(req)); return json(res, 200, { ok: true }); }
      const mediaRoute = /^media\/([a-f0-9-]{36})$/.exec(route);
      if (mediaRoute && ['GET','HEAD'].includes(req.method)) return await uploads.serve(req, res, mediaRoute[1], session(req), url.searchParams.has('thumb'));
      if (await social.handle(route, req, res, url)) return;
      if (route === 'api/logout' && req.method === 'POST') {
        authorize(req); db.prepare('DELETE FROM sessions WHERE token_hash=?').run(digest(cookies(req).be_session));
        res.setHeader('Set-Cookie', cookie('be_session', '', 0)); return json(res, 200, { ok: true });
      }
      if (route === 'auth/github' && req.method === 'GET') {
        if (!githubEnabled) return redirect(res, `${prefix}#/publish?login=unavailable`);
        const clientIp = String(req.headers['x-forwarded-for'] || req.socket.remoteAddress).slice(0, 128);
        rate(`auth:${clientIp}`, 30, 900000);
        const state = token(), verifier = token();
        db.prepare('INSERT INTO oauth_states VALUES (?,?,?)').run(digest(state), verifier, Date.now() + 600000);
        const target = new URL('https://github.com/login/oauth/authorize');
        target.search = new URLSearchParams({ client_id: githubId, redirect_uri: githubCallbackUrl(req), state, code_challenge: createHash('sha256').update(verifier).digest('base64url'), code_challenge_method: 'S256' }).toString();
        return redirect(res, target.href, { 'Set-Cookie': cookie('be_oauth', state, 600) });
      }
      if (route === 'auth/github/callback' && req.method === 'GET') {
        if (!githubEnabled) return redirect(res, `${prefix}#/publish?login=unavailable`);
        const state = url.searchParams.get('state') || '';
        const record = state.length <= 128 && state === cookies(req).be_oauth ? db.prepare('SELECT * FROM oauth_states WHERE state_hash=? AND expires_at>?').get(digest(state), Date.now()) : null;
        if (!record) return redirect(res, `${prefix}#/publish?login=failed`, { 'Set-Cookie': cookie('be_oauth', '', 0) });
        db.prepare('DELETE FROM oauth_states WHERE state_hash=?').run(digest(state));
        const code = url.searchParams.get('code');
        if (!code || code.length > 256 || url.searchParams.has('error')) return redirect(res, `${prefix}#/publish?login=failed`, { 'Set-Cookie': cookie('be_oauth', '', 0) });
        try {
          const exchanged = await oauthFetch('https://github.com/login/oauth/access_token', { method: 'POST', signal: AbortSignal.timeout(15000), headers: { Accept: 'application/json', 'Content-Type': 'application/x-www-form-urlencoded' }, body: new URLSearchParams({ client_id: githubId, client_secret: githubSecret, code, code_verifier: record.verifier, redirect_uri: githubCallbackUrl(req) }) });
          const access = await exchanged.json();
          if (!exchanged.ok || typeof access.access_token !== 'string') throw new Error('exchange');
          const response = await oauthFetch('https://api.github.com/user', { signal: AbortSignal.timeout(15000), headers: { Authorization: `Bearer ${access.access_token}`, Accept: 'application/vnd.github+json', 'User-Agent': 'BetterEndfieldNext-ModCenter' } });
          const profile = await response.json();
          if (!response.ok || !Number.isSafeInteger(profile.id) || profile.id <= 0 || typeof profile.login !== 'string') throw new Error('profile');
          const known = db.prepare('SELECT id,banned_at FROM users WHERE github_id=?').get(String(profile.id));
          if (moderation.isBanned(known)) return redirect(res, `${prefix}#/publish?login=banned`, { 'Set-Cookie': [cookie('be_session', '', 0), cookie('be_oauth', '', 0)] });
          const id = known?.id || randomUUID();
          const login = text(profile.login, 100, 'GitHub 用户名', true);
          const avatar = /^https:\/\/avatars\.githubusercontent\.com\//.test(profile.avatar_url || '') ? profile.avatar_url : '';
          const profileUrl = `https://github.com/${encodeURIComponent(login)}`;
          db.prepare('INSERT INTO users (id,github_id,login,avatar,profile_url) VALUES (?,?,?,?,?) ON CONFLICT(github_id) DO UPDATE SET login=excluded.login,avatar=excluded.avatar,profile_url=excluded.profile_url').run(id, String(profile.id), login, avatar, profileUrl);
          const issued = makeSession(db, id);
          return redirect(res, `${prefix}#/publish`, { 'Set-Cookie': [cookie('be_session', issued.value, 30 * 86400), cookie('be_oauth', '', 0)] });
        } catch { return redirect(res, `${prefix}#/publish?login=failed`, { 'Set-Cookie': cookie('be_oauth', '', 0) }); }
      }
      if (route === 'auth/email/request' && req.method === 'POST') {
        if (!emailEnabled) fail(503, '邮箱登录暂未配置。');
        if (!allowedOrigins.has(req.headers.origin)) fail(403, '请求来源不正确，请刷新页面后重试。');
        const body = await bodyOf(req);
        const email = emailAddress(body.email);
        const binding = body.purpose === 'bind';
        const user = binding ? authorize(req) : null;
        if (user?.email && user.email !== email) fail(409, '账号已绑定邮箱。');
        if (!binding) moderation.requireNotBanned(db.prepare('SELECT * FROM users WHERE email=?').get(email));
        const clientIp = String(req.headers['x-forwarded-for'] || req.socket.remoteAddress).slice(0, 128);
        rate(`email-ip:${clientIp}`, 5, 900000);
        rate(`email:${digest(email)}`, 3, 900000);
        rate('email-global', 100, 86400000);
        const value = token(), code = randomInt(100000, 1000000).toString();
        const previous = cookies(req).be_email;
        if (previous?.length <= 128) db.prepare('DELETE FROM email_codes WHERE challenge_hash=?').run(digest(previous));
        db.prepare('DELETE FROM email_codes WHERE expires_at<?').run(Date.now());
        db.prepare('INSERT INTO email_codes(challenge_hash,code_hash,email,user_id,expires_at) VALUES (?,?,?,?,?)').run(digest(value), digest(`${value}:${code}`), email, user?.id || null, Date.now() + 10 * 60 * 1000);
        const english = body.lang === 'en';
        try {
          await sendEmail({ from: smtpFrom, to: email,
            subject: english ? 'Better Endfield sign-in code' : 'Better Endfield 下载站验证码',
            text: english ? `Your ${binding ? 'email linking' : 'sign-in'} code is: ${code}\n\nEnter it in the browser where you requested it. It expires in 10 minutes. If you did not request this email, ignore it.` : `你的${binding ? '邮箱绑定' : '登录'}验证码为：${code}\n\n请回到申请验证码的网页填写，10 分钟内有效。如果不是你发起的请求，可以忽略此邮件。` });
        } catch {
          db.prepare('DELETE FROM email_codes WHERE challenge_hash=?').run(digest(value));
          fail(503, '登录邮件发送失败，请稍后重试。');
        }
        res.setHeader('Set-Cookie', cookie('be_email', value, 600));
        return json(res, 202, { ok: true });
      }
      if (route === 'auth/email/verify' && req.method === 'POST') {
        if (!emailEnabled) fail(503, '邮箱登录暂未配置。');
        if (!allowedOrigins.has(req.headers.origin)) fail(403, '请求来源不正确，请刷新页面后重试。');
        const body = await bodyOf(req);
        const code = text(body.code, 6, '验证码', true);
        if (!/^\d{6}$/.test(code)) fail(400, '请填写六位数字验证码。');
        const value = cookies(req).be_email || '';
        const challenge = value.length <= 128 ? db.prepare('SELECT * FROM email_codes WHERE challenge_hash=? AND expires_at>?').get(digest(value), Date.now()) : null;
        if (!challenge || challenge.attempts >= 5) fail(400, '验证码无效或已过期，请重新发送。');
        if (!timingSafeEqual(Buffer.from(challenge.code_hash), Buffer.from(digest(`${value}:${code}`)))) {
          db.prepare('UPDATE email_codes SET attempts=attempts+1 WHERE challenge_hash=?').run(digest(value));
          fail(400, '验证码不正确，请重试。');
        }
        const bindingUser = challenge.user_id ? authorize(req) : null;
        if (bindingUser && bindingUser.id !== challenge.user_id) fail(403, '登录状态已变化，请刷新页面后重试。');
        const id = transaction(() => {
          const existing = db.prepare('SELECT * FROM users WHERE email=?').get(challenge.email);
          db.prepare('DELETE FROM email_codes WHERE challenge_hash=?').run(digest(value));
          if (bindingUser) {
            if (existing && existing.id !== bindingUser.id) fail(409, '该邮箱已用于另一个账号，请使用其他邮箱。');
            if (bindingUser.email && bindingUser.email !== challenge.email) fail(409, '账号已绑定邮箱。');
            db.prepare('UPDATE users SET email=? WHERE id=?').run(challenge.email, bindingUser.id);
            return bindingUser.id;
          }
          if (existing) { moderation.requireNotBanned(existing); return existing.id; }
          const userId = randomUUID();
          db.prepare('INSERT INTO users (id,github_id,login,avatar,profile_url,email) VALUES (?,?,?,?,?,?)').run(userId, null, `creator-${userId.slice(0, 8)}`, '', '', challenge.email);
          return userId;
        });
        const issued = makeSession(db, id);
        res.setHeader('Set-Cookie', [cookie('be_session', issued.value, 30 * 86400), cookie('be_email', '', 0)]);
        const user = db.prepare('SELECT * FROM users WHERE id=?').get(id);
        return json(res, 200, { ...sessionView(user), csrf: issued.csrf });
      }
      if (route === 'api/resources' && req.method === 'GET') {
        const category = url.searchParams.get('type') || '';
        if (category && !typeIds.has(category)) fail(400, '资源类型不正确。');
        const query = text(url.searchParams.get('q'), 120, '搜索内容');
        const page = Math.max(1, Math.min(100000, Number(url.searchParams.get('page')) || 1)) | 0;
        const mine = url.searchParams.get('mine') === '1';
        const manage = url.searchParams.get('manage') === '1';
        const viewer = session(req);
        const user = mine ? viewer : null;
        if (mine && !user) fail(401, '请先登录。');
        if (manage && !canAdmin(viewer)) fail(403, '只有管理员可以查看作品管理列表。');
        const filterVisibility = manage ? url.searchParams.get('visibility') || '' : '';
        if (filterVisibility && !['public','author-hidden','admin-hidden'].includes(filterVisibility)) fail(400, '作品展示状态不正确。');
        const where = [], params = [];
        if (category) { where.push('r.type=?'); params.push(category); }
        applyTargetFilter(url.searchParams, where, params);
        if (query) { where.push('(r.name LIKE ? OR r.description LIKE ? OR u.login LIKE ?)'); params.push(...Array(3).fill(`%${query}%`)); }
        if (mine) { where.push('r.owner_id=?'); params.push(user.id); }
        else if (!manage) where.push('r.author_hidden=0 AND r.admin_hidden=0');
        if (filterVisibility === 'public') where.push('r.author_hidden=0 AND r.admin_hidden=0');
        if (filterVisibility === 'author-hidden') where.push('r.author_hidden=1 AND r.admin_hidden=0');
        if (filterVisibility === 'admin-hidden') where.push('r.admin_hidden=1');
        const clause = where.length ? `WHERE ${where.join(' AND ')}` : '';
        const total = db.prepare(`SELECT COUNT(*) AS total FROM resources r JOIN users u ON u.id=r.owner_id ${clause}`).get(...params).total;
        const sort = url.searchParams.get('sort');
        const orderBy = sort === 'newest' ? 'r.created_at DESC,r.id' : sort === 'downloads' ? 'COALESCE((SELECT downloads FROM resource_download_counts d WHERE d.resource_id=r.id),0) DESC,r.updated_at DESC,r.id' : 'r.updated_at DESC,r.id';
        const items = db.prepare(`SELECT r.* FROM resources r JOIN users u ON u.id=r.owner_id ${clause} ORDER BY ${orderBy} LIMIT 24 OFFSET ?`).all(...params, (page - 1) * 24).map(row => resourceView(row, false, viewer));
        const counts = Object.fromEntries(types.map(item => [item.id, 0]));
        const rows = mine ? db.prepare('SELECT type,COUNT(*) AS n FROM resources WHERE owner_id=? GROUP BY type').all(user.id) : db.prepare(`SELECT type,COUNT(*) AS n FROM resources ${manage ? '' : 'WHERE author_hidden=0 AND admin_hidden=0'} GROUP BY type`).all();
        for (const row of rows) counts[row.type] = row.n;
        return json(res, 200, { items, counts, total, page, pages: Math.max(1, Math.ceil(total / 24)) });
      }
      if (route === 'api/resources' && req.method === 'POST') {
        const user = authorize(req); rate(`write:${user.id}`, 60, 3600000);
        const draft = prepareDraft(await bodyOf(req), user);
        const id = randomUUID(), now = Date.now();
        transaction(() => { db.prepare('INSERT INTO resources(id,name,type,description,cover,owner_id,created_at,updated_at) VALUES (?,?,?,?,?,?,?,?)').run(id, draft.name, draft.type, draft.description, draft.cover, user.id, now, now); addRelease(id, draft); categories.save(id, draft.type, draft.target_ids || []); uploads.setGallery(id, draft.image_ids || []); });
        return json(res, 201, resourceView(db.prepare('SELECT * FROM resources WHERE id=?').get(id), true, user.id));
      }
      const categoryRoute = /^api\/resources\/([a-f0-9-]{36})\/category$/.exec(route);
      if (categoryRoute && req.method === 'PUT') {
        const user = authorize(req);
        const body = await bodyOf(req);
        const row = db.prepare('SELECT * FROM resources WHERE id=?').get(categoryRoute[1]);
        if (!row) fail(404, '作品不存在或已被删除。');
        if (row.owner_id !== user.id && !canAdmin(user)) fail(403, '只有发布者或管理员可以调整分类。');
        if (!typeIds.has(body?.type)) fail(400, '资源类型不正确。');
        const ids = validateTargets(body.type, body.target_ids);
        transaction(() => categories.save(row.id, body.type, ids ?? (row.type === body.type ? categories.list(row.id) : [])));
        return json(res, 200, resourceView(db.prepare('SELECT * FROM resources WHERE id=?').get(row.id), true, user));
      }
      const visibilityRoute = /^api\/resources\/([a-f0-9-]{36})\/visibility$/.exec(route);
      if (visibilityRoute && req.method === 'PUT') {
        const user = authorize(req); rate(`visibility:${user.id}`, 60, 3600000);
        const row = db.prepare('SELECT * FROM resources WHERE id=?').get(visibilityRoute[1]);
        if (!row) fail(404, '作品不存在或已被删除。');
        const body = await bodyOf(req);
        if (typeof body.hidden !== 'boolean') fail(400, '作品展示状态不正确。');
        const reason = canAdmin(user) ? text(body.reason, 500, '隐藏原因') : '';
        visibility.change(row, user, body.hidden, reason, body.keepAuthorHidden === true);
        return json(res, 200, resourceView(db.prepare('SELECT * FROM resources WHERE id=?').get(row.id), true, user));
      }
      if (route === 'api/admin/users' && req.method === 'GET') {
        return json(res, 200, moderation.listUsers({ viewer: session(req), query: text(url.searchParams.get('q'), 120, '搜索内容'), banned: url.searchParams.get('banned') || '', page: Math.max(1, Math.min(100000, Number(url.searchParams.get('page')) || 1)) | 0 }));
      }
      const banRoute = /^api\/users\/([A-Za-z0-9_-]{1,64})\/ban$/.exec(route);
      if (banRoute && req.method === 'PUT') {
        const actor = authorize(req);
        const body = await bodyOf(req);
        return json(res, 200, moderation.setBan({ actor, targetId: banRoute[1], banned: body?.banned, reason: body?.reason, hideWorks: Boolean(body?.hideWorks), deleteComments: Boolean(body?.deleteComments) }));
      }
      const releaseRoute = /^api\/resources\/([a-f0-9-]{36})\/releases\/([a-f0-9-]{36})$/.exec(route);
      if (releaseRoute && req.method === 'DELETE') {
        const [, id, releaseId] = releaseRoute;
        const user = authorize(req);
        rate(`write:${user.id}`, 60, 3600000);
        const { resource, fileId } = transaction(() => {
          const row = owned(id, user);
          const release = db.prepare('SELECT number,file_id FROM releases WHERE resource_id=? AND id=?').get(id, releaseId);
          if (!release) fail(404, '版本不存在或已被删除。');
          if (!db.prepare('SELECT 1 FROM releases WHERE resource_id=? AND number>? LIMIT 1').get(id, release.number))
            fail(409, '不能删除最新版本，请先发布新版本。');
          if (release.file_id) {
            db.prepare('INSERT INTO deleted_release_files(resource_id,number,file_id) VALUES (?,?,?)').run(id, release.number, release.file_id);
          }
          db.prepare('DELETE FROM releases WHERE resource_id=? AND id=?').run(id, releaseId);
          return { resource: resourceView(row, true, user), fileId: release.file_id };
        });
        if (fileId) await uploads.purgeUnused([fileId]);
        return json(res, 200, resource);
      }
      const resourceRoute = /^api\/resources\/([a-f0-9-]{36})(\/releases)?$/.exec(route);
      if (resourceRoute) {
        const id = resourceRoute[1];
        if (!resourceRoute[2] && req.method === 'GET') {
          const row = db.prepare('SELECT * FROM resources WHERE id=?').get(id);
          if (!row) fail(404, '作品不存在或已被删除。');
          const viewer = session(req); visibility.requireReadable(row, viewer);
          return json(res, 200, resourceView(row, true, viewer));
        }
        if (resourceRoute[2] && req.method === 'POST') {
          const user = authorize(req); rate(`write:${user.id}`, 60, 3600000); const row = owned(id, user);
          const draft = prepareDraft(await bodyOf(req), user, true);
          transaction(() => { addRelease(id, draft); db.prepare('UPDATE resources SET updated_at=? WHERE id=?').run(Date.now(), id); });
          return json(res, 201, resourceView(db.prepare('SELECT * FROM resources WHERE id=?').get(id), true, user.id));
        }
        if (!resourceRoute[2] && req.method === 'PUT') {
          const user = authorize(req); rate(`write:${user.id}`, 60, 3600000); const row = owned(id, user);
          const draft = prepareDraft(await bodyOf(req), user);
          const latest = db.prepare('SELECT * FROM releases WHERE resource_id=? ORDER BY number DESC LIMIT 1').get(id);
          const newRelease = draft.url !== releaseView(latest).url || draft.version !== latest.version;
          if (!newRelease && draft.notes && draft.notes !== latest.notes)
            fail(400, '更新说明随新版本发布，请先修改下载链接或版本名。');
          transaction(() => {
            if (newRelease) addRelease(id, draft);
            db.prepare('UPDATE resources SET name=?,description=?,cover=?,updated_at=? WHERE id=?').run(draft.name, draft.description, draft.cover, Date.now(), id);
            if (draft.type !== row.type || draft.target_ids !== undefined) categories.save(id, draft.type, draft.target_ids || []);
            if (draft.image_ids !== undefined) uploads.setGallery(id, draft.image_ids);
          });
          return json(res, 200, resourceView(db.prepare('SELECT * FROM resources WHERE id=?').get(id), true, user.id));
        }
        if (!resourceRoute[2] && req.method === 'DELETE') {
          const user = authorize(req);
          const row = db.prepare('SELECT * FROM resources WHERE id=?').get(id);
          if (!row) fail(404, '作品不存在或已被删除。');
          if (row.owner_id !== user.id && !canAdmin(user)) fail(403, '只有发布者或管理员可以删除这份作品。');
          const relatedUploadIds = transaction(() => {
            const imageIds = db.prepare('SELECT upload_id FROM resource_images WHERE resource_id=?').all(id).map(item => item.upload_id);
            const fileIds = db.prepare('SELECT file_id FROM releases WHERE resource_id=? AND file_id IS NOT NULL').all(id).map(item => item.file_id);
            db.prepare('DELETE FROM resources WHERE id=?').run(id);
            return [...imageIds, ...fileIds];
          });
          await uploads.purgeUnused(relatedUploadIds);
          return json(res, 200, { ok: true });
        }
      }
      if (route.startsWith('api/') || route.startsWith('auth/')) return json(res, 404, { error: '接口不存在。' });
      if (!['GET', 'HEAD'].includes(req.method)) return json(res, 405, { error: '请求方法不支持。' });
      let relative;
      try { relative = decodeURIComponent(route); } catch { fail(400, '地址格式不正确。'); }
      if (relative.includes('\\') || relative.includes('\0') || relative.split('/').some(part => part.startsWith('.'))) fail(404, '页面不存在。');
      const filename = path.resolve(assets, relative || 'index.html');
      if (!filename.startsWith(`${assets}${path.sep}`)) fail(404, '页面不存在。');
      let info; try { info = await stat(filename); } catch { fail(404, '页面不存在。'); }
      if (!info.isFile()) fail(404, '页面不存在。');
      res.writeHead(200, { 'Content-Type': mime[path.extname(filename)] || 'application/octet-stream', 'Content-Length': info.size, 'Cache-Control': relative.startsWith('assets/') ? 'public,max-age=31536000,immutable' : 'no-cache' });
      if (req.method === 'HEAD') return res.end();
      const stream = createReadStream(filename); stream.on('error', () => res.destroy()); stream.pipe(res);
    } catch (error) {
      if (!req.complete) req.resume();
      if (res.headersSent) return res.destroy();
      const status = Number(error.status) || 500;
      if (status === 500) console.error('Request failed:', error.code || error.name);
      json(res, status, { error: status === 500 ? '服务暂时不可用，请稍后重试。' : error.message, ...(error.visibility ? { visibility: error.visibility, reason: error.reason } : {}) });
    }
  });
  server.requestTimeout = 900000; server.headersTimeout = 30000; server.maxHeadersCount = 48; server.maxConnections = 128;
  let uploadCleanup = Promise.resolve();
  const cleanup = setInterval(() => { db.prepare('DELETE FROM sessions WHERE expires_at<?').run(Date.now()); db.prepare('DELETE FROM oauth_states WHERE expires_at<?').run(Date.now()); db.prepare('DELETE FROM email_codes WHERE expires_at<?').run(Date.now()); uploadCleanup = uploads.cleanup().catch(() => console.error('Upload cleanup failed')); }, 600000).unref();
  return { server, db, close: () => new Promise(resolve => { clearInterval(cleanup); server.close(async () => { await uploadCleanup; mailer?.close(); db.close(); resolve(); }); server.closeIdleConnections(); }) };
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
  const app = createApp();
  const port = Number(process.env.PORT || 9017);
  // Defaults to loopback; a container needs 0.0.0.0 so the port mapping works.
  const host = process.env.HOST || '127.0.0.1';
  app.server.listen(port, host, () => console.info(`Endfield resource center listening on ${host}:${port}`));
  process.on('SIGTERM', () => app.close().then(() => process.exit(0)));
}
