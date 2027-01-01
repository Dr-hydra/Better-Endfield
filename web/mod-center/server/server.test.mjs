import sharp from 'sharp';
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { access, mkdtemp, readdir, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { Readable } from 'node:stream';
import { createApp, makeSession, validateDraft } from './server.mjs';
import { createUploads, storageQuotas } from './uploads.mjs';

const minimum = { name: '测试模型', type: 'character', url: 'https://example.com/model.zip' };
const png = await sharp({ create: { width: 1280, height: 800, channels: 3, background: '#efcd45' } }).png().toBuffer();
const uploadHeaders = name => ({ 'Content-Type': 'application/octet-stream', 'X-Upload-Name': encodeURIComponent(name) });
async function fixture(extra = {}) {
  const uploadDirectory = await mkdtemp(path.join(tmpdir(), 'endfield-upload-test-'));
  const app = createApp({ databasePath: ':memory:', publicUrl: 'https://mods.example/endfield/', uploadDirectory, ...extra });
  app.db.prepare('INSERT INTO users (id,github_id,login,avatar,profile_url) VALUES (?,?,?,?,?)').run('author', '123', 'creator', '', 'https://github.com/creator');
  app.db.prepare('INSERT INTO users (id,github_id,login,avatar,profile_url) VALUES (?,?,?,?,?)').run('other', '456', 'other', '', 'https://github.com/other');
  const author = makeSession(app.db, 'author'), other = makeSession(app.db, 'other');
  await new Promise(resolve => app.server.listen(0, '127.0.0.1', resolve));
  const root = `http://127.0.0.1:${app.server.address().port}/endfield/`;
  const call = async (route, { method = 'GET', body, raw, who = author, headers = {}, anonymous = false, origin = 'https://mods.example' } = {}) => {
    const response = await fetch(root + route, { method, redirect: 'manual', headers: {
      ...(anonymous ? {} : { Cookie: `be_session=${who.value}`, 'X-CSRF-Token': who.csrf }),
      ...(origin ? { Origin: origin } : {}), ...(body === undefined ? {} : { 'Content-Type': 'application/json' }), ...headers,
    }, ...(raw !== undefined ? { body: raw, duplex: 'half' } : body === undefined ? {} : { body: JSON.stringify(body) }) });
    return { status: response.status, headers: response.headers, data: method !== 'HEAD' && response.headers.get('content-type')?.includes('json') ? await response.json() : await response.text() };
  };
  return { ...app, call, author, other, uploadDirectory, close: async () => { await app.close(); await rm(uploadDirectory, { recursive: true, force: true }); } };
}

test('only name, type and link are required; dangerous URLs and unknown types are rejected', () => {
  assert.deepEqual(validateDraft(minimum), { ...minimum, version: '', cover: '', description: '', notes: '', file_id: '', image_ids: undefined, target_ids: undefined });
  for (const key of ['name', 'type', 'url']) assert.throws(() => validateDraft({ ...minimum, [key]: '' }), { status: 400 });
  for (const url of ['javascript:alert(1)', 'data:text/html,hello', 'file:///etc/passwd', 'https://user:pass@example.com/']) assert.throws(() => validateDraft({ ...minimum, url }), { status: 400 });
  assert.throws(() => validateDraft({ ...minimum, type: 'invalid' }), { status: 400 });
});
test('only this site and its configured aliases require ownership for media links', async () => {
  const app = await fixture({ allowedOrigins: 'https://origin.example' });
  try {
    for (const [origin, status] of [['https://mirror.example', 201], ['https://mods.example', 400], ['https://origin.example', 400]]) {
      const url = origin + '/endfield/media/123';
      assert.equal((await app.call('api/resources', { method: 'POST', body: { ...minimum, url } })).status, status);
    }
  } finally { await app.close(); }
});
test('anonymous writes are denied even when OAuth is not configured', async () => {
  const app = await fixture();
  try {
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum, anonymous: true })).status, 401);
    const session = await app.call('api/session', { anonymous: true });
    assert.equal(session.data.githubEnabled, false); assert.equal(session.data.user, null);
    assert.equal((await app.call('auth/github', { anonymous: true })).headers.get('location'), '/endfield/#/publish?login=unavailable');
  } finally { await app.close(); }
});
test('publish minimal resource, filter by type and search author without login', async () => {
  const app = await fixture();
  try {
    const created = await app.call('api/resources', { method: 'POST', body: minimum });
    assert.equal(created.status, 201); assert.equal(created.data.latest.number, 1); assert.equal(created.data.latest.version, '');
    const list = await app.call('api/resources?type=character&q=creator', { anonymous: true });
    assert.equal(list.data.total, 1); assert.equal(list.data.counts.character, 1); assert.equal(list.data.items[0].author.id, 'author');
    assert.equal((await app.call('api/resources?type=weapon', { anonymous: true })).data.total, 0);
    assert.equal((await app.call('api/resources?type=unknown', { anonymous: true })).status, 400);
    assert.equal((await app.call('api/resources?mine=1', { anonymous: true })).status, 401);
  } finally { await app.close(); }
});
test('character and weapon filters, admin recategorization, and one-time legacy migration', async () => {
  const app = await fixture({ adminGithubIds: '456' });
  try {
    const ids = ['chr_0016_laevat', 'chr_0004_pelica'];
    const item = (await app.call('api/resources', { method: 'POST', body: { ...minimum, target_ids: ids } })).data;
    assert.deepEqual(item.target_ids, ids);
    const total = async params => (await app.call('api/resources?' + params, { anonymous: true })).data.total;
    assert.equal(await total('target=' + ids[1]), 1);
    assert.equal(await total('target=unassigned'), 0);
    assert.equal(await total('type=weapon&target=' + ids[1]), 0);
    const path = 'api/resources/' + item.id + '/category';
    assert.equal((await app.call(path, { method: 'PUT', body: { type: 'weapon', target_ids: ids } })).status, 400);
    const updated = await app.call(path, { method: 'PUT', who: app.other, body: { type: 'weapon', target_ids: ['wpn_sword_0003'] } });
    assert.equal(updated.status, 200);
    assert.equal(updated.data.releases.length, 1);
    assert.equal(await total('weaponGroup=sword'), 1);
    assert.equal(await total('weaponGroup=lance'), 0);
    assert.equal(await total('target=wpn_sword_0003'), 1);
    assert.equal(await total('target=' + ids[0]), 0);
    const another = (await app.call('api/resources', { method: 'POST', who: app.other, body: minimum })).data;
    assert.equal((await app.call('api/resources/' + another.id + '/category', { method: 'PUT', body: { type: 'module' } })).status, 403);
    app.db.exec("DROP TABLE resource_targets");
    app.db.prepare("UPDATE resources SET type='skin', name=? WHERE id=?").run('诀  服装', item.id);
    app.db.prepare("UPDATE resources SET type='bem', name=? WHERE id=?").run('莱万汀 熔铸火焰', another.id);
    const { createCategories } = await import('./categories.mjs');
    const legacy = createCategories(app.db, run => run());
    assert.deepEqual(legacy.list(item.id), ['chr_0032_lizhiyan']);
    assert.equal(await total('weaponGroup=sword'), 1);
    legacy.save(item.id, 'character', ['universal']);
    assert.deepEqual(createCategories(app.db, run => run()).list(item.id), ['universal']);
    assert.equal(await total('target=universal'), 1);
  } finally { await app.close(); }
});

