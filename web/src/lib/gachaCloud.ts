import { deflateSync, inflateSync, strFromU8, strToU8 } from "fflate";
import type { GachaSnapshotCategory, GachaSnapshotPool, GachaSnapshotStar, GachaWebSnapshot } from "../types";
import { getCloudStorage, hasToyAbility, removeCloudStorage, setCloudStorage } from "./toy";

const MANIFEST_KEY = "gacha_v1_manifest";
const PART_PREFIX = "gacha_v1_state_";
const PART_SIZE = 960;
const MAX_KEYS = 128;
const VERSION = 1;

interface GachaCloudManifest {
  version: number;
  parts: number;
  generation?: string;
  updatedAt: string;
}

export interface GachaCloudSaveResult {
  snapshot: GachaWebSnapshot;
  changed: boolean;
  parts: number;
  cleanupPending?: boolean;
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
  return Uint8Array.from(atob(padded), (char) => char.charCodeAt(0));
}

function encodeSnapshot(snapshot: GachaWebSnapshot): string {
  return toBase64Url(deflateSync(strToU8(JSON.stringify(snapshot)), { level: 9 }));
}

function decodeSnapshot(value: string): GachaWebSnapshot {
  const parsed = JSON.parse(strFromU8(inflateSync(fromBase64Url(value)))) as GachaWebSnapshot;
  if (parsed.schemaVersion !== VERSION || parsed.kind !== "betterendfieldnext.gacha" ||
      !Array.isArray(parsed.categories) || !Array.isArray(parsed.pools)) {
    throw new Error("寻访云存档版本不受支持");
  }
  return parsed;
}

function poolKey(pool: GachaSnapshotPool): string {
  return pool.poolId || `${pool.poolType}|${pool.categoryId}|${pool.poolName}`;
}

function newer(left: GachaWebSnapshot, right: GachaWebSnapshot): GachaWebSnapshot {
  return Date.parse(left.createdAt) >= Date.parse(right.createdAt) ? left : right;
}

// The snapshot timestamp describes the export, not the range of any one pool.
// Prefer a longer history only when its cursor has not moved backwards. Same-
// length exports can correct metadata without causing a second pull.
function preferIncoming(old: GachaSnapshotPool, next: GachaSnapshotPool, recent: boolean): boolean {
  const oldCount = old.totalPulls + old.freePulls;
  const nextCount = next.totalPulls + next.freePulls;
  if (nextCount < oldCount) return false;
  if (old.lastSeqId && next.lastSeqId && /^\d+$/.test(old.lastSeqId) && /^\d+$/.test(next.lastSeqId)) {
    const left = BigInt(old.lastSeqId), right = BigInt(next.lastSeqId);
    if (right < left) return false;
    if (right > left) return nextCount > oldCount;
  }
  return nextCount > oldCount || recent;
}

function mergePool(old: GachaSnapshotPool | undefined, incoming: GachaSnapshotPool, recent: boolean): GachaSnapshotPool {
  if (!old) return incoming;
  const useIncoming = preferIncoming(old, incoming, recent);
  const meta = useIncoming ? incoming : old;
  const other = useIncoming ? old : incoming;
  const stars = new Map<string, GachaSnapshotStar>();
  // One id space spans both lists. A correction may move a result between
  // paid and free or add UP information while retaining an earlier name.
  for (const star of [...(meta.sixStars ?? []), ...(meta.freeSixStars ?? [])]) if (star?.id) stars.set(star.id, star);
  for (const star of [...(other.sixStars ?? []), ...(other.freeSixStars ?? [])]) {
    if (!star?.id) continue;
    const saved = stars.get(star.id);
    if (!saved) { stars.set(star.id, star); continue; }
    const betterInfo = saved.isUpKnown === false && star.isUpKnown === true;
    if ((!saved.name && star.name) || betterInfo) {
      stars.set(star.id, {
        ...saved, name: saved.name || star.name,
        ...(betterInfo ? { isUp: star.isUp, isUpKnown: true } : {}),
      });
    }
  }
  const entries = [...stars.values()];
  // Older snapshots can retain totals without a complete list. Details
  // recovered from the other snapshot fill those gaps before counting.
  const listedUp = entries.filter(star => star.isUpKnown !== false && star.isUp).length;
  const listedOff = entries.filter(star => star.isUpKnown !== false && !star.isUp).length;
  const omitted = Math.max(0, meta.sixStarCount - entries.length);
  const omittedUp = Math.min(omitted, Math.max(0, meta.upCount - listedUp));
  const omittedOff = Math.min(omitted - omittedUp, Math.max(0, meta.offRateCount - listedOff));
  return {
    ...meta,
    sixStarCount: entries.length + omitted,
    upCount: omittedUp + listedUp,
    offRateCount: omittedOff + listedOff,
    sixStars: entries.filter(star => !star.isFree),
    freeSixStars: entries.filter(star => star.isFree),
  };
}

