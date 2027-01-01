"use strict";

// HTTP云函数：排行榜与分享记录的**写入**接口。
//
// 读取不经过这里。榜单、单关卡榜、记录本体都是云存储里的 JSONP 对象，浏览器用
// <script> 直接从 CDN 拉——那条路上没有云函数、没有网关、也没有数据库。这个函数
// 只在有人上传、删除、改视频号或改上榜意愿时被调用，然后就地重算受影响的对象。
//
// 之所以这么排：本环境的 PostgreSQL 按核秒计费，且是被唤醒就开始算，不是按查询
// 的 CPU 算。公开榜单每个访客都是一次读，靠数据库撑读路径等于花钱买实例常驻。
// 对象存储按请求数和流量计费，读多少花多少。
//
// 上传的 payload 是 BEC1 紧凑快照（base64url），不是 JSON 记录。榜单字段全部从
// 快照头部解析而来，而不是信任 body 里的数字，这样榜单上的 DPS 与点开详情后看到
// 的一定是同一份数据。注意快照用 fflate 的裸 DEFLATE（无 zlib 包头）。

const crypto = require("node:crypto");
const zlib = require("node:zlib");

const { createStore } = require("./store");
const boards = require("./board");
const STAGE_MAP = require("./stage-map.json");

/** BEC snapshots are kilobytes; anything larger is not one of ours. */
const MAX_PAYLOAD_CHARS = 512 * 1024;
const BEC_MAGIC = 0x42454331;
/**
 * Only HEAD is read here, and every version so far encodes it identically —
 * v2 only added fields to BUFFDEF. So the range widens with the writer instead
 * of pinning one version and rejecting every snapshot a newer page produces.
 */
const MIN_BEC_VERSION = 1;
const MAX_BEC_VERSION = 2;
const LAYER_SQUAD = 1 << 1;

/** Shares per user. */
const MAX_SHARES = 20;
/** Grace period for a record that has fallen off every board. */
const GRACE_MS = 7 * 24 * 3600 * 1000;

const OTHER_CATEGORY = "dungeon_other";

function json(statusCode, body) {
  return {
    statusCode,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Access-Control-Allow-Origin": "*",
      "Access-Control-Allow-Headers": "Content-Type",
      "Access-Control-Allow-Methods": "GET,POST,PATCH,DELETE,OPTIONS",
      "Access-Control-Max-Age": "86400",
    },
    body: JSON.stringify(body),
  };
}

function requestBody(event) {
  if (!event.body) return {};
  const text = event.isBase64Encoded
    ? Buffer.from(event.body, "base64").toString("utf8")
    : event.body;
  try { return JSON.parse(text); } catch { throw new Error("请求体不是有效 JSON"); }
}

const pathOf = (event) => String(event.path || event.rawPath || "/").replace(/\/+$/, "") || "/";
const methodOf = (event) => String(event.httpMethod || event.method || "GET").toUpperCase();
const queryOf = (event) => event.queryStringParameters || event.queryString || {};
const sha256 = (value) => crypto.createHash("sha256").update(String(value)).digest("hex");
const shortId = () => crypto.randomBytes(9).toString("base64url");
const categoryOf = (dungeonId) => Object.hasOwn(STAGE_MAP, dungeonId) ? STAGE_MAP[dungeonId] : OTHER_CATEGORY;

function normalizeBvid(value) {
  const text = String(value || "").trim();
  return /^BV[0-9A-Za-z]{10}$/.test(text) ? text : "";
}

// ---------------------------------------------------------------------------
// BEC head

class Cursor {
  constructor(bytes) { this.bytes = bytes; this.offset = 0; }
  u8() {
    if (this.offset >= this.bytes.length) throw new Error("快照头部不完整");
    return this.bytes[this.offset++];
  }
  varint() {
    let result = 0;
    let shift = 1;
    for (;;) {
      const byte = this.u8();
      result += (byte & 0x7f) * shift;
      if (!(byte & 0x80)) return result;
      shift *= 128;
      if (shift > 2 ** 56) throw new Error("快照 varint 过长");
    }
  }
}

/**
 * Reads the mandatory HEAD layer. Everything a board sorts on lives here, so
 * the board can never disagree with the record it links to.
 */