test('ownership, origin and CSRF are enforced', async () => {
  const app = await fixture();
  try {
    const created = await app.call('api/resources', { method: 'POST', body: minimum });
    for (const method of ['PUT', 'DELETE']) assert.equal((await app.call(`api/resources/${created.data.id}`, { method, body: minimum, who: app.other })).status, 403);
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum, headers: { Origin: 'https://attacker.example' } })).status, 403);
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum, headers: { 'X-CSRF-Token': 'invalid' } })).status, 403);
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum, headers: { 'Content-Type': 'text/plain' } })).status, 415);
  } finally { await app.close(); }
});
test('editing preserves old links and releases; duplicate version rolls back metadata changes', async () => {
  const app = await fixture();
  try {
    const first = await app.call('api/resources', { method: 'POST', body: { ...minimum, version: '1.0' } });
    const id = first.data.id;
    const edit = await app.call(`api/resources/${id}`, { method: 'PUT', body: { ...minimum, version: '1.0', description: '<script>alert(1)</script>\n安装说明' } });
    assert.equal(edit.status, 200); assert.equal(edit.data.releases.length, 1);
    const noteOnly = await app.call(`api/resources/${id}`, { method: 'PUT', body: { ...minimum, version: '1.0', notes: '没有新版本' } });
    assert.equal(noteOnly.status, 400); assert.match(noteOnly.data.error, /更新说明/);
    const update = await app.call(`api/resources/${id}/releases`, { method: 'POST', body: {
      url: 'https://example.com/new.zip', notes: '更新模型', image_ids: ['ignored'], cover: 'not a URL', description: 42,
    } });
    assert.equal(update.data.latest.notes, '更新模型');
    assert.equal(update.status, 201); assert.equal(update.data.releases.length, 2); assert.equal(update.data.releases[1].url, minimum.url);
    const duplicate = await app.call(`api/resources/${id}`, { method: 'PUT', body: { ...minimum, name: '不应该被保存', url: 'https://example.com/third.zip', version: '1.0' } });
    assert.equal(duplicate.status, 409);
    const current = await app.call(`api/resources/${id}`);
    assert.equal(current.data.name, minimum.name); assert.equal(current.data.releases.length, 2);
  } finally { await app.close(); }
});
test('only the author can delete a past release, without changing the latest release or its sequence', async () => {
  const app = await fixture({ adminGithubIds: '456' });
  try {
    const work = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    const other = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    const releases = `api/resources/${work.id}/releases`;
    const first = `${releases}/${work.latest.id}`;
    const del = { method: 'DELETE' };
    assert.equal((await app.call(first, del)).status, 409);
    const publish = version => app.call(releases, { method: 'POST', body: { version, url: minimum.url } });
    const second = (await publish('2.0')).data.latest;
    const third = (await publish('3.0')).data;
    const target = `${releases}/${second.id}`;
    assert.equal((await app.call(target, { ...del, anonymous: true })).status, 401);
    assert.equal((await app.call(target, { ...del, who: app.other })).status, 403);
    assert.equal((await app.call(target, { ...del, origin: 'https://other.example' })).status, 403);
    assert.equal((await app.call(target, { ...del, headers: { 'X-CSRF-Token': 'invalid' } })).status, 403);
    assert.equal((await app.call(`api/resources/${other.id}/releases/${second.id}`, del)).status, 404);
    assert.equal((await app.call(`${releases}/${third.latest.id}`, del)).status, 409);
    const removed = await app.call(target, del);
    assert.equal(removed.status, 200);
    assert.deepEqual(removed.data.latest, third.latest);
    assert.equal(removed.data.updated_at, third.updated_at);
    assert.deepEqual(removed.data.releases.map(item => item.number), [3, 1]);
    assert.equal((await app.call(target, del)).status, 404);
    assert.equal((await publish('2.0')).data.latest.number, 4);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM deleted_release_files').get().n, 0);
  } finally { await app.close(); }
});
test('deleting your resource removes its history; logout revokes the session', async () => {
  const app = await fixture();
  try {
    const created = await app.call('api/resources', { method: 'POST', body: minimum });
    assert.equal((await app.call(`api/resources/${created.data.id}`, { method: 'DELETE' })).status, 200);
    assert.equal((await app.call(`api/resources/${created.data.id}`)).status, 404);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM releases').get().n, 0);
    assert.equal((await app.call('api/logout', { method: 'POST', body: {} })).status, 200);
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum })).status, 401);
  } finally { await app.close(); }
});
test('OAuth state is browser-bound, single-use, and uses the stable GitHub account ID', async () => {
  let login = 'original-name'; let exchanges = 0;
  const app = await fixture({ githubId: 'test-client', githubSecret: 'test-secret', oauthFetch: async (url, options) => {
    if (url.includes('access_token')) { exchanges++; assert.ok(options.body.get('code_verifier')); return Response.json({ access_token: 'test-access-token' }); }
    return Response.json({ id: 999, login, avatar_url: 'https://avatars.githubusercontent.com/u/999' });
  } });
  try {
    async function authenticate() {
      const begin = await app.call('auth/github', { anonymous: true });
      const target = new URL(begin.headers.get('location'));
      assert.equal(target.hostname, 'github.com'); assert.equal(target.searchParams.get('code_challenge_method'), 'S256');
      assert.equal(target.searchParams.get('redirect_uri'), 'https://mods.example/endfield/auth/github/callback');
      const cookie = begin.headers.get('set-cookie').split(';')[0];
      assert.match(begin.headers.get('set-cookie'), /HttpOnly/); assert.match(begin.headers.get('set-cookie'), /Secure/);
      const callback = `auth/github/callback?code=test-code&state=${target.searchParams.get('state')}`;
      assert.match((await app.call(callback, { anonymous: true })).headers.get('location'), /login=failed/);
      const success = await app.call(callback, { anonymous: true, headers: { Cookie: cookie } });
      assert.equal(success.headers.get('location'), '/endfield/#/publish');
      const sessionCookie = success.headers.getSetCookie().find(value => value.startsWith('be_session=')).split(';')[0];
      assert.match((await app.call(callback, { anonymous: true, headers: { Cookie: cookie } })).headers.get('location'), /login=failed/);
      return (await app.call('api/session', { anonymous: true, headers: { Cookie: sessionCookie } })).data.user;
    }
    const original = await authenticate(); login = 'renamed-account'; const renamed = await authenticate();
    assert.equal(original.id, renamed.id); assert.equal(renamed.login, login); assert.equal(exchanges, 2);
  } finally { await app.close(); }
});