function rebuildCategories(pools: GachaSnapshotPool[], oldCategories: GachaSnapshotCategory[], incomingCategories: GachaSnapshotCategory[]): GachaSnapshotCategory[] {
  const metadata = new Map<string, GachaSnapshotCategory>();
  for (const category of [...oldCategories, ...incomingCategories]) metadata.set(category.id, category);
  const grouped = new Map<string, GachaSnapshotPool[]>();
  for (const pool of pools) grouped.set(pool.categoryId, [...(grouped.get(pool.categoryId) ?? []), pool]);
  return [...grouped.entries()].map(([id, values]) => {
    const fallback = metadata.get(id);
    const totalPulls = values.reduce((sum, pool) => sum + pool.totalPulls, 0);
    const sixStarCount = values.reduce((sum, pool) => sum + pool.sixStarCount, 0);
    const upCount = values.reduce((sum, pool) => sum + pool.upCount, 0);
    return {
      id,
      name: values.find((pool) => pool.category)?.category || fallback?.name || "其他",
      totalPulls,
      sixStarCount,
      upCount,
      offRateCount: values.reduce((sum, pool) => sum + pool.offRateCount, 0),
      upAveragePaidPulls: upCount > 0 ? totalPulls / upCount : null,
    };
  });
}

/** Merge a newer local snapshot into a cloud snapshot without double-counting records. */
export function mergeGachaSnapshots(cloud: GachaWebSnapshot | null, incoming: GachaWebSnapshot): GachaWebSnapshot {
  if (!cloud) return incoming;
  const latest = newer(cloud, incoming);
  const oldByKey = new Map(cloud.pools.map((pool) => [poolKey(pool), pool]));
  const pools = new Map<string, GachaSnapshotPool>();
  const recent = Date.parse(incoming.createdAt) >= Date.parse(cloud.createdAt);
  for (const pool of incoming.pools) {
    const key = poolKey(pool);
    pools.set(key, mergePool(pools.get(key) ?? oldByKey.get(key), pool, recent));
  }
  for (const [key, pool] of oldByKey) if (!pools.has(key)) pools.set(key, pool);
  const merged = [...pools.values()];
  return {
    ...latest,
    pools: merged,
    categories: rebuildCategories(merged, cloud.categories, incoming.categories),
  };
}

function partKeys(manifest: GachaCloudManifest): string[] {
  const prefix = PART_PREFIX + (manifest.generation ? manifest.generation + "_" : "");
  return Array.from({ length: manifest.parts }, (_, index) => prefix + index);
}

async function readCloud() {
  if (!hasToyAbility("getCloudStorage")) throw new Error("当前环境不支持 Toy 云存档");
  const raw = (await getCloudStorage([MANIFEST_KEY]))[MANIFEST_KEY];
  if (raw === undefined) return { raw, snapshot: null, keys: [] as string[] };
  let manifest: GachaCloudManifest;
  try { manifest = JSON.parse(raw) as GachaCloudManifest; } catch { throw new Error("寻访云存档索引损坏"); }
  if (!manifest || manifest.version !== VERSION || !Number.isInteger(manifest.parts) || manifest.parts < 1 ||
      manifest.parts >= MAX_KEYS || (manifest.generation !== undefined &&
        (typeof manifest.generation !== "string" || !/^[a-z0-9]{24}$/.test(manifest.generation)))) {
    throw new Error("寻访云存档索引版本无效");
  }
  const keys = partKeys(manifest);
  const parts = await getCloudStorage(keys);
  if (keys.some((key) => !parts[key])) throw new Error("寻访云存档分片不完整");
  try { return { raw, snapshot: decodeSnapshot(keys.map((key) => parts[key]).join("")), keys }; }
  catch { throw new Error("寻访云存档内容损坏"); }
}

