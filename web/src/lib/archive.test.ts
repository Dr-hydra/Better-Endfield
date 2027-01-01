import { beforeEach, describe, expect, it, vi } from "vitest";

// A stand-in for Toy cloud storage that enforces the platform's real limits:
// 128 keys, 1024 *bytes* per value, restricted key charset.
const store = new Map<string, string>();
let fault: "parts" | "verify" | "index" | "ack" | "cleanup" | undefined;
const KEY_PATTERN = /^[A-Za-z0-9_-]+$/;

vi.mock("./toy", () => ({
  getCloudStorage: async (keys?: string[]) => {
    const out: Record<string, string> = {};
    for (const [key, value] of store) if (!keys?.length || keys.includes(key)) out[key] = value;
    if (fault === "verify" && keys?.some(key => key.startsWith("be8_rec_"))) delete out[keys[0]];
    return out;
  },
  setCloudStorage: async (items: Record<string, string>) => {
    for (const [key, value] of Object.entries(items)) {
      if (!KEY_PATTERN.test(key)) throw new Error(`非法 key: ${key}`);
      if (new TextEncoder().encode(value).length > 1024) throw new Error(`value 超过 1024 字节: ${key}`);
    }
    if (new Set([...store.keys(), ...Object.keys(items)]).size > 128) throw new Error("超过 128 个 key");
    if (fault === "index" && "be8_idx" in items) throw new Error("index");
    for (const [key, value] of Object.entries(items)) {
      store.set(key, value);
      if (fault === "parts" && key !== "be8_idx") throw new Error("parts");
      if (fault === "ack" && key === "be8_idx") throw new Error("ack");
    }
  },
  removeCloudStorage: async (keys: string[]) => {
    if (fault === "cleanup") throw new Error("cleanup");
    for (const key of keys) store.delete(key);
  },
}));

const { GACHA_RESERVE, archiveQuota, deleteArchive, estimateArchive, getOwnerToken, listArchives, loadArchive, partsFor, saveArchive } = await import("./archive");
const { createIdSpace, decodeSnapshot } = await import("./bec");
const { parseCombatRecord } = await import("./combat");
import type { CombatDictionary } from "../types";

const dictionary = { c: {}, sk: {}, t: {}, w: {}, eq: {}, su: {}, d: {}, ds: {}, zones: [] } as unknown as CombatDictionary;
const space = createIdSpace(["", "chr_a", "dung_ss02", "chr_a_attack"], 4);

function record(dps = 100) {
  return parseCombatRecord(JSON.stringify({
    schemaVersion: 15,
    battle: { sessionId: 7, startedUnixSeconds: 1757000000, dungeonId: "dung_ss02", durationSeconds: 10 },
    dictionary: { schemaVersion: 1, gameVersion: "dev", hotfixVersion: "", sourceSha256: "t", zones: [] },
    summary: { totalDamage: dps * 10, dps, rdps: dps, hitCount: 1, criticalCount: 0 },
    squad: [{ charId: "chr_a", charInstId: "1", level: 90, breakStage: 5, potential: 0, skillGroups: [], weapon: null, equipments: [], equipSuits: [] }],
    actions: [{ id: 1, start: 1, end: 2, actorId: "chr_a", type: "skillCast", skillId: "chr_a_attack", result: "completed" }],
    effects: [{
      id: 1, actionId: 1, time: 1.5, type: "damage", sourceId: "chr_a", creditedActorId: "chr_a",
      targetId: "enemy", skillId: "chr_a_attack", value: dps * 10, critical: false, damageType: 0, rdpsShares: [],
    }],
  }), dictionary);
}

beforeEach(() => { store.clear(); fault = undefined; });