test('authors hide their own works; hidden works leave public listings, counts and search', async () => {
  const app = await fixture();
  try {
    const created = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    const endpoint = `api/resources/${created.id}/visibility`;
    assert.equal(created.visibility, 'public');
    assert.equal((await app.call(endpoint, { method: 'PUT', body: { hidden: true }, anonymous: true })).status, 401);
    assert.equal((await app.call(endpoint, { method: 'PUT', body: { hidden: true }, who: app.other })).status, 403);
    assert.equal((await app.call(endpoint, { method: 'PUT', body: { hidden: true }, headers: { 'X-CSRF-Token': 'wrong' } })).status, 403);
    assert.equal((await app.call(endpoint, { method: 'PUT', body: { hidden: 'yes' } })).status, 400);
    const hidden = await app.call(endpoint, { method: 'PUT', body: { hidden: true } });
    assert.equal(hidden.data.visibility, 'author-hidden');
    const list = (await app.call('api/resources?type=character&q=测试', { anonymous: true })).data;
    assert.equal(list.total, 0); assert.equal(list.counts.character, 0);
    assert.equal((await app.call('api/resources?mine=1')).data.items[0].visibility, 'author-hidden');
    assert.equal((await app.call(`api/resources/${created.id}`, { who: app.other })).status, 403);
    assert.equal((await app.call(`api/resources/${created.id}`, { anonymous: true })).data.visibility, 'author-hidden');
    assert.equal((await app.call('api/resources?manage=1')).status, 403);
    assert.equal((await app.call(endpoint, { method: 'PUT', body: { hidden: false } })).data.visibility, 'public');
    assert.equal((await app.call('api/resources', { anonymous: true })).data.total, 1);
  } finally { await app.close(); }
});

test('legacy uploader administration applies only while ADMIN_GITHUB_IDS is unset', async () => {
  const previous = process.env.ADMIN_GITHUB_IDS;
  try {
    delete process.env.ADMIN_GITHUB_IDS;
    for (const [adminGithubIds, admin] of [[undefined, true], ['', false]]) {
      const app = await fixture({ adminGithubIds, fileUploadGithubIds: '123' });
      try {
        const { data } = await app.call('api/session');
        assert.equal(data.canUploadFiles, true);
        assert.equal(data.isAdmin, admin);
      } finally { await app.close(); }
    }
  } finally {
    if (previous === undefined) delete process.env.ADMIN_GITHUB_IDS;
    else process.env.ADMIN_GITHUB_IDS = previous;
  }
});
test('administrator hiding overrides authors and survives edits/releases; only administrators can restore', async () => {
  const app = await fixture({ adminGithubIds: '456', fileUploadGithubIds: '123' });
  try {
    assert.equal((await app.call('api/session')).data.isAdmin, false);
    assert.equal((await app.call('api/session', { who: app.other })).data.isAdmin, true);
    assert.equal((await app.call('api/session', { who: app.other })).data.canUploadFiles, false);
    const created = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    const endpoint = `api/resources/${created.id}/visibility`;
    await app.call(endpoint, { method: 'PUT', body: { hidden: true } });
    const hidden = await app.call(endpoint, { method: 'PUT', who: app.other, body: { hidden: true, reason: '链接需要修正' } });
    assert.equal(hidden.data.visibility, 'admin-hidden'); assert.equal(hidden.data.author_hidden, true);
    assert.equal(hidden.data.hide_reason, '链接需要修正');
    const publicResponse = await app.call(`api/resources/${created.id}`, { anonymous: true });
    assert.equal(publicResponse.status, 403); assert.equal(publicResponse.data.reason, '链接需要修正');
    assert.equal(publicResponse.data.latest, undefined);
    assert.equal((await app.call(endpoint, { method: 'PUT', body: { hidden: false } })).status, 403);
    const edited = await app.call(`api/resources/${created.id}`, { method: 'PUT', body: { ...minimum, description: 'Changed', admin_hidden: false, visibility: 'public' } });
    assert.equal(edited.status, 200); assert.equal(edited.data.visibility, 'admin-hidden');
    const release = await app.call(`api/resources/${created.id}/releases`, { method: 'POST', body: { url: 'https://example.com/new.zip' } });
    assert.equal(release.data.visibility, 'admin-hidden'); assert.equal(release.data.releases.length, 2);
    const manage = (await app.call('api/resources?manage=1&visibility=admin-hidden', { who: app.other })).data;
    assert.equal(manage.total, 1); assert.equal(manage.counts.character, 1);
    assert.equal((await app.call('api/resources?manage=1&visibility=public', { who: app.other })).data.total, 0);
    const released = await app.call(endpoint, { method: 'PUT', who: app.other, body: { hidden: false, keepAuthorHidden: true } });
    assert.equal(released.data.visibility, 'author-hidden');
    assert.equal(released.data.author_hidden, true);
    assert.equal(released.data.admin_hidden, false);
    assert.equal((await app.call('api/resources', { anonymous: true })).data.total, 0);
    assert.equal((await app.call('api/resources/' + created.id, { anonymous: true })).status, 403);
    await app.call(endpoint, { method: 'PUT', who: app.other, body: { hidden: true } });
    const restored = await app.call(endpoint, { method: 'PUT', who: app.other, body: { hidden: false } });
    assert.equal(restored.data.author_hidden, false); assert.equal(restored.data.admin_hidden, false);
    assert.equal(restored.data.visibility, 'public');
    assert.equal(restored.data.hide_reason, '');
    assert.equal((await app.call('api/resources', { anonymous: true })).data.total, 1);
  } finally { await app.close(); }
});

