// Toy cloud-storage archive for combat snapshots.
//
// Toy gives a Toy 128 key/value pairs per logged-in user, each value capped at
// 1024 *bytes*. Values are strings, so a binary snapshot rides base64url and
// costs 4/3 of its size — 720 payload bytes per key at PART_CHARS.
//
// The gacha archive shares that same 128-key pool, so this module works against
// a declared reserve rather than assuming it owns everything, and exposes the
// ledger so the UI can tell the user what is left before a save fails.

import { getCloudStorage, removeCloudStorage, setCloudStorage } from "./toy";
import { TIER, encodeSnapshot, type IdSpace, type LaneFilter, type TierName } from "./bec";
import type { CombatRecord } from "../types.combat";

// Toy key charset is [A-Za-z0-9_-]; colons are rejected by the platform.
const OWNER_KEY = "be8_own";
const INDEX_KEY = "be8_idx";
const INDEX_PAGE_PREFIX = "be8_idx_";
const PART_PREFIX = "be8_rec_";

/** base64url characters per value: 960 chars -> 720 payload bytes. */
const PART_CHARS = 960;
const TOTAL_KEYS = 128;
/** Keys held back for the gacha archive (`gacha_v1_*`). */
export const GACHA_RESERVE = 28;
const VALUE_BYTES = 1024;
const utf8 = new TextEncoder();
const byteLength = (value: string) => utf8.encode(value).length;

// The root is the only publication point. New entries fit directly into its
// head until it spills into a fresh immutable page. The bitset lets a delete
// retire individual entries without ever needing an extra key in a full store.
type PageRef = [suffix: string, removed: number];
interface ArchiveIndex {
  version: 3;
  pages: PageRef[];
  head: ArchiveMeta[];
}

interface ArchiveState {
  index: ArchiveIndex;
  raw?: string;
  damaged: boolean;
  pages: Map<string, ArchiveMeta[]>;
  metas: ArchiveMeta[];
}

export interface ArchiveMeta {
  id: string;
  title: string;
  createdAt: string;
  dungeonId: string;
  durationSeconds: number;
  dps: number;
  tier: TierName;
  parts: number;
  bytes: number;
}

export interface ArchiveQuota {
  total: number;
  /** Keys currently held by the gacha archive and anything else. */
  foreign: number;
  gacha: number;
  /** Keys held by this module. */
  used: number;
  /** Keys a new combat archive may still claim. */
  free: number;
  damaged: boolean;
  /** Estimate from the same index as the visible quota without exposing storage contents. */
  indexKeys: (meta: ArchiveMeta) => number;
}

function toBase64Url(bytes: Uint8Array): string {
  let binary = "";
  for (let index = 0; index < bytes.length; index += 0x8000) {
    binary += String.fromCharCode(...bytes.subarray(index, index + 0x8000));
  }
  return btoa(binary).replaceAll("+", "-").replaceAll("/", "_").replace(/=+$/, "");
}

function fromBase64Url(value: string): Uint8Array {
  const padded = value.replaceAll("-", "+").replaceAll("_", "/") + "=".repeat((4 - value.length % 4) % 4);
  const binary = atob(padded);
  return Uint8Array.from(binary, (char) => char.charCodeAt(0));
}

export function encodeArchiveBytes(bytes: Uint8Array): string {
  return toBase64Url(bytes);
}

export function decodeArchiveBytes(value: string): Uint8Array {
  return fromBase64Url(value);
}

/** Keys a payload of this size will occupy, excluding the shared index. */
export function partsFor(bytes: number): number {
  return Math.ceil(toBase64Url(new Uint8Array(bytes)).length / PART_CHARS);
}

function randomToken(): string {
  return toBase64Url(crypto.getRandomValues(new Uint8Array(32)));
}

function isOwnKey(key: string): boolean {
  return key === OWNER_KEY || key === INDEX_KEY
    || key.startsWith(INDEX_PAGE_PREFIX) || key.startsWith(PART_PREFIX);
}