describe("Toy archive", () => {
  it("uses only key names Toy accepts", async () => {
    await getOwnerToken();
    await saveArchive(record(), space, { title: "第一场" });
    expect([...store.keys()].every((key) => KEY_PATTERN.test(key))).toBe(true);
    expect([...store.keys()].some((key) => key.includes(":"))).toBe(false);
  });

  it("round trips a snapshot through cloud storage", async () => {
    const source = record(321);
    const meta = await saveArchive(source, space, { tier: "full", title: "第一场" });
    const decoded = decodeSnapshot(await loadArchive(meta.id), space, source.dictionary);
    expect(decoded.dungeonId).toBe("dung_ss02");
    expect(decoded.dps).toBeCloseTo(source.dps, 1);
    expect(decoded.clips).toHaveLength(1);
    expect(decoded.provenance).toBe("snapshot");
  });

  it("lists newest first and deletes every part", async () => {
    const first = await saveArchive(record(100), space, { title: "旧" });
    await new Promise((resolve) => setTimeout(resolve, 2));
    const second = await saveArchive(record(200), space, { title: "新" });
    const listed = await listArchives();
    expect(listed.map((item) => item.id)).toEqual([second.id, first.id]);

    await deleteArchive(first.id);
    expect((await listArchives()).map((item) => item.id)).toEqual([second.id]);
    expect([...store.keys()].some((key) => key.includes(first.id))).toBe(false);
  });

  it("holds back the gacha reserve", async () => {
    const quota = await archiveQuota();
    expect(quota.total).toBe(128);
    expect(quota.free).toBe(128 - GACHA_RESERVE);

    // Gacha writing its own keys does not shrink the pool twice.
    await import("./toy").then((toy) => toy.setCloudStorage(
      Object.fromEntries(Array.from({ length: 10 }, (_, index) => [`gacha_v1_state_${index}`, "x"])),
    ));
    expect((await archiveQuota()).free).toBe(128 - GACHA_RESERVE);
    store.set("other_data", "kept");
    expect(await archiveQuota()).toMatchObject({ gacha: 10, foreign: 11, free: 128 - GACHA_RESERVE - 1 });
  });

  it("refuses to save when the reserve would be broken", async () => {
    await import("./toy").then((toy) => toy.setCloudStorage(
      Object.fromEntries(Array.from({ length: 127 }, (_, index) => [`gacha_v1_state_${index}`, "x"])),
    ));
    expect((await archiveQuota()).free).toBe(1);
    await expect(saveArchive(record(), space)).rejects.toThrow(/空间不足/);
  });

  it("estimates the same key count it later consumes", async () => {
    const source = record();
    const estimate = estimateArchive(source, space, { tier: "complete" });
    expect(estimate.parts).toBe(partsFor(estimate.bytes));
    const meta = await saveArchive(source, space, { tier: "complete" });
    expect(meta.parts).toBe(estimate.parts);
    expect(store.size).toBe(estimate.required);
    expect([...store.keys()].filter((key) => key.startsWith(`be8_rec_${meta.id}_`))).toHaveLength(meta.parts);
  });

  it("reserves exactly the keys it publishes for both fresh and existing roots", async () => {
    for (let index = 0; index < 126; index++) store.set(`gacha_v1_state_${index}`, "x");
    const first = estimateArchive(record(), space, { tier: "card" }, await archiveQuota());
    expect(first.required).toBe(2);
    const saved = await saveArchive(record(), space, { tier: "card" });
    expect(store.size).toBe(128);
    expect(store.has("be8_own")).toBe(false);
    store.delete("gacha_v1_state_125");
    const next = estimateArchive(record(), space, { tier: "card" }, await archiveQuota());
    expect(next.required).toBe(next.parts);
    const other = await saveArchive(record(), space, { tier: "card" });
    expect(store.size).toBe(128);
    await deleteArchive(saved.id);
    expect(await loadArchive(other.id)).toBeInstanceOf(Uint8Array);
  });

  it("packs rows by actual UTF-8 length through the sixth, seventh and eighth records", async () => {
    for (let i = 0; i < 12; i++) {
      const options = { title: i < 8 ? `测试${i}` : "多字节标题".repeat(34) };
      const start = store.size;
      const estimate = estimateArchive(record(), space, options, await archiveQuota());
      await saveArchive(record(), space, options);
      expect(store.size - start).toBe(estimate.required);
      expect(await listArchives()).toHaveLength(i + 1);
    }
    for (const value of store.values()) expect(new TextEncoder().encode(value).length).toBeLessThanOrEqual(1024);
    const before = [...store];
    await expect(saveArchive(record(), space, { title: "中文".repeat(300) })).rejects.toThrow("1024");
    expect([...store]).toEqual(before);
  });

  it.each(["index", "parts", "verify"] as const)("keeps the old generation on a failed %s", async failure => {
    const saved = await saveArchive(record(), space);
    const bytes = await loadArchive(saved.id);
    const original = [...store];
    fault = failure;
    await expect(saveArchive(record(999), space, { title: "战斗".repeat(130) })).rejects.toThrow();
    expect([...store]).toEqual(original);
    expect(await loadArchive(saved.id)).toEqual(bytes);
    if (failure === "index") {
      await expect(deleteArchive(saved.id)).rejects.toThrow();
      expect([...store]).toEqual(original);
      expect(await loadArchive(saved.id)).toEqual(bytes);
    }
  });

  it("reads v2 indexes, keeps good pages visible and refuses to overwrite a damaged page", async () => {
    const first = await saveArchive(record(), space);
    const second = await saveArchive(record(200), space);
    store.set("be8_idx", JSON.stringify({ version: 2, pages: 2 }));
    store.set("be8_idx_0", JSON.stringify([first]));
    store.set("be8_idx_1", "broken");
    expect((await listArchives()).map(meta => meta.id)).toEqual([first.id]);
    expect((await archiveQuota()).damaged).toBe(true);
    const old = [...store];
    await expect(saveArchive(record(), space)).rejects.toThrow("损坏");
    await expect(deleteArchive(first.id)).rejects.toThrow("损坏");
    expect([...store]).toEqual(old);
    store.set("be8_idx_1", JSON.stringify([{ ...second, tier: "corrupt" }]));
    expect((await archiveQuota()).damaged).toBe(true);
    await expect(deleteArchive(first.id)).rejects.toThrow("损坏");
    store.set("be8_idx_1", JSON.stringify([second]));
    await saveArchive(record(300), space);
    expect(await listArchives()).toHaveLength(3);
    await deleteArchive(first.id);
    expect(store.has("be8_idx_0")).toBe(false);
    expect(await loadArchive(second.id)).toBeInstanceOf(Uint8Array);
  });

  it("can remove an item from a sealed page even when there is no temporary key available", async () => {
    const first = await saveArchive(record(), space);
    for (let i = 0; i < 8; i++) await saveArchive(record(200 + i), space);
    for (let i = store.size; i < 128; i++) store.set(`gacha_v1_state_${i}`, "x");
    expect((await archiveQuota()).free).toBe(0);
    await deleteArchive(first.id);
    expect(await listArchives()).toHaveLength(8);
    expect((await archiveQuota()).damaged).toBe(false);
    await expect(loadArchive(first.id)).rejects.toThrow("不存在");
  });

  it("distinguishes a committed save and delayed cleanup from an interrupted save", async () => {
    fault = "ack";
    const entry = await saveArchive(record(), space);
    expect(await loadArchive(entry.id)).toBeInstanceOf(Uint8Array);
    fault = "cleanup";
    expect(await deleteArchive(entry.id)).toEqual({ cleanupPending: true });
    expect(await listArchives()).toEqual([]);
  });
});