function readHead(payload) {
  const raw = Buffer.from(payload, "base64url");
  const cursor = new Cursor(zlib.inflateRawSync(raw));
  if (cursor.varint() !== BEC_MAGIC) throw new Error("不是 BEC 快照");
  const version = cursor.u8();
  if (version < MIN_BEC_VERSION || version > MAX_BEC_VERSION) {
    throw new Error(`不支持的 BEC 版本 ${version}`);
  }
  const idSpaceVersion = cursor.varint();
  const layers = cursor.varint();
  const sessionId = cursor.varint() + cursor.varint() * 0x100000000;
  cursor.varint();                                   // startedUnixSeconds
  const durationSeconds = cursor.varint() / 100;
  const dungeonIndex = cursor.varint();
  cursor.varint();                                   // modeIndex
  const totalDamage = cursor.varint();
  const dps = cursor.varint() / 100;
  const hitCount = cursor.varint();
  cursor.varint();                                   // criticalCount
  const rdps = cursor.varint() / 100;
  if (!(durationSeconds > 0) || durationSeconds > 24 * 3600) throw new Error("战斗时长无效");
  if (!(layers & LAYER_SQUAD)) throw new Error("快照缺少队伍层，无法上榜");
  return { idSpaceVersion, layers, sessionId, durationSeconds, dungeonIndex, totalDamage, dps, hitCount, rdps };
}

// ---------------------------------------------------------------------------
// storage shapes

const categoryKey = (categoryId) => `cat/${categoryId}.json`;
const ownerKey = (ownerHash) => `own/${ownerHash}.json`;


const { isDeepStrictEqual } = require("node:util");