export async function loadGachaCloudSnapshot(): Promise<GachaWebSnapshot | null> {
  return (await readCloud()).snapshot;
}

export function gachaSyncKey(snapshot: GachaWebSnapshot | null): string {
  // createdAt alone changes on a fresh desktop export of the same history.
  return snapshot ? JSON.stringify([snapshot.categories, snapshot.pools]) : "cloud-only";
}

export async function saveGachaCloudSnapshot(incoming: GachaWebSnapshot): Promise<GachaCloudSaveResult> {
  if (!hasToyAbility("setCloudStorage")) throw new Error("当前环境不支持 Toy 云存档");
  const current = await readCloud();
  const merged = mergeGachaSnapshots(current.snapshot, incoming);
  if (current.snapshot && gachaSyncKey(current.snapshot) === gachaSyncKey(merged))
    return { snapshot: current.snapshot, changed: false, parts: current.keys.length };
  const encoded = encodeSnapshot(merged);
  const parts = Math.ceil(encoded.length / PART_SIZE);
  const all = await getCloudStorage();
  if (all[MANIFEST_KEY] !== current.raw) throw new Error("寻访云存档已更新，请重新同步");
  // Old parts remain live until the new manifest is confirmed. Include other
  // apps' keys and orphaned parts in the real 128-key storage budget.
  const free = MAX_KEYS - Object.keys(all).length - (current.raw === undefined ? 1 : 0);
  if (parts > free) throw new Error(`Toy 云存储空间不足，暂存需 ${parts} 个键，当前可用 ${Math.max(0, free)} 个。原记录已保留。`);
  const generation = [...crypto.getRandomValues(new Uint8Array(12))].map(x => x.toString(16).padStart(2, "0")).join("");
  const manifest: GachaCloudManifest = { version: VERSION, parts, generation, updatedAt: merged.createdAt };
  const raw = JSON.stringify(manifest);
  const keys = partKeys(manifest);
  if (keys.some(key => key in all)) throw new Error("暂存分片已存在，请重试");
  const writes = Object.fromEntries(keys.map((key, i) => [key, encoded.slice(i * PART_SIZE, (i + 1) * PART_SIZE)]));
  let publicationAttempted = false;
  try {
    await setCloudStorage(writes);
    const verification = await getCloudStorage([...keys, MANIFEST_KEY]);
    if (verification[MANIFEST_KEY] !== current.raw) throw new Error("寻访云存档已更新，请重新同步");
    if (keys.some(key => verification[key] !== writes[key])) throw new Error("寻访云存档分片校验失败");
    publicationAttempted = true;
    await setCloudStorage({ [MANIFEST_KEY]: raw });
    if ((await getCloudStorage([MANIFEST_KEY]))[MANIFEST_KEY] !== raw)
      throw new Error("寻访云存档索引未生效，请重新同步");
  } catch (error) {
    // A transport failure can also occur after a successful publish. Never
    // remove a generation while we cannot determine if it is active.
    const active = publicationAttempted ? (await getCloudStorage([MANIFEST_KEY]))[MANIFEST_KEY] : current.raw;
    if (active !== raw) {
      await removeCloudStorage(keys).catch(() => undefined);
      throw error;
    }
  }
  let cleanupPending = false;
  if (current.keys.length) {
    try { await removeCloudStorage(current.keys); }
    catch { cleanupPending = true; }
  }
  return { snapshot: merged, changed: true, parts, cleanupPending };
}