function quotaFrom(all: Record<string, string>, state = readIndex(all)): ArchiveQuota {
  const keys = Object.keys(all);
  const used = keys.filter(isOwnKey).length;
  const foreign = keys.length - used;
  // The gacha reserve is honoured even before gacha has written anything, so a
  // combat archive can never squeeze it out.
  const gacha = keys.filter(key => key.startsWith("gacha_v1_")).length;
  const free = Math.max(0, TOTAL_KEYS - keys.length - Math.max(0, GACHA_RESERVE - gacha));
  return {
    total: TOTAL_KEYS, foreign, gacha, used, free, damaged: state.damaged,
    indexKeys: meta => planIndex(state, meta, true).added,
  };
}

export async function archiveQuota(): Promise<ArchiveQuota> {
  return quotaFrom(await getCloudStorage());
}

export async function getOwnerToken(): Promise<string> {
  const existing = await getCloudStorage([OWNER_KEY]);
  if (existing[OWNER_KEY]) return existing[OWNER_KEY];
  const token = randomToken();
  await setCloudStorage({ [OWNER_KEY]: token });
  return token;
}

function validMeta(item: ArchiveMeta): boolean {
  return Boolean(item && typeof item.id === "string" && /^[a-zA-Z0-9_-]+$/.test(item.id) &&
    typeof item.createdAt === "string" && typeof item.title === "string" && typeof item.dungeonId === "string" &&
    Number.isFinite(item.durationSeconds) && Number.isFinite(item.dps) &&
    typeof item.tier === "string" && Object.hasOwn(TIER, item.tier) &&
    Number.isSafeInteger(item.bytes) && item.bytes > 0 &&
    Number.isInteger(item.parts) && item.parts > 0 && item.parts <= TOTAL_KEYS);
}

function indexText(index: ArchiveIndex): string {
  // Fixed-width masks keep deletion possible even when the root fills exactly
  // 1024 bytes. A v2 page held at most eight rows; v3 pages are byte packed.
  return JSON.stringify({ ...index, pages: index.pages.map(([suffix, mask]) => [suffix, mask.toString(36).padStart(2, "0")]) });
}

function readIndex(all: Record<string, string>): ArchiveState {
  const raw = all[INDEX_KEY];
  const index: ArchiveIndex = { version: 3, head: [], pages: [] };
  const state: ArchiveState = { raw, index, damaged: false, pages: new Map(), metas: [] };
  const ids = new Set<string>();
  function append(items: ArchiveMeta[], removed = 0) {
    for (const [position, meta] of items.entries()) {
      if ((removed & (1 << position)) !== 0) continue;
      if (!validMeta(meta) || ids.has(meta.id)) { state.damaged = true; continue; }
      state.metas.push(meta);
      ids.add(meta.id);
    }
  }

  try {
    if (raw === undefined) {
      if (Object.keys(all).some(key => /^be8_idx_\d+$/.test(key))) throw new Error();
      return state;
    }
    const stored = JSON.parse(raw);
    if (stored?.version === 2 && Number.isInteger(stored.pages) && stored.pages >= 0 && stored.pages <= TOTAL_KEYS) {
      index.pages = Array.from({ length: stored.pages }, (_, i) => [String(i), 0]);
    } else if (stored?.version === 3 && Array.isArray(stored.pages) && Array.isArray(stored.head)) {
      index.pages = stored.pages.map((ref: unknown) => {
        if (!Array.isArray(ref) || ref.length !== 2 || typeof ref[1] !== "string" || !/^[a-z0-9]{2}$/.test(ref[1]))
          return ["", -1];
        return [ref[0], Number.parseInt(ref[1], 36)];
      });
      index.head = stored.head;
      append(index.head);
    } else throw new Error();
  } catch {
    // Legacy pages use numeric names. Do not guess at uncommitted generations.
    state.damaged = true;
    index.pages = Object.keys(all).filter(key => /^be8_idx_\d+$/.test(key)).map(key => [key.slice(INDEX_PAGE_PREFIX.length), 0]);
  }

  for (const ref of index.pages) {
    try {
      if (!Array.isArray(ref) || ref.length !== 2) throw new Error();
      const [suffix, removed] = ref;
      if (typeof suffix !== "string" || !/^(?:\d+|p[a-zA-Z0-9_-]{8})$/.test(suffix) ||
          !Number.isSafeInteger(removed) || removed < 0 || state.pages.has(suffix)) throw new Error();
      const page = JSON.parse(all[INDEX_PAGE_PREFIX + suffix]) as ArchiveMeta[];
      if (!Array.isArray(page) || page.length > 10 || removed >= 2 ** page.length) throw new Error();
      state.pages.set(suffix, page);
      append(page, removed);
    } catch {
      // Keep the other pages readable. Compaction must never hide this loss.
      state.damaged = true;
    }
  }
  return state;
}

