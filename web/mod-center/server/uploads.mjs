import { mkdir, open, unlink, stat, rename } from 'node:fs/promises';
import { createReadStream } from 'node:fs';
import { randomUUID } from 'node:crypto';
import path from 'node:path';
import sharp from 'sharp';

// Keep thumbnail generation bounded on a cold cache, even for large PNGs.
sharp.cache({ memory: 24 });
sharp.concurrency(1);

export const uploadLimits = { imageBytes: 10 * 1024 ** 2, fileBytes: 500 * 1024 ** 2, imagesPerWork: 6 };
// Storage quotas for the whole site and for one account's images. Kept next to
// the per-file limits so raising a limit cannot silently outgrow the ceilings.
export const storageQuotas = {
  siteBytes: 25 * 1024 ** 3,
  accountImageBytes: 1 * 1024 ** 3,
  // Per-account cap for work files. null = not enforced. Each full work is
  // 6 images + 1 file, so 30 leaves room for about four unpublished drafts.
  accountFileBytes: null,
};
// Unpublished uploads one account may hold before it must publish or delete.
export const pendingUploadLimit = 30;
// Concurrent transfers. Uploads are streamed straight to disk, so a larger
// allowance costs disk bandwidth rather than heap; keep the per-account cap low
// enough that one client cannot occupy every slot.
export const uploadConcurrency = { global: 4, perAccount: 2 };
export const uploadChunkBytes = 4 * 1024 ** 2;
const megabytes = bytes => Math.round(bytes / 1024 ** 2);
const sizeMessage = (kind, limits) =>
  `${kind === 'image' ? '图片' : '作品文件'}不能超过 ${megabytes(kind === 'image' ? limits.imageBytes : limits.fileBytes)} MB。`;
const fail = (status, message) => { throw Object.assign(new Error(message), { status }); };
function imageMime(bytes) {
  if (bytes.length >= 24 && bytes.subarray(0, 8).equals(Buffer.from([137,80,78,71,13,10,26,10])) && bytes.toString('ascii', 12, 16) === 'IHDR') return 'image/png';
  if (bytes.length >= 4 && bytes[0] === 255 && bytes[1] === 216 && bytes[2] === 255) return 'image/jpeg';
  if (bytes.length >= 16 && bytes.toString('ascii', 0, 4) === 'RIFF' && bytes.toString('ascii', 8, 12) === 'WEBP' && ['VP8 ', 'VP8L', 'VP8X'].includes(bytes.toString('ascii', 12, 16))) return 'image/webp';
  fail(415, '仅支持 JPG、PNG 和 WebP 图片。');
}