test('hidden works also protect comments, likes and hosted media while retaining all records', async () => {
  const app = await fixture({ fileUploadGithubIds: '123', adminGithubIds: '456' });
  try {
    const image = (await app.call('api/uploads?kind=image', { method: 'POST', raw: png, headers: uploadHeaders('gallery.png') })).data;
    const file = (await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('mod-content'), headers: uploadHeaders('mod.zip') })).data;
    const created = (await app.call('api/resources', { method: 'POST', body: { ...minimum, url: '', file_id: file.id, image_ids: [image.id] } })).data;
    await app.call(`api/resources/${created.id}/comments`, { method: 'POST', body: { body: 'Retained comment' } });
    await app.call(`api/resources/${created.id}/likes`, { method: 'PUT' });
    await app.call(`api/resources/${created.id}/visibility`, { method: 'PUT', body: { hidden: true }, who: app.other });
    for (const route of [`api/resources/${created.id}/comments`, `media/${image.id}`, `media/${image.id}?thumb`, `media/${file.id}`]) {
      assert.equal((await app.call(route, { anonymous: true })).status, 403);
      assert.equal((await app.call(route)).status, 200);
      assert.equal((await app.call(route, { who: app.other })).status, 200);
    }
    assert.equal((await app.call(`media/${file.id}`, { method: 'HEAD', anonymous: true })).status, 403);
    assert.equal((await app.call(`media/${file.id}`, { headers: { Range: 'bytes=0-2' }, anonymous: true })).status, 403);
    assert.equal((await app.call(`api/resources/${created.id}/likes`, { method: 'PUT', anonymous: true })).status, 403);
    await app.call(`api/resources/${created.id}/visibility`, { method: 'PUT', body: { hidden: false }, who: app.other });
    const restored = (await app.call(`api/resources/${created.id}`)).data;
    assert.equal(restored.comments, 1); assert.equal(restored.likes, 1); assert.equal(restored.images.length, 1);
    assert.equal((await app.call(`media/${file.id}`, { anonymous: true })).data, 'mod-content');
  } finally { await app.close(); }
});

test('profile edits retain the active session for the next write', async () => {
  const app = await fixture();
  try {
    const profile = await app.call('api/profile', { method: 'PUT', body: { login: 'renamed', avatar: '' } });
    assert.equal(profile.status, 200);
    assert.equal(profile.data.user.login, 'renamed');
    assert.equal(profile.data.csrf, app.author.csrf);
    const who = { ...app.author, csrf: profile.data.csrf };
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum, who })).status, 201);
    assert.equal((await app.call('api/logout', { method: 'POST', who })).status, 200);
  } finally { await app.close(); }
});

test('likes require login and CSRF, are unique per account, and can be cancelled', async () => {
  const app = await fixture();
  try {
    const resource = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    const endpoint = `api/resources/${resource.id}/likes`;
    assert.equal((await app.call(endpoint, { method: 'PUT', anonymous: true })).status, 401);
    assert.equal((await app.call(endpoint, { method: 'PUT', headers: { 'X-CSRF-Token': 'wrong' } })).status, 403);
    assert.equal((await app.call(endpoint, { method: 'PUT' })).data.likes, 1);
    assert.equal((await app.call(endpoint, { method: 'PUT' })).data.likes, 1);
    assert.equal((await app.call(endpoint, { method: 'PUT', who: app.other })).data.likes, 2);
    const anonymous = (await app.call(`api/resources/${resource.id}`, { anonymous: true })).data;
    assert.equal(anonymous.likes, 2); assert.equal(anonymous.liked, false);
    assert.equal((await app.call(endpoint, { method: 'DELETE' })).data.likes, 1);
    assert.equal((await app.call(endpoint, { method: 'DELETE' })).data.liked, false);
    assert.equal((await app.call('api/resources')).data.items[0].likes, 1);
  } finally { await app.close(); }
});