function planIndex(current: ArchiveState, meta: ArchiveMeta, estimate = false) {
  if (current.damaged) throw new Error("云存档索引损坏，已保留其他可读记录，暂不能写入");
  const index: ArchiveIndex = { version: 3, head: [meta, ...current.index.head], pages: [...current.index.pages] };
  const writes: Record<string, string> = {};
  while (byteLength(indexText(index)) > VALUE_BYTES) {
    const page: ArchiveMeta[] = [];
    while (index.head.length) {
      const next = index.head.at(-1)!;
      if (byteLength(JSON.stringify([next, ...page])) > VALUE_BYTES) break;
      page.unshift(index.head.pop()!);
    }
    if (!page.length) throw new Error("云存档标题或索引过长，单页最多 1024 字节");
    const suffix = "p" + (estimate ? String(index.pages.length).padStart(8, "0") : randomToken().slice(0, 8));
    index.pages.unshift([suffix, 0]);
    writes[INDEX_PAGE_PREFIX + suffix] = JSON.stringify(page);
  }
  return { index, writes, added: Object.keys(writes).length + (current.raw === undefined ? 1 : 0) };
}

async function publish(current: ArchiveState, index: ArchiveIndex, staged: Record<string, string>) {
  const raw = indexText(index);
  if (byteLength(raw) > VALUE_BYTES) throw new Error("云存档索引超出 1024 字节，未写入");
  const keys = Object.keys(staged);
  let attempted = false;
  try {
    if (keys.length) await setCloudStorage(staged);
    const verified = await getCloudStorage([...keys, INDEX_KEY]);
    if (verified[INDEX_KEY] !== current.raw) throw new Error("云存档在其他窗口中更新，请刷新重试");
    if (keys.some(key => verified[key] !== staged[key])) throw new Error("云存档分片校验失败，未提交索引");
    attempted = true;
    await setCloudStorage({ [INDEX_KEY]: raw });
    if ((await getCloudStorage([INDEX_KEY]))[INDEX_KEY] !== raw) throw new Error("云存档索引未生效，请刷新重试");
  } catch (error) {
    if (attempted) {
      // An SDK acknowledgement can be lost after a successful write. When
      // readback also fails leave the generation alone until it is identifiable.
      const active = (await getCloudStorage([INDEX_KEY]))[INDEX_KEY];
      if (active === raw) return;
      if (active !== current.raw) throw error;
    }
    if (keys.length) await removeCloudStorage(keys).catch(() => undefined);
    throw error;
  }
}

export async function archiveListing() {
  const all = await getCloudStorage();
  const state = readIndex(all);
  return { metas: state.metas.sort((left, right) => right.createdAt.localeCompare(left.createdAt)), quota: quotaFrom(all, state) };
}

export async function listArchives(): Promise<ArchiveMeta[]> {
  return (await archiveListing()).metas;
}

export interface SaveOptions {
  tier?: TierName;
  lanes?: LaneFilter;
  title?: string;
}

function archiveMeta(record: CombatRecord, bytes: number, options: SaveOptions, id: string): ArchiveMeta {
  return {
    id, title: options.title || record.dungeonId || "战斗记录", createdAt: new Date().toISOString(),
    dungeonId: record.dungeonId, durationSeconds: Math.round(record.durationSeconds * 10) / 10,
    dps: Math.round(record.dps), tier: options.tier ?? "full", parts: partsFor(bytes), bytes,
  };
}