function createHandler(store) {
  async function readRows(key) {
    const doc = await store.readPrivate(key);
    if (doc === null) {
      const category = /^cat\/([^/]+)\.json$/.exec(key)?.[1];
      if (category && (await readIndex()).c[category] > 0)
        throw new Error("索引中的分类记录暂时不可读，已停止写入");
      return { rows: [] };
    }
    if (!Array.isArray(doc?.rows) || doc.rows.some((row) => !row || !row.i || !row.d || !row.o)
        || new Set(doc.rows.map((row) => row.i)).size !== doc.rows.length)
      throw new Error("存储列表格式错误，已保留原数据");
    return doc;
  }

  async function readIndex() {
    const doc = await store.readPrivate("index.json");
    if (doc === null) return { c: {} };
    if (!doc?.c || typeof doc.c !== "object" || Array.isArray(doc.c)
        || Object.values(doc.c).some((count) => !Number.isSafeInteger(count) || count < 0))
      throw new Error("排行榜索引格式错误，已保留原数据");
    return doc;
  }

  // Serialise mutations inside one function instance. The storage API has no
  // atomic compare-and-set across containers. Recheck before committing and
  // verify the full version, including other users' rows, after writing it.
  let writers = Promise.resolve();
  function serial(operation) {
    const result = writers.then(operation);
    writers = result.catch(() => {});
    return result;
  }

  async function revise(key, change) {
    const read = key === "index.json" ? readIndex : () => readRows(key);
    for (let attempt = 0; attempt < 3; ++attempt) {
      if (attempt) await new Promise((resolve) => setTimeout(resolve, 15 * (2 ** attempt)));
      const before = await read();
      const next = change(structuredClone(before));
      if (!next || isDeepStrictEqual(before, next)) return before;
      if (!isDeepStrictEqual(before, await read())) continue;
      next.revision = crypto.randomUUID();
      await store.writePrivate(key, next);
      const settled = await read();
      if (isDeepStrictEqual(next, settled)) return settled;
    }
    throw new Error("存储写入冲突，请重试");
  }

  function markRanks(rows, now) {
    const held = boards.rankedIds(rows);
    for (const row of rows) row.f = held.has(row.i) ? 0 : row.f || now;
  }

  function rankState(row) {
    return { r: row.x !== false && !row.f, e: row.f ? row.f + GRACE_MS : 0 };
  }

  async function recordPayload(row, incoming) {
    const key = "rec/" + row.i;
    if (incoming?.id === row.i) return incoming.payload;
    const old = await store.readScript(key);
    if (old?.i !== row.i || typeof old.p !== "string") throw new Error("无法确认待更新的公开记录");
    return old.p;
  }

  // The category contains the authoritative rows and a single replayable change.
  // It is never cleared before public objects, owner lists and the index agree.
  // A subsequent edit or the maintenance timer can finish an interrupted write.
  async function finish(category, doc) {
    const job = doc.pending;
    if (!job) return doc;
    const { rows } = doc;
    const changed = new Set(job.changed);
    const owners = new Set(job.removed.map((row) => row.o));
    for (const row of rows) {
      if (!changed.has(row.i)) continue;
      owners.add(row.o);
      const payload = await recordPayload(row, job.incoming);
      await store.writeScript("rec/" + row.i, {
        i: row.i, d: row.d, n: row.n, a: row.a || "", b: row.b || "",
        ly: row.ly, iv: row.iv, t: row.t, p: payload, ...rankState(row),
      });
    }
    const grouped = boards.groupByStage(rows);
    await store.writeScript("cat/" + category, boards.categoryBoard(category, rows));
    for (const stage of job.stages) {
      // Publish a confirmed empty board. A failed JSONP load is not an empty board.
      await store.writeScript("stage/" + stage, boards.stageBoard(stage, grouped.get(stage) || []));
    }
    for (const row of job.removed) await store.removeScript("rec/" + row.i);
    // Retain a zero-count maintenance entry until the last deletion is
    // observable publicly. Otherwise an interrupted empty category is lost.
    const index = await revise("index.json", (item) => {
      item.c[category] = rows.length;
      item.t = Date.now();
      return item;
    });
    const counts = Object.fromEntries(Object.entries(index.c).filter(([, count]) => count > 0));
    await store.writeScript("index", { t: index.t, c: counts });
    for (const owner of owners) {
      const ids = new Set(job.removed.filter((row) => row.o === owner).map((row) => row.i));
      const updated = rows.filter((row) => row.o === owner && changed.has(row.i));
      for (const row of updated) ids.add(row.i);
      await revise(ownerKey(owner), (mine) => {
        mine.rows = mine.rows.filter((row) => !ids.has(row.i));
        for (const row of updated) mine.rows.push({ ...row, c: category });
        mine.rows.sort((a, b) => a.t - b.t);
        return mine;
      });
    }
    const result = await revise(categoryKey(category), (latest) => {
      if (latest.pending?.id !== job.id) {
        if (latest.pending || !isDeepStrictEqual(rows, latest.rows))
          throw new Error("分类正在更新，请重试");
        return latest;
      }
      delete latest.pending;
      return latest;
    });
    if (!result.rows.length) await forgetEmptyCategory(category);
    return result;
  }

  async function forgetEmptyCategory(category) {
    await revise("index.json", (index) => {
      if (index.c[category] === 0) delete index.c[category];
      return index;
    });
  }

  async function resume(category) {
    return finish(category, await readRows(categoryKey(category)));
  }

  async function changeCategory(category, apply, incoming = null) {
    await resume(category);
    const now = Date.now();
    // A new category needs a maintenance entry even if its first publish fails.
    await revise("index.json", (index) => {
      if (!Object.hasOwn(index.c, category)) index.c[category] = 0;
      return index;
    });
    const id = crypto.randomUUID();
    const doc = await revise(categoryKey(category), (current) => {
      if (current.pending?.id === id) return current;
      if (current.pending) throw new Error("分类正在更新，请重试");
      const before = new Map(current.rows.map((row) => [row.i, structuredClone(row)]));
      const rows = apply(current.rows);
      markRanks(rows, now);
      const changed = rows.filter((row) => !isDeepStrictEqual(before.get(row.i), row));
      for (const row of rows) before.delete(row.i);
      const removed = [...before.values()];
      if (!changed.length && !removed.length) return current;
      return {
        rows,
        pending: {
          id,
          incoming,
          changed: changed.map((row) => row.i),
          removed: removed.map(({ i, o }) => ({ i, o })),
          stages: [...new Set([...changed, ...removed].map((row) => row.d))],
        },
      };
    });
    return (await finish(category, doc)).rows;
  }

  const readOwner = async (ownerHash) => (await readRows(ownerKey(ownerHash))).rows;

  // Use the category for current status, including legacy owners whose f field
  // was not refreshed when an entry fell off the board.
  async function currentShares(ownerHash) {
    const mine = await readOwner(ownerHash);
    const categories = new Map();
    for (const row of mine) {
      if (!categories.has(row.c)) {
        const doc = await readRows(categoryKey(row.c));
        const held = boards.rankedIds(doc.rows);
        const records = new Map(doc.rows.filter((item) => item.o === ownerHash)
          .map((item) => [item.i, { ...item, c: row.c, r: held.has(item.i),
            e: !held.has(item.i) && item.f ? item.f + GRACE_MS : 0 }]));
        for (const removed of doc.pending?.removed ?? []) {
          if (removed.o !== ownerHash) continue;
          const source = mine.find((item) => item.i === removed.i);
          if (source) records.set(removed.i, { ...source, pendingRemoval: true, r: false, e: 0 });
        }
        categories.set(row.c, records);
      }
    }
    return mine.map((row) => {
      const record = categories.get(row.c).get(row.i);
      if (!record) throw new Error("分享列表与分类暂时不一致，请刷新重试");
      const { o, k, ...visible } = record;
      return visible;
    });
  }

  // ---------------------------------------------------------------------------
  // handlers

  async function ingest(body) {
    const payload = String(body.payload || "");
    const ownerToken = String(body.ownerToken || "");
    if (ownerToken.length < 32) throw new Error("缺少 owner token");
    if (!payload) throw new Error("缺少快照数据");
    if (payload.length > MAX_PAYLOAD_CHARS) throw new Error("快照过大");
    if (!/^[A-Za-z0-9_-]+$/.test(payload)) throw new Error("快照不是 base64url");

    const dungeonId = String(body.dungeonId || "");
    if (!/^[A-Za-z0-9_]{1,64}$/.test(dungeonId)) throw new Error("关卡 id 无效");

    const head = readHead(payload);
    const ownerHash = sha256(ownerToken);
    const categoryId = categoryOf(dungeonId);
    const requestId = typeof body.requestId === "string" && /^[a-zA-Z0-9_-]{12,80}$/.test(body.requestId)
      ? body.requestId : "";
    const current = await resume(categoryId);
    if (requestId) {
      const existing = current.rows.find((row) => row.o === ownerHash && row.k === requestId);
      if (existing) return { shortId: existing.i, categoryId };
    }
    const mine = await readOwner(ownerHash);
    if (mine.length >= MAX_SHARES) {
      throw new Error(`分享数量已达上限（${MAX_SHARES} 条），请先在云存档页删除旧分享`);
    }

    const row = {
      i: shortId(),
      k: requestId,
      d: dungeonId,
      // Full owner hash: it is what dedupes a board to one entry per player, and
      // what lets pruning find the owner file of a record it just deleted. It
      // only ever lives in the private half, and it is not a credential — writes
      // are authorised by the token, which this is the hash of.
      o: ownerHash,
      n: String(body.nickname || "匿名玩家").slice(0, 32),
      a: String(body.avatar || "").slice(0, 512),
      b: normalizeBvid(body.bvid),
      du: head.durationSeconds,
      dp: head.dps,
      rd: head.rdps,
      dm: head.totalDamage,
      hc: head.hitCount,
      ly: head.layers,
      iv: head.idSpaceVersion,
      sq: Array.isArray(body.squad)
        ? body.squad.slice(0, 8).map((member) => [
          String(member?.charId || "").slice(0, 64),
          Number(member?.level) || 0,
          Number(member?.potential) || 0,
        ])
        : [],
      t: Date.now(),
      // Sharing joins the board unless the uploader says otherwise; the toggle
      // afterwards lives in 我的分享管理.
      x: body.optIn !== false,
      f: 0,
    };

    await changeCategory(categoryId, (rows) => {
      if (rows.some((item) => item.i === row.i && item.o !== ownerHash))
        throw new Error("记录编号冲突，请重试");
      return [...rows.filter((item) => item.i !== row.i), row];
    }, { id: row.i, payload });
    return { shortId: row.i, categoryId };
  }

  /** Finds one of the caller's own records; the owner file is the authority. */
  async function ownedRow(shortIdValue, ownerToken) {
    if (String(ownerToken || "").length < 32) throw new Error("缺少 owner token");
    const ownerHash = sha256(ownerToken);
    const mine = await readOwner(ownerHash);
    const index = mine.findIndex((row) => row.i === shortIdValue);
    if (index < 0) throw new Error("记录不存在或无权修改");
    return { ownerHash, row: mine[index] };
  }

  async function patchRow(shortIdValue, ownerToken, mutate) {
    const { ownerHash, row } = await ownedRow(shortIdValue, ownerToken);
    const rows = await changeCategory(row.c, (current) => {
      const record = current.find((item) => item.i === shortIdValue && item.o === ownerHash);
      if (!record) throw new Error("记录不存在或无权修改");
      mutate(record);
      return current;
    });
    return rows.find((item) => item.i === shortIdValue);
  }

  async function removeRecord(shortIdValue, ownerToken) {
    const { ownerHash, row } = await ownedRow(shortIdValue, ownerToken);
    const current = await readRows(categoryKey(row.c));
    if (current.pending?.removed.some((item) => item.i === shortIdValue && item.o === ownerHash)) {
      await finish(row.c, current);
      return;
    }
    await changeCategory(row.c, (rows) => {
      if (!rows.some((item) => item.i === shortIdValue && item.o === ownerHash))
        throw new Error("无法核对分类记录，删除未完成");
      return rows.filter((item) => item.i !== shortIdValue);
    });
  }

  async function prune() {
    const index = await readIndex();
    const now = Date.now();
    const report = { categories: 0, marked: 0, restored: 0, deleted: 0 };
    for (const category of Object.keys(index.c)) {
      const current = await resume(category);
      if (!current.rows.length) {
        if (index.c[category] === 0) await forgetEmptyCategory(category);
        continue;
      }
      report.categories++;
      const { rows } = structuredClone(current);
      markRanks(rows, now);
      if (isDeepStrictEqual(rows, current.rows) && !rows.some((row) => row.f && now - row.f >= GRACE_MS)) continue;
      const settled = await changeCategory(category, (items) => {
        markRanks(items, now);
        return items.filter((row) => !row.f || now - row.f < GRACE_MS);
      });
      const before = new Map(current.rows.map((row) => [row.i, row.f]));
      for (const row of settled) {
        if (row.f && !before.get(row.i)) report.marked++;
        if (!row.f && before.get(row.i)) report.restored++;
        before.delete(row.i);
      }
      report.deleted += before.size;
    }
    return report;
  }

  async function handle(event) {
    // Timer triggers arrive as a bare object, not an HTTP request.
    if (event && (event.Type === "Timer" || event.TriggerName)) return prune();

    const method = methodOf(event);
    const path = pathOf(event);
    if (method === "OPTIONS") return json(204, {});
    try {
      const recordMatch = /^\/records\/([A-Za-z0-9_-]{6,32})$/.exec(path);
      const videoMatch = /^\/records\/([A-Za-z0-9_-]{6,32})\/video$/.exec(path);
      const rankedMatch = /^\/records\/([A-Za-z0-9_-]{6,32})\/ranked$/.exec(path);

      if (method === "GET" && path === "/health") {
        const index = await readIndex();
        return json(200, { ok: true, storage: store.BUCKET, categories: Object.keys(index.c || {}).length });
      }
      if (method === "POST" && path === "/records") {
        return json(201, await ingest(requestBody(event)));
      }
      if (method === "GET" && path === "/me/records") {
        const ownerToken = String(queryOf(event).ownerToken || "");
        if (ownerToken.length < 32) throw new Error("缺少 owner token");
        const mine = await currentShares(sha256(ownerToken));
        return json(200, { records: mine, limit: MAX_SHARES });
      }
      if (method === "PATCH" && videoMatch) {
        const body = requestBody(event);
        const bvid = normalizeBvid(body.bvid);
        await patchRow(videoMatch[1], body.ownerToken, (item) => { item.b = bvid; });
        return json(200, { ok: true });
      }
      if (method === "PATCH" && rankedMatch) {
        const body = requestBody(event);
        const optIn = body.optIn !== false;
        await patchRow(rankedMatch[1], body.ownerToken, (item) => { item.x = optIn; });
        return json(200, { ok: true });
      }
      if (method === "DELETE" && recordMatch) {
        await removeRecord(recordMatch[1], requestBody(event).ownerToken);
        return json(200, { ok: true });
      }
      return json(404, { message: "未知接口" });
    } catch (error) {
      return json(400, { message: error?.message || "请求失败" });
    }
  }

  return (event) => {
    const read = event && !event.TriggerName && event.Type !== "Timer" &&
      ["GET", "OPTIONS"].includes(methodOf(event));
    return read ? handle(event) : serial(() => handle(event));
  };
}

let handler;
exports.main = (event) => {
  if (!handler) {
    const cloud = require("@cloudbase/node-sdk");
    handler = createHandler(createStore(cloud.init({ env: cloud.SYMBOL_CURRENT_ENV })));
  }
  return handler(event);
};
exports.createHandler = createHandler;