test('comments remain plain text, enforce limits, pagination, and self/owner/admin deletion', async () => {
  const app = await fixture({ adminGithubIds: '789' });
  try {
    const resource = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    const endpoint = `api/resources/${resource.id}/comments`;
    assert.equal((await app.call(endpoint, { method: 'POST', anonymous: true, body: { body: 'hi' } })).status, 401);
    assert.equal((await app.call(endpoint, { method: 'POST', body: { body: ' ' } })).status, 400);
    assert.equal((await app.call(endpoint, { method: 'POST', body: { body: 'x'.repeat(2001) } })).status, 400);
    const posted = await app.call(endpoint, { method: 'POST', body: { body: '<script>alert(1)</script>\n评论' } });
    assert.equal(posted.status, 201);
    assert.equal((await app.call(endpoint, { method: 'POST', body: { body: 'again' } })).status, 429);
    const list = await app.call(endpoint, { anonymous: true });
    assert.equal(list.data.items[0].body, '<script>alert(1)</script>\n评论');
    assert.equal(list.data.items[0].canDelete, false);
    assert.equal((await app.call(`${endpoint}/${posted.data.id}`, { method: 'DELETE', who: app.other })).status, 403);
    assert.equal((await app.call(`${endpoint}/${posted.data.id}`, { method: 'DELETE' })).status, 200);
    const other = await app.call(endpoint, { method: 'POST', who: app.other, body: { body: 'other comment' } });
    assert.equal((await app.call(endpoint)).data.items[0].canDelete, true);
    assert.equal((await app.call(`${endpoint}/${other.data.id}`, { method: 'DELETE' })).status, 200);
    app.db.prepare('INSERT INTO users (id,github_id,login,avatar,profile_url) VALUES (?,?,?,?,?)').run('staff', '789', 'staff', '', '');
    const admin = makeSession(app.db, 'staff');
    const second = (await app.call('api/resources', { method: 'POST', who: app.other, body: minimum })).data;
    const secondEndpoint = 'api/resources/' + second.id + '/comments';
    const comment = (await app.call(secondEndpoint, { method: 'POST', who: app.other, body: { body: 'different work' } })).data;
    assert.equal((await app.call(secondEndpoint)).data.items[0].canDelete, false);
    assert.equal((await app.call(endpoint + '/' + comment.id, { method: 'DELETE' })).status, 404);
    assert.equal((await app.call(secondEndpoint + '/' + comment.id, { method: 'DELETE' })).status, 403);
    assert.equal((await app.call(secondEndpoint + '/' + comment.id, { method: 'DELETE', who: admin })).status, 200);
    for (let index = 0; index < 25; index++) app.db.prepare('INSERT INTO comments VALUES (?,?,?,?,?)').run(`comment-${index}`, resource.id, 'other', 'comment', index);
    assert.equal((await app.call(endpoint)).data.items.length, 20);
    assert.equal((await app.call(`${endpoint}?page=2`)).data.items.length, 5);
    await app.call(`api/resources/${resource.id}`, { method: 'DELETE' });
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM comments').get().n, 0);
  } finally { await app.close(); }
});

test('file upload rights use stable GitHub IDs; hosted files preserve old releases and support ranges', async () => {
  const app = await fixture({ fileUploadGithubIds: '123' });
  try {
    app.db.prepare('UPDATE users SET login=? WHERE id=?').run('Dr-hydra', 'other');
    assert.equal((await app.call('api/session')).data.canUploadFiles, true);
    assert.equal((await app.call('api/session', { who: app.other })).data.canUploadFiles, false);
    assert.equal((await app.call('api/uploads?kind=file', { method: 'POST', who: app.other, raw: Buffer.from('file'), headers: uploadHeaders('mod.zip') })).status, 403);
    const first = await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('old-file'), headers: uploadHeaders('模型.zip') });
    assert.equal(first.status, 201);
    const media = `media/${first.data.id}`;
    assert.equal((await app.call(media, { anonymous: true })).status, 404);
    assert.equal((await app.call('api/resources', { method: 'POST', who: app.other, body: { ...minimum, file_id: first.data.id } })).status, 403);
    const created = await app.call('api/resources', { method: 'POST', body: { ...minimum, url: '', file_id: first.data.id } });
    assert.equal(created.status, 201); assert.equal(created.data.latest.file.filename, '模型.zip');
    const downloaded = await app.call(media, { anonymous: true });
    assert.equal(downloaded.data, 'old-file'); assert.match(downloaded.headers.get('content-disposition'), /attachment/);
    const range = await app.call(media, { anonymous: true, headers: { Range: 'bytes=0-2' } });
    assert.equal(range.status, 206); assert.equal(range.data, 'old');
    assert.equal((await app.call(media, { headers: { Range: 'bytes=999-1000' } })).status, 416);
    assert.equal((await app.call(media, { method: 'HEAD', anonymous: true })).headers.get('content-length'), '8');
    assert.equal((await app.call(`api/uploads/${first.data.id}`, { method: 'DELETE' })).status, 409);
    const second = await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('new-file'), headers: uploadHeaders('new.zip') });
    const release = await app.call(`api/resources/${created.data.id}/releases`, { method: 'POST', body: { file_id: second.data.id } });
    assert.equal(release.data.releases.length, 2); assert.equal(release.data.releases[1].file.id, first.data.id);
    await app.call(`api/resources/${created.data.id}`, { method: 'DELETE' });
    assert.equal((await app.call(media, { anonymous: true })).status, 404);
  } finally { await app.close(); }
});

test('history deletion records each drive withdrawal and purges the hosted file only on its last reference', async () => {
  const app = await fixture({ fileUploadGithubIds: '123' });
  try {
    const file = (await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('old'), headers: uploadHeaders('old.zip') })).data;
    const create = async () => (await app.call('api/resources', { method: 'POST', body: { ...minimum, file_id: file.id } })).data;
    const one = await create(), two = await create();
    const remove = work => app.call(`api/resources/${work.id}/releases/${work.latest.id}`, { method: 'DELETE' });
    const publish = (work, body) => app.call(`api/resources/${work.id}/releases`, { method: 'POST', body });
    const sameFile = (await publish(one, { file_id: file.id })).data;
    assert.equal((await remove(one)).status, 200);
    assert.equal((await app.call(`media/${file.id}`, { anonymous: true })).data, 'old');
    await publish(one, minimum);
    assert.equal((await remove(sameFile)).status, 200);
    assert.equal((await app.call(`media/${file.id}`, { anonymous: true })).data, 'old');
    await publish(two, minimum);
    const diskFile = path.join(app.uploadDirectory, file.id);
    await access(diskFile);
    assert.equal((await remove(two)).status, 200);
    assert.equal((await app.call(`media/${file.id}`)).status, 404);
    await assert.rejects(access(diskFile), { code: 'ENOENT' });
    assert.equal(app.db.prepare('SELECT id FROM uploads WHERE id=?').get(file.id), undefined);
    assert.equal((await app.call(`api/resources/${one.id}`, { method: 'DELETE' })).status, 200);
    const rows = app.db.prepare('SELECT * FROM deleted_release_files ORDER BY rowid').all();
    assert.deepEqual(rows.map(row => [row.resource_id, row.number, row.file_id]), [
      [one.id, 1, file.id], [one.id, 2, file.id], [two.id, 1, file.id],
    ]);
  } finally { await app.close(); }
});