export function createUploads({ db, directory, prefix, canUploadFiles, visibility, limits = uploadLimits }) {
  db.exec(`CREATE TABLE IF NOT EXISTS uploads (id TEXT PRIMARY KEY, owner_id TEXT NOT NULL REFERENCES users(id), kind TEXT NOT NULL, filename TEXT NOT NULL, mime TEXT NOT NULL, size INTEGER NOT NULL, created_at INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS upload_sessions (id TEXT PRIMARY KEY, owner_id TEXT NOT NULL REFERENCES users(id), filename TEXT NOT NULL, size INTEGER NOT NULL, offset INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL);
    CREATE TABLE IF NOT EXISTS resource_download_counts (resource_id TEXT PRIMARY KEY REFERENCES resources(id) ON DELETE CASCADE, downloads INTEGER NOT NULL DEFAULT 0);
    CREATE TABLE IF NOT EXISTS resource_images (resource_id TEXT NOT NULL REFERENCES resources(id) ON DELETE CASCADE, upload_id TEXT NOT NULL REFERENCES uploads(id), position INTEGER NOT NULL, PRIMARY KEY(resource_id,upload_id));
    CREATE INDEX IF NOT EXISTS upload_owner ON uploads(owner_id,created_at);`);
  const filenameOf = id => path.join(directory, id);
  const sessionFilenameOf = id => path.join(directory, `${id}.part`);
  const sessionsBusy = new Set();
  const thumbnailFile = id => path.join(directory, '.thumbs', id + '.webp');
  const running = new Map();
  let queue = Promise.resolve();
  async function thumbnail(id) {
    const file = thumbnailFile(id);
    if (await stat(file).catch(() => null)) return file;
    if (!running.has(id)) {
      const task = queue.then(async () => {
        await mkdir(path.dirname(file), { recursive: true });
        const temp = file + '.tmp';
        try {
          await sharp(filenameOf(id), { limitInputPixels: 64 * 1024 ** 2 })
            .rotate().resize(640, 400, { fit: 'inside', withoutEnlargement: true })
            .webp({ quality: 78 }).toFile(temp);
          await rename(temp, file);
          return file;
        } finally {
          await unlink(temp).catch(() => {});
        }
      }).finally(() => running.delete(id));
      running.set(id, task);
      queue = task.catch(() => {});
    }
    return running.get(id);
  }
  async function purgeFiles(id) {
    await unlink(filenameOf(id)).catch(() => {});
    await running.get(id)?.catch(() => {});
    await unlink(thumbnailFile(id)).catch(() => {});
  }
  // Site-root-relative so the same payload works behind every entry point
  // (IP:port and the Cloudflare domain); the browser resolves it per origin.
  const view = row => ({ id: row.id, filename: row.filename, size: row.size, url: `${prefix}media/${row.id}`, ...(row.kind === "image" ? { thumbnail: `${prefix}media/${row.id}?thumb` } : {}) });
  const referenced = id => Boolean(db.prepare('SELECT 1 FROM resource_images WHERE upload_id=? UNION ALL SELECT 1 FROM releases WHERE file_id=? LIMIT 1').get(id, id));
  const getOwned = (id, user, kind) => {
    const row = db.prepare('SELECT * FROM uploads WHERE id=?').get(id);
    if (!row || row.owner_id !== user.id || row.kind !== kind) fail(403, '上传文件不存在或不属于当前账号。');
    return row;
  };
  // Active requests share one concurrency pool. A session holds its full
  // declared size in SQLite; each PATCH only occupies a transfer slot.
  const transfers = new Set();
  function checkBudget(owner, kind, bytes, adding) {
    let reserved = 0, accountReserved = 0, pending = 0;
    for (const active of transfers) {
      reserved += active.bytes;
      if (active.owner !== owner) continue;
      if (active.kind === kind) accountReserved += active.bytes;
      if (active.bytes) pending++;
    }
    const stored = db.prepare('SELECT COALESCE(SUM(size),0) AS total FROM uploads').get().total;
    const sessions = db.prepare('SELECT COALESCE(SUM(size),0) AS total FROM upload_sessions').get().total;
    if (stored + sessions + reserved + bytes > storageQuotas.siteBytes)
      fail(507, '存储空间不足，请稍后重试。');
    const limit = kind === 'image' ? storageQuotas.accountImageBytes : storageQuotas.accountFileBytes;
    if (limit !== null) {
      const used = db.prepare('SELECT COALESCE(SUM(size),0) AS total FROM uploads WHERE owner_id=? AND kind=?').get(owner, kind).total;
      const held = kind === 'file' ? db.prepare('SELECT COALESCE(SUM(size),0) AS total FROM upload_sessions WHERE owner_id=?').get(owner).total : 0;
      if (used + held + accountReserved + bytes > limit)
        fail(413, kind === 'image' ? '账号图片存储额度已用完。' : '账号作品文件存储额度已用完。');
    }
    if (adding) {
      pending += db.prepare('SELECT COUNT(*) AS n FROM uploads u WHERE owner_id=? AND NOT EXISTS(SELECT 1 FROM resource_images WHERE upload_id=u.id) AND NOT EXISTS(SELECT 1 FROM releases WHERE file_id=u.id)').get(owner).n
        + db.prepare('SELECT COUNT(*) AS n FROM upload_sessions WHERE owner_id=?').get(owner).n;
      if (pending >= pendingUploadLimit) fail(429, '未发布的上传文件过多，请先发布作品或删除文件。');
    }
  }
  function reserve(owner, kind, bytes = 0) {
    if (transfers.size >= uploadConcurrency.global ||
        [...transfers].filter(t => t.owner === owner).length >= uploadConcurrency.perAccount)
      fail(429, '操作太频繁，请稍后再试。');
    if (bytes) checkBudget(owner, kind, bytes, true);
    const transfer = { owner, kind, bytes };
    transfers.add(transfer);
    return () => transfers.delete(transfer);
  }
  function checkedFilename(value) {
    if (typeof value !== 'string' || !value.isWellFormed()) fail(400, '文件名格式不正确。');
    const filename = Array.from(value.replace(/[\\/\u0000-\u001f\u007f]/g, '_').trim()).slice(0, 180).join('');
    if (!filename) fail(400, '文件名不能为空。');
    return filename;
  }
  async function receive(req, user, kind) {
    if (!['image', 'file'].includes(kind)) fail(400, '上传类型不正确。');
    if (kind === 'file' && !canUploadFiles(user)) fail(403, '当前账号没有作品文件上传权限。');
    const maximum = kind === 'image' ? limits.imageBytes : limits.fileBytes;
    const declared = req.headers['content-length'] === undefined ? null : Number(req.headers['content-length']);
    if (declared !== null && (!Number.isSafeInteger(declared) || declared < 1)) fail(400, '上传文件为空或长度不正确。');
    if (declared > maximum) fail(413, sizeMessage(kind, limits));
    let decoded;
    try { decoded = decodeURIComponent(req.headers['x-upload-name'] || ''); } catch { fail(400, '文件名格式不正确。'); }
    const filename = checkedFilename(decoded);
    const id = randomUUID(), destination = filenameOf(id);
    const release = reserve(user.id, kind, declared ?? maximum);
    let created = false;
    let handle, size = 0, first = Buffer.alloc(0), mime = 'application/octet-stream';
    try {
      await mkdir(directory, { recursive: true, mode: 0o700 });
      handle = await open(destination, 'wx', 0o600);
      created = true;
      for await (const chunk of req.iterator({ destroyOnReturn: false })) {
        size += chunk.length;
        if (size > maximum) fail(413, sizeMessage(kind, limits));
        if (declared !== null && size > declared) fail(400, '上传长度与声明不符。');
        if (first.length < 32) first = Buffer.concat([first, chunk.subarray(0, 32 - first.length)]);
        let offset = 0;
        while (offset < chunk.length) offset += (await handle.write(chunk, offset)).bytesWritten;
      }
      if (!size || (declared !== null && size !== declared)) fail(400, '上传文件为空或传输未完成。');
      if (kind === 'image') mime = imageMime(first);
      await handle.close(); handle = null;
      db.prepare('INSERT INTO uploads VALUES (?,?,?,?,?,?,?)').run(id, user.id, kind, filename, mime, size, Date.now());
      return view(db.prepare('SELECT * FROM uploads WHERE id=?').get(id));
    } catch (error) {
      await handle?.close().catch(() => {});
      if (created) await unlink(destination).catch(() => {});
      throw error;
    } finally {
      release();
    }
  }
  function progress(id, user) {
    const session = db.prepare('SELECT * FROM upload_sessions WHERE id=? AND owner_id=?').get(id, user.id);
    if (session) return { id, offset: session.offset, size: session.size, chunkSize: uploadChunkBytes };
    // The response to /complete can be lost after commit. An authenticated
    // read confirms that exact result without replaying the write.
    const stored = db.prepare("SELECT * FROM uploads WHERE id=? AND owner_id=? AND kind='file'").get(id, user.id);
    if (!stored) fail(404, '上传会话不存在或已过期。');
    return { id, offset: stored.size, size: stored.size, completed: view(stored) };
  }
  function getSession(id, user) {
    if (!canUploadFiles(user)) fail(403, '当前账号没有作品文件上传权限。');
    const row = db.prepare('SELECT * FROM upload_sessions WHERE id=?').get(id);
    if (!row || row.owner_id !== user.id) fail(404, '上传会话不存在或已过期。');
    return row;
  }
  async function beginFile(user, filename, size) {
    if (!canUploadFiles(user)) fail(403, '当前账号没有作品文件上传权限。');
    if (!Number.isSafeInteger(size) || size < 1 || size > limits.fileBytes) fail(413, sizeMessage('file', limits));
    filename = checkedFilename(filename);
    const id = randomUUID();
    const release = reserve(user.id, 'file', size);
    let handle, created = false;
    try {
      await mkdir(directory, { recursive: true, mode: 0o700 });
      handle = await open(sessionFilenameOf(id), 'wx', 0o600);
      created = true;
      await handle.close();
      handle = null;
      db.prepare('INSERT INTO upload_sessions VALUES (?,?,?,?,?,?)').run(id, user.id, filename, size, 0, Date.now());
      return { id, offset: 0, size, chunkSize: uploadChunkBytes };
    } catch (error) {
      await handle?.close().catch(() => {});
      if (created) await unlink(sessionFilenameOf(id)).catch(() => {});
      throw error;
    } finally { release(); }
  }
  async function appendFileChunk(req, id, user, offset) {
    const session = getSession(id, user);
    if (sessionsBusy.has(id)) fail(409, '该分片正在接收，请稍后查询进度。');
    if (!Number.isSafeInteger(offset) || offset !== session.offset) fail(409, '上传位置已变化，请重新查询进度。');
    const declared = Number(req.headers['content-length']);
    if (!Number.isSafeInteger(declared) || declared < 1 || declared > uploadChunkBytes || offset + declared > session.size) fail(400, '分片大小或位置不正确。');
    const release = reserve(user.id, 'file');
    sessionsBusy.add(id);
    let handle;
    try {
      handle = await open(sessionFilenameOf(id), 'r+');
      let written = 0;
      for await (const chunk of req.iterator({ destroyOnReturn: false })) {
        if (written + chunk.length > declared) fail(400, '分片长度与声明不符。');
        let local = 0;
        while (local < chunk.length) local += (await handle.write(chunk, local, chunk.length - local, offset + written + local)).bytesWritten;
        written += chunk.length;
      }
      if (written !== declared) fail(400, '分片长度与声明不符。');
      const next = offset + written;
      db.prepare('UPDATE upload_sessions SET offset=? WHERE id=? AND offset=?').run(next, id, offset);
      return { id, offset: next, size: session.size };
    } catch (error) {
      await handle?.truncate(offset).catch(() => {});
      throw error;
    } finally { await handle?.close().catch(() => {}); sessionsBusy.delete(id); release(); }
  }
  async function finishFile(id, user) {
    const session = getSession(id, user);
    if (sessionsBusy.has(id)) fail(409, '上传会话正在处理，请稍后查询进度。');
    if (session.offset !== session.size) fail(409, '文件尚未全部上传。');
    checkBudget(user.id, 'file', 0, false);
    sessionsBusy.add(id);
    try {
      const info = await stat(sessionFilenameOf(id)).catch(() => null);
      if (!info || info.size !== session.size) fail(400, '上传文件不完整，请继续上传后重试。');
      await rename(sessionFilenameOf(id), filenameOf(id));
      try {
        db.exec('BEGIN IMMEDIATE');
        db.prepare('INSERT INTO uploads VALUES (?,?,?,?,?,?,?)').run(id, user.id, 'file', session.filename, 'application/octet-stream', session.size, Date.now());
        db.prepare('DELETE FROM upload_sessions WHERE id=?').run(id);
        db.exec('COMMIT');
      } catch (error) {
        if (db.isTransaction) db.exec('ROLLBACK');
        await rename(filenameOf(id), sessionFilenameOf(id)).catch(() => {});
        throw error;
      }
      return view(db.prepare('SELECT * FROM uploads WHERE id=?').get(id));
    } finally { sessionsBusy.delete(id); }
  }
  async function serve(req, res, id, user, thumb = false) {
    const row = db.prepare('SELECT * FROM uploads WHERE id=?').get(id);
    if (!row || (!referenced(id) && row.owner_id !== user?.id)) fail(404, '文件不存在或已被删除。');
    const resources = db.prepare('SELECT r.* FROM resources r JOIN resource_images i ON i.resource_id=r.id WHERE i.upload_id=? UNION SELECT r.* FROM resources r JOIN releases v ON v.resource_id=r.id WHERE v.file_id=?').all(id, id);
    if (resources.length && !resources.some(resource => visibility.canRead(resource, user))) visibility.requireReadable(resources.find(resource => resource.admin_hidden) || resources[0], user);
    if (thumb && row.kind !== 'image') fail(404, '文件不存在或已被删除。');
    // Authorization always precedes cache hits and revalidation.
    const file = thumb ? await thumbnail(id).catch(() => null) : filenameOf(row.id);
    if (!file) fail(404, '缩略图暂不可用。');
    const info = await stat(file).catch(() => null);
    if (!info) fail(404, '文件不存在或已被删除。');
    const headers = { 'Content-Type': thumb ? 'image/webp' : row.mime, 'Content-Length': info.size, 'Accept-Ranges': 'bytes', 'Cache-Control': 'private,no-cache', 'Content-Disposition': `${row.kind === 'image' ? 'inline' : 'attachment'}; filename="download"; filename*=UTF-8''${encodeURIComponent(row.filename)}` };
    if (thumb) {
      headers.ETag = '"' + id + '-640-v1"';
      headers['Content-Disposition'] = 'inline';
      if (req.headers['if-none-match'] === headers.ETag) {
        res.writeHead(304, { ETag: headers.ETag, 'Cache-Control': headers['Cache-Control'] });
        return res.end();
      }
    }
    if (row.kind === 'file') headers['Content-Security-Policy'] = "default-src 'none'; sandbox";
    let start = 0, end = info.size - 1, status = 200;
    if (req.headers.range) {
      const range = /^bytes=(\d*)-(\d*)$/.exec(req.headers.range);
      if (!range || (!range[1] && !range[2])) { res.writeHead(416, { 'Content-Range': `bytes */${info.size}` }); return res.end(); }
      start = range[1] ? Number(range[1]) : Math.max(0, info.size - Number(range[2]));
      end = range[1] && range[2] ? Math.min(Number(range[2]), end) : end;
      if (start > end || start >= info.size) { res.writeHead(416, { 'Content-Range': `bytes */${info.size}` }); return res.end(); }
      status = 206; headers['Content-Length'] = end - start + 1; headers['Content-Range'] = `bytes ${start}-${end}/${info.size}`;
    }
    res.writeHead(status, headers);
    if (req.method === 'HEAD') return res.end();
    const stream = createReadStream(file, { start, end });
    const countDownload = row.kind === 'file' && !req.headers.range && start === 0 && end === info.size - 1;
    if (countDownload) res.once('finish', () => {
      const resourceIds = db.prepare('SELECT DISTINCT resource_id FROM releases WHERE file_id=?').all(id);
      const increment = db.prepare('INSERT INTO resource_download_counts(resource_id,downloads) VALUES (?,1) ON CONFLICT(resource_id) DO UPDATE SET downloads=downloads+1');
      for (const resource of resourceIds) increment.run(resource.resource_id);
    });
    stream.on('error', () => res.destroy()); res.on('close', () => stream.destroy()); stream.pipe(res);
  }
  async function remove(id, user) {
    const row = db.prepare('SELECT * FROM uploads WHERE id=?').get(id);
    if (!row || row.owner_id !== user.id) fail(403, '上传文件不存在或不属于当前账号。');
    if (referenced(id)) fail(409, '文件仍被作品或历史版本使用。');
    db.prepare('DELETE FROM uploads WHERE id=?').run(id);
    await purgeFiles(id);
  }
  async function cleanup() {
    const expiredSessions = db.prepare('SELECT id FROM upload_sessions WHERE created_at<?').all(Date.now() - 86400000);
    for (const row of expiredSessions) if (!sessionsBusy.has(row.id)) {
      db.prepare('DELETE FROM upload_sessions WHERE id=?').run(row.id);
      await unlink(sessionFilenameOf(row.id)).catch(() => {});
    }
    const rows = db.prepare('SELECT id FROM uploads u WHERE created_at<? AND NOT EXISTS(SELECT 1 FROM resource_images WHERE upload_id=u.id) AND NOT EXISTS(SELECT 1 FROM releases WHERE file_id=u.id)').all(Date.now() - 86400000);
    for (const row of rows) { if (!referenced(row.id)) { db.prepare('DELETE FROM uploads WHERE id=?').run(row.id); await purgeFiles(row.id); } }
  }
  async function purgeUnused(uploadIds) {
    for (const id of new Set((uploadIds || []).filter(Boolean))) {
      if (!referenced(id)) { db.prepare('DELETE FROM uploads WHERE id=?').run(id); await purgeFiles(id); }
    }
  }
  return { receive, beginFile, progress, appendFileChunk, finishFile, serve, remove, cleanup, purgeUnused, view, getOwned, limits,
    downloadCount: id => db.prepare('SELECT downloads AS count FROM resource_download_counts WHERE resource_id=?').get(id)?.count ?? 0,
    gallery: id => db.prepare('SELECT u.* FROM resource_images i JOIN uploads u ON i.upload_id=u.id WHERE i.resource_id=? ORDER BY i.position').all(id).map(view),
    file: id => id ? view(db.prepare('SELECT * FROM uploads WHERE id=?').get(id)) : null,
    setGallery: (id, imageIds) => { db.prepare('DELETE FROM resource_images WHERE resource_id=?').run(id); imageIds.forEach((uploadId, index) => db.prepare('INSERT INTO resource_images VALUES (?,?,?)').run(id, uploadId, index)); },
  };
}