/** Pass the current quota to include index spillover in the exact save cost. */
export function estimateArchive(record: CombatRecord, space: IdSpace, options: SaveOptions = {}, quota?: ArchiveQuota) {
  let unmappedIds = 0;
  const bytes = encodeSnapshot(record, space, {
    tier: options.tier ?? "full", lanes: options.lanes, onCoverage: report => { unmappedIds = report.unmappedIds; },
  }).byteLength;
  // Fixed-width ASCII ids and UTC timestamps cost the same in the real plan.
  const meta = archiveMeta(record, bytes, options, "0".repeat(12));
  const required = meta.parts + (quota ?? quotaFrom({})).indexKeys(meta);
  return { bytes, parts: meta.parts, required, unmappedIds };
}

export async function saveArchive(record: CombatRecord, space: IdSpace, options: SaveOptions = {}): Promise<ArchiveMeta> {
  const snapshot = encodeSnapshot(record, space, { tier: options.tier ?? "full", lanes: options.lanes });
  const encoded = encodeArchiveBytes(snapshot);
  const all = await getCloudStorage();
  const current = readIndex(all);
  const quota = quotaFrom(all, current);
  const meta = archiveMeta(record, snapshot.byteLength, options, randomToken().slice(0, 12));
  const plan = planIndex(current, meta);
  const required = meta.parts + plan.added;
  if (required > quota.free) throw new Error(
    `Toy 云存储空间不足，本次需要 ${required} 片，当前可用 ${quota.free} 片`
    + `（共 ${TOTAL_KEYS} 片，寻访记录预留 ${GACHA_RESERVE} 片）。请先删除旧存档或改存较小的档位。`,
  );
  for (let index = 0; index < meta.parts; index++)
    plan.writes[`${PART_PREFIX}${meta.id}_${index}`] = encoded.slice(index * PART_CHARS, (index + 1) * PART_CHARS);
  if (current.metas.some(item => item.id === meta.id) || Object.keys(plan.writes).some(key => key in all))
    throw new Error("存档编号冲突，请重试");
  await publish(current, plan.index, plan.writes);
  return meta;
}

export async function loadArchive(id: string): Promise<Uint8Array> {
  const all = await getCloudStorage();
  const meta = readIndex(all).metas.find(item => item.id === id);
  if (!meta) throw new Error("云存档不存在或已被删除");
  const keys = Array.from({ length: meta.parts }, (_, index) => `${PART_PREFIX}${id}_${index}`);
  const missing = keys.filter(key => !all[key]);
  if (missing.length) throw new Error(`云存档分片不完整，缺少 ${missing.length} 片`);
  return decodeArchiveBytes(keys.map(key => all[key]).join(""));
}

export async function deleteArchive(id: string): Promise<{ cleanupPending: boolean }> {
  const all = await getCloudStorage();
  const current = readIndex(all);
  if (current.damaged) throw new Error("云存档索引损坏，请先恢复完整索引");
  if (!current.metas.some(meta => meta.id === id)) return { cleanupPending: false };
  const index: ArchiveIndex = { version: 3, head: current.index.head.filter(meta => meta.id !== id), pages: [] };
  const prefix = `${PART_PREFIX}${id}_`;
  const keys = Object.keys(all).filter(key => key.startsWith(prefix) && /^\d+$/.test(key.slice(prefix.length)));
  for (const [suffix, removed] of current.index.pages) {
    const page = current.pages.get(suffix)!;
    const position = page.findIndex(meta => meta.id === id);
    const mask = position < 0 ? removed : removed | (1 << position);
    if (mask === 2 ** page.length - 1) keys.push(INDEX_PAGE_PREFIX + suffix);
    else index.pages.push([suffix, mask]);
  }
  await publish(current, index, {});
  try {
    if (keys.length) await removeCloudStorage(keys);
    return { cleanupPending: false };
  } catch { return { cleanupPending: true }; }
}

export const ARCHIVE_TIERS: Array<{ id: TierName; name: string; hint: string }> = [
  { id: "card", name: "名片", hint: "队伍、伤害构成、增益归因与 DPS 曲线" },
  { id: "summary", name: "摘要", hint: "名片加技能统计" },
  { id: "full", name: "完整", hint: "加动作轨道与增益轨道，不含逐次命中" },
  { id: "complete", name: "全量", hint: "再加每一次命中" },
];

export { TIER };