test('resumable file uploads acknowledge offsets, reject mismatched offsets, and finalize once complete', async () => {
  const app = await fixture({ fileUploadGithubIds: '123' });
  try {
    const bytes = Buffer.from('resumable-mod-package');
    const started = await app.call('api/uploads/sessions', { method: 'POST', body: { filename: '100%续传%20.zip', size: bytes.length } });
    assert.equal(started.status, 201); assert.equal(started.data.offset, 0);
    const id = started.data.id;
    assert.equal((await app.call(`api/uploads/sessions/${id}`, { who: app.other })).status, 404);
    const first = await app.call(`api/uploads/sessions/${id}`, { method: 'PATCH', raw: bytes.subarray(0, 7), headers: { 'Upload-Offset': '0', 'Content-Type': 'application/offset+octet-stream' } });
    assert.equal(first.status, 200); assert.equal(first.data.offset, 7);
    const originlessRead = await app.call(`api/uploads/sessions/${id}`, { origin: null });
    assert.equal(originlessRead.status, 200); assert.equal(originlessRead.data.offset, 7);
    assert.equal((await app.call(`api/uploads/sessions/${id}`, { method: 'PATCH', raw: bytes.subarray(0, 7), headers: { 'Upload-Offset': '0', 'Content-Type': 'application/offset+octet-stream' } })).status, 409);
    const resumed = await app.call(`api/uploads/sessions/${id}`, { method: 'PATCH', raw: bytes.subarray(7), headers: { 'Upload-Offset': '7', 'Content-Type': 'application/offset+octet-stream' } });
    assert.equal(resumed.status, 200); assert.equal(resumed.data.offset, bytes.length);
    const complete = await app.call(`api/uploads/sessions/${id}/complete`, { method: 'POST' });
    assert.equal(complete.status, 201); assert.equal(complete.data.filename, '100%续传%20.zip');
    const recovered = await app.call(`api/uploads/sessions/${id}`);
    assert.deepEqual(recovered.data.completed, complete.data);
    assert.equal((await app.call(`api/uploads/sessions/${id}`, { who: app.other })).status, 404);
    assert.equal((await app.call(`media/${id}`)).data, bytes.toString());
    assert.equal((await app.call(`api/uploads/sessions/${id}/complete`, { method: 'POST' })).status, 404);
  } finally { await app.close(); }
});

test('download totals count only completed hosted file responses and drive the catalog sort', async () => {
  const app = await fixture({ fileUploadGithubIds: '123' });
  try {
    const hosted = await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('hosted payload'), headers: uploadHeaders('hosted.zip') });
    const hostedWork = await app.call('api/resources', { method: 'POST', body: { ...minimum, name: 'Hosted', url: '', file_id: hosted.data.id } });
    const externalWork = await app.call('api/resources', { method: 'POST', body: { ...minimum, name: 'External', url: 'https://example.com/mod.zip' } });
    assert.equal(hostedWork.status, 201); assert.equal(externalWork.status, 201);
    assert.equal((await app.call(`media/${hosted.data.id}`, { method: 'HEAD', anonymous: true })).status, 200);
    assert.equal((await app.call(`media/${hosted.data.id}`, { headers: { Range: 'bytes=0-2' }, anonymous: true })).status, 206);
    let listing = await app.call('api/resources?sort=downloads', { anonymous: true });
    assert.equal(listing.data.items.find(item => item.id === hostedWork.data.id).downloads, 0);
    assert.equal((await app.call(`media/${hosted.data.id}`, { anonymous: true })).data, 'hosted payload');
    listing = await app.call('api/resources?sort=downloads', { anonymous: true });
    assert.equal(listing.data.items[0].id, hostedWork.data.id);
    assert.equal(listing.data.items[0].downloads, 1);
    assert.equal(listing.data.items.find(item => item.id === externalWork.data.id).downloads, 0);
  } finally { await app.close(); }
});

test('image uploads enforce contents, ownership and six-image gallery limit', async () => {
  const app = await fixture();
  try {
    assert.equal((await app.call('api/uploads?kind=image', { method: 'POST', anonymous: true, raw: png, headers: uploadHeaders('a.png') })).status, 401);
    assert.equal((await app.call('api/uploads?kind=image', { method: 'POST', raw: Buffer.from('<svg onload="alert(1)"></svg>'), headers: uploadHeaders('fake.png') })).status, 415);
    const ids = [];
    for (let index = 0; index < 7; index++) { const uploaded = await app.call('api/uploads?kind=image', { method: 'POST', raw: png, headers: uploadHeaders(`${index}.png`) }); assert.equal(uploaded.status, 201); ids.push(uploaded.data.id); }
    assert.equal((await app.call('api/resources', { method: 'POST', body: { ...minimum, image_ids: ids } })).status, 400);
    assert.equal((await app.call('api/resources', { method: 'POST', who: app.other, body: { ...minimum, image_ids: [ids[0]] } })).status, 403);
    const created = await app.call('api/resources', { method: 'POST', body: { ...minimum, image_ids: ids.slice(0, 6) } });
    assert.equal(created.data.images.length, 6); assert.match(created.data.cover, new RegExp(ids[0]));
    assert.equal((await app.call(`media/${ids[0]}`, { anonymous: true })).status, 200);
    const thumbPath = 'media/' + ids[0] + '?thumb';
    assert.equal(created.data.thumbnail, '/endfield/' + thumbPath);
    const thumb = await app.call(thumbPath, { anonymous: true });
    assert.equal(thumb.status, 200);
    assert.equal(thumb.headers.get('content-type'), 'image/webp');
    assert.ok(Number(thumb.headers.get('content-length')) < png.length);
    assert.equal((await app.call(thumbPath, { headers: { 'If-None-Match': thumb.headers.get('etag') } })).status, 304);
    assert.equal((await app.call('media/' + ids[6] + '?thumb', { anonymous: true })).status, 404);
    assert.equal((await app.call(`media/${ids[6]}`, { anonymous: true })).status, 404);
    const edited = await app.call(`api/resources/${created.data.id}`, { method: 'PUT', body: { ...minimum, image_ids: [ids[1]] } });
    assert.equal(edited.data.images.length, 1); assert.match(edited.data.cover, new RegExp(ids[1]));
    assert.equal((await app.call(`api/uploads/${ids[6]}`, { method: 'DELETE' })).status, 200);
    assert.equal((await app.call(`api/uploads/${ids[1]}`, { method: 'DELETE', who: app.other })).status, 403);
  } finally { await app.close(); }
});

