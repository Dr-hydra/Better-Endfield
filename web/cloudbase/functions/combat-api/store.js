"use strict";

// Object storage as the whole database.
//
// There is no PostgreSQL here on purpose. In this environment the PG instance
// bills core-seconds from the moment anything wakes it, so a public leaderboard
// — where every visitor is a read — burns the monthly quota on idle time rather
// than on work. Object storage bills per request and per GB, and the objects
// the browser reads are served by the CDN in front of the bucket.
//
// Two shapes live in the bucket:
//
//   public   `<bucket>/…​.js`      JSONP the browser loads with a <script> tag
//   private  `<bucket>/<key>/….json`  gzip JSON only this function reads
//
// JSONP because the object URL sends no `access-control-allow-origin`, so a
// browser `fetch` is blocked, while a classic script load sends no `Origin` at
// all and goes through. The private half is behind an unguessable path segment;
// it holds owner hashes and rows that are not on any board.
//
// Reads happen server-side over plain HTTP against the bucket's public domain,
// which is what makes the missing CORS headers irrelevant here.

const zlib = require("node:zlib");
const BASE = String(process.env.COMBAT_STORAGE_BASE || "").replace(/\/$/, "");
const BUCKET = String(process.env.COMBAT_BUCKET || "combat");
/** Path segment guarding the private half; set from an env variable. */
const DATA_KEY = String(process.env.COMBAT_DATA_KEY || "data");

function createStore(app, base = BASE, request = fetch) {
  const publicPath = (key) => `${BUCKET}/${key}`;
  const privatePath = (key) => `${BUCKET}/${DATA_KEY}/${key}`;

  /**
   * `deleteFile` wants a fileID, not a path, and the SDK offers no way to build
   * one. `getUploadMetadata` returns the fileID for any path without uploading,
   * so one call on a cold container gives us the prefix for all of them.
   */
  let idPrefix = null;
  async function fileId(path) {
    if (idPrefix === null) {
      const probe = publicPath(".probe");
      const meta = await app.getUploadMetadata({ cloudPath: probe });
      const id = String(meta?.data?.fileId || "");
      if (!id.endsWith(probe)) throw new Error("无法解析存储 fileID 前缀");
      idPrefix = id.slice(0, id.length - probe.length);
    }
    return idPrefix + path;
  }

  /**
   * There is a CDN in front of the bucket, and it will happily serve a copy of
   * an object from seconds ago even though the object says `no-cache`. That is
   * fine for the browser and fatal here: this function read-modify-writes its own
   * state, and one stale read silently drops whatever the previous write added.
   * A unique query makes it a different cache key, so the read reaches the origin.
   */
  async function readPath(path, { fresh = false } = {}) {
    if (!base) throw new Error("未配置 COMBAT_STORAGE_BASE");
    const url = fresh ? `${base}/${path}?t=${Date.now()}-${Math.random().toString(36).slice(2)}` : `${base}/${path}`;
    let response = await request(url, { cache: "no-store" });
    if (response.status === 403) {
      // Some buckets mask missing paths as 403. Only a confirmed miss may
      // initialise a new document, never a permissions or transport error.
      const id = await fileId(path);
      const result = await app.getTempFileURL({
        fileList: [{ fileID: id, urlType: "COS_URL", maxAge: 60 }],
      });
      const file = result?.fileList?.[0];
      if (file?.fileID !== id) throw new Error("无法确认存储对象的读取权限");
      if (file.code === "STORAGE_FILE_NONEXIST") return null;
      if (file.code !== "SUCCESS" || !file.tempFileURL) throw new Error("存储读取被拒绝（403）");
      response = await request(file.tempFileURL, { cache: "no-store", redirect: "error" });
    }
    if (response.status === 404) return null;
    if (!response.ok) throw new Error(`存储读取失败（${response.status}）`);
    return Buffer.from(await response.arrayBuffer());
  }

  async function writePath(path, body) {
    const result = await app.uploadFile({ cloudPath: path, fileContent: body });
    if (!result?.fileID || result.code) throw new Error("存储写入未确认");
  }

  /** Private JSON, gzip on the wire and at rest. Missing objects read as null. */
  async function readPrivate(key) {
    const raw = await readPath(privatePath(key), { fresh: true });
    if (!raw) return null;
    // Accept old uncompressed JSON, never reinterpret a failed gzip stream.
    const bytes = raw[0] === 0x1f && raw[1] === 0x8b ? zlib.gunzipSync(raw) : raw;
    const document = JSON.parse(bytes.toString("utf8"));
    if (!document || typeof document !== "object" || Array.isArray(document))
      throw new Error("存储对象格式错误，已保留原数据");
    return document;
  }

  async function writePrivate(key, value) {
    await writePath(privatePath(key), zlib.gzipSync(Buffer.from(JSON.stringify(value), "utf8"), { level: 6 }));
  }

  /**
   * Public JSONP. The body is `__be("<key>", <json>)` — one global callback for
   * every object, keyed by what was asked for, so the client can have several
   * loads in flight without a callback-name scheme.
   *
   * The `.js` extension is what makes the bucket answer with a JavaScript
   * content type; an object served as `application/json` is dropped by Chrome's
   * opaque-response blocking before it ever executes.
   */
  async function writeScript(key, value) {
    const body = `__be(${JSON.stringify(key)},${JSON.stringify(value)});\n`;
    await writePath(publicPath(`${key}.js`), Buffer.from(body, "utf8"));
  }

  async function removeObjects(paths) {
    if (!paths.length) return;
    const fileList = await Promise.all(paths.map(fileId));
    const result = await app.deleteFile({ fileList });
    if (result?.code || !fileList.every((id) => result?.fileList?.some((item) =>
      item.fileID === id && (item.code === "SUCCESS" || item.code === "STORAGE_FILE_NONEXIST"))))
      throw new Error("删除未完成，可重试");
  }

  const removeScript = (key) => removeObjects([publicPath(`${key}.js`)]);
  const removePrivate = (key) => removeObjects([privatePath(key)]);

  /** Reads a published JSONP object back. The body is `__be("<key>",<json>);`. */
  async function readScript(key) {
    const raw = await readPath(publicPath(`${key}.js`), { fresh: true });
    if (!raw) return null;
    const text = raw.toString("utf8");
    const prefix = "__be(" + JSON.stringify(key) + ",";
    const body = text.trim();
    if (!body.startsWith(prefix) || !body.endsWith(");")) throw new Error("公开对象格式错误");
    const value = JSON.parse(body.slice(prefix.length, -2));
    if (!value || typeof value !== "object" || Array.isArray(value)) throw new Error("公开对象数据损坏");
    return value;
  }

  return {
    BUCKET, readPrivate, writePrivate, writeScript, readScript, removeScript,
    removePrivate, removeObjects, publicPath, privatePath,
  };
}

module.exports = { createStore };