test('known lengths, resumable holds and interleaved transfers share the same budgets', async () => {
  const app = await fixture({ fileUploadGithubIds: '123' });
  try {
    const seed = app.db.prepare("INSERT INTO uploads VALUES (?,?,?,?,'application/octet-stream',?,0)");
    seed.run('account', 'author', 'image', 'a.png', storageQuotas.accountImageBytes - png.length);
    seed.run('site', 'other', 'file', 'b.zip', storageQuotas.siteBytes - storageQuotas.accountImageBytes - 8);
    const image = await app.call('api/uploads?kind=image', { method: 'POST', raw: png, headers: uploadHeaders('100%.png') });
    assert.equal(image.status, 201); assert.equal(image.data.filename, '100%.png');
    const store = createUploads({ db: app.db, directory: app.uploadDirectory, prefix: '/', canUploadFiles: () => true });
    const owner = { id: 'author' };
    const direct = (bytes, declared, done) => {
      async function* incoming() {
        await done;
        yield Buffer.from(bytes);
      }
      const req = Readable.from(incoming());
      req.headers = { 'x-upload-name': 'direct.zip', 'content-length': String(declared) };
      return store.receive(req, owner, 'file');
    };
    const first = Promise.withResolvers(), second = Promise.withResolvers();
    const pending = direct('12', 2, first.promise);
    await assert.rejects(store.beginFile(owner, 'too-large.zip', 7), { status: 507 });
    const session = await store.beginFile(owner, 'file.zip', 4);
    await assert.rejects(direct('123', 3), { status: 507 });
    const request = Readable.from((async function* () { await second.promise; yield Buffer.from('1234'); })());
    request.headers = { 'content-length': '4' };
    const patch = store.appendFileChunk(request, session.id, owner, 0);
    await assert.rejects(direct('1', 1), { status: 429 });
    second.resolve();
    await patch;
    // The second transfer finished first. The first still owns its slot.
    const third = Promise.withResolvers(), another = direct('3', 1, third.promise);
    await assert.rejects(direct('4', 1), { status: 429 });
    first.resolve(); third.resolve();
    await Promise.all([pending, another]);
    await assert.rejects(direct('too-long', 1), { status: 400 });
    assert.equal((await direct('4', 1)).size, 1);
    assert.equal((await store.finishFile(session.id, owner)).size, 4);
    await assert.rejects(direct('5', 1), { status: 507 });
  } finally { await app.close(); }
});

test('invalid filenames and failed SQLite registration leave no partial files or reserved quota', async () => {
  const app = await fixture({ fileUploadGithubIds: '123' });
  try {
    const start = filename => app.call('api/uploads/sessions', { method: 'POST', body: { filename, size: 1 } });
    assert.equal((await start('   ')).status, 400);
    assert.equal((await start(null)).status, 400);
    const store = createUploads({ db: app.db, directory: app.uploadDirectory, prefix: '/', canUploadFiles: () => true });
    app.db.exec("CREATE TRIGGER deny BEFORE INSERT ON upload_sessions BEGIN SELECT RAISE(FAIL,'fixture failure'); END");
    await assert.rejects(store.beginFile({ id: 'author' }, '100%.zip', 1), /fixture failure/);
    assert.deepEqual(await readdir(app.uploadDirectory), []);
    app.db.exec('DROP TRIGGER deny');
    assert.equal((await start('100%.zip')).status, 201);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM upload_sessions').get().n, 1);
  } finally { await app.close(); }
});

test('upload bounds reject oversized declared and chunked bodies without retaining files', async () => {
  const app = await fixture({ fileUploadGithubIds: '123', uploadLimits: { imageBytes: 32, fileBytes: 8, imagesPerWork: 6 } });
  try {
    assert.equal((await app.call('api/uploads?kind=image', { method: 'POST', raw: png, headers: uploadHeaders('a.png') })).status, 413);
    assert.equal((await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('123456789'), headers: uploadHeaders('a.zip') })).status, 413);
    assert.equal((await app.call('api/uploads?kind=file', { method: 'POST', raw: Readable.from([Buffer.from('1234'), Buffer.from('56789')]), headers: uploadHeaders('a.zip') })).status, 413);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM uploads').get().n, 0);
    assert.equal((await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.alloc(0), headers: uploadHeaders('empty.zip') })).status, 400);
  } finally { await app.close(); }
});
test('email codes create a session and can only be used once', async () => {
  const sent = [];
  const app = await fixture({ smtpFrom: 'no-reply@example.com', sendEmail: async message => { sent.push(message); } });
  try {
    const status = await app.call('api/session', { anonymous: true });
    assert.equal(status.data.emailEnabled, true);
    const requested = await app.call('auth/email/request', { method: 'POST', body: { email: 'Author@example.com' }, anonymous: true });
    assert.equal(requested.status, 202); assert.equal(sent.length, 1); assert.match(sent[0].to, /^author@example\.com$/);
    assert.match(sent[0].text, /\b\d{6}\b/);
    const code = sent[0].text.match(/\b(\d{6})\b/)[1];
    const emailCookie = requested.headers.getSetCookie().find(value => value.startsWith('be_email=')).split(';')[0];
    const verified = await app.call('auth/email/verify', { method: 'POST', body: { code }, anonymous: true, headers: { Cookie: emailCookie } });
    assert.equal(verified.status, 200);
    const sessionCookie = verified.headers.getSetCookie().find(value => value.startsWith('be_session=')).split(';')[0];
    const session = await app.call('api/session', { anonymous: true, headers: { Cookie: sessionCookie } });
    assert.match(session.data.user.login, /^creator-[a-f0-9]{8}$/);
    assert.equal(app.db.prepare('SELECT email FROM users WHERE id=?').get(session.data.user.id).email, 'author@example.com');
    const reused = await app.call('auth/email/verify', { method: 'POST', body: { code }, anonymous: true, headers: { Cookie: emailCookie } });
    assert.equal(reused.status, 400);
  } finally { await app.close(); }
});
test('pagination is bounded and private source files are not served', async () => {
  const app = await fixture();
  try {
    for (let n = 0; n < 25; n++) assert.equal((await app.call('api/resources', { method: 'POST', body: { ...minimum, name: `作品 ${n}` } })).status, 201);
    const page = await app.call('api/resources?page=2', { anonymous: true });
    assert.equal(page.data.items.length, 1); assert.equal(page.data.pages, 2);
    for (const route of ['.env', 'server/server.mjs', '%2e%2e/server/server.mjs']) assert.equal((await app.call(route, { anonymous: true })).status, 404);
  } finally { await app.close(); }
});
test('administrators can delete any work and purge its hosted files immediately', async () => {
  const app = await fixture({ fileUploadGithubIds: '123', adminGithubIds: '456' });
  try {
    const image = (await app.call('api/uploads?kind=image', { method: 'POST', raw: png, headers: uploadHeaders('gallery.png') })).data;
    const file = (await app.call('api/uploads?kind=file', { method: 'POST', raw: Buffer.from('mod-binary'), headers: uploadHeaders('mod.zip') })).data;
    const created = (await app.call('api/resources', { method: 'POST', body: { ...minimum, url: '', file_id: file.id, image_ids: [image.id] } })).data;
    await app.call(`api/resources/${created.id}/comments`, { method: 'POST', body: { body: 'to be removed' } });
    await app.call(`api/resources/${created.id}/likes`, { method: 'PUT' });
    const detail = (await app.call(`api/resources/${created.id}`, { who: app.other })).data;
    assert.equal(detail.canBanAuthor, true);
    assert.equal(detail.authorBanned, false);
    const deleted = await app.call(`api/resources/${created.id}`, { method: 'DELETE', who: app.other });
    assert.equal(deleted.status, 200);
    assert.equal((await app.call(`api/resources/${created.id}`)).status, 404);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM releases').get().n, 0);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM comments').get().n, 0);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM likes').get().n, 0);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM uploads').get().n, 0);
    assert.equal((await app.call(`media/${image.id}`, { anonymous: true })).status, 404);
    assert.equal((await app.call(`media/${file.id}`, { anonymous: true })).status, 404);
  } finally { await app.close(); }
});

test('administrators can ban and unban users, revoking sessions and blocking re-login', async () => {
  const sent = [];
  const app = await fixture({
    adminGithubIds: '456',
    githubId: 'test-client',
    githubSecret: 'test-secret',
    smtpFrom: 'no-reply@example.com',
    sendEmail: async message => { sent.push(message); },
    oauthFetch: async url => url.includes('access_token')
      ? Response.json({ access_token: 'tok' })
      : Response.json({ id: 123, login: 'creator', avatar_url: '' }),
  });
  try {
    app.db.prepare('UPDATE users SET email=? WHERE id=?').run('creator@example.com', 'author');
    const created = (await app.call('api/resources', { method: 'POST', body: minimum })).data;
    await app.call(`api/resources/${created.id}/comments`, { method: 'POST', body: { body: 'bad comment' } });
    assert.equal((await app.call('api/admin/users')).status, 403);
    assert.equal((await app.call('api/users/other/ban', { method: 'PUT', body: { banned: true } })).status, 403);
    assert.equal((await app.call('api/users/other/ban', { method: 'PUT', who: app.other, body: { banned: true } })).status, 403);

    const banned = await app.call('api/users/author/ban', {
      method: 'PUT',
      who: app.other,
      body: { banned: true, reason: '恶意刷屏', hideWorks: true, deleteComments: true },
    });
    assert.equal(banned.status, 200);
    assert.equal(banned.data.banned, true);
    assert.equal(banned.data.ban_reason, '恶意刷屏');

    assert.equal((await app.call('api/session')).data.user, null);
    assert.equal((await app.call('api/resources', { method: 'POST', body: minimum })).status, 401);
    assert.equal((await app.call('api/resources', { anonymous: true })).data.total, 0);
    assert.equal(app.db.prepare('SELECT COUNT(*) AS n FROM comments').get().n, 0);
    const workRow = app.db.prepare('SELECT admin_hidden,hide_reason FROM resources WHERE id=?').get(created.id);
    assert.equal(workRow.admin_hidden, 1);
    assert.equal(workRow.hide_reason, '恶意刷屏');

    const emailBlocked = await app.call('auth/email/request', { method: 'POST', body: { email: 'creator@example.com' }, anonymous: true });
    assert.equal(emailBlocked.status, 403);
    assert.equal(sent.length, 0);

    const begin = await app.call('auth/github', { anonymous: true });
    const state = new URL(begin.headers.get('location')).searchParams.get('state');
    const cookie = begin.headers.get('set-cookie').split(';')[0];
    const oauthBlocked = await app.call(`auth/github/callback?code=ok&state=${state}`, { anonymous: true, headers: { Cookie: cookie } });
    assert.equal(oauthBlocked.headers.get('location'), '/endfield/#/publish?login=banned');

    const list = await app.call('api/admin/users?banned=1', { who: app.other });
    assert.equal(list.status, 200);
    assert.equal(list.data.bannedTotal, 1);
    assert.equal(list.data.items[0].id, 'author');
    assert.equal('email' in list.data.items[0], false);

    const unbanned = await app.call('api/users/author/ban', { method: 'PUT', who: app.other, body: { banned: false } });
    assert.equal(unbanned.status, 200);
    assert.equal(unbanned.data.banned, false);
    assert.equal(app.db.prepare('SELECT admin_hidden FROM resources WHERE id=?').get(created.id).admin_hidden, 1);

    const emailAllowed = await app.call('auth/email/request', { method: 'POST', body: { email: 'creator@example.com' }, anonymous: true });
    assert.equal(emailAllowed.status, 202);
  } finally { await app.close(); }
});
