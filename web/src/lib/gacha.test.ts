import { deflateSync, strToU8 } from "fflate";
import { beforeEach, describe, expect, it, vi } from "vitest";
import { decodeGachaSnapshot, parseGachaSnapshotJson } from "./gacha";
import { gachaSyncKey, loadGachaCloudSnapshot, mergeGachaSnapshots, saveGachaCloudSnapshot } from "./gachaCloud";
import type { GachaSnapshotPool, GachaWebSnapshot } from "../types";

function base64Url(value: Uint8Array): string {
  let binary = "";
  for (let index = 0; index < value.length; index += 0x8000) binary += String.fromCharCode(...value.subarray(index, index + 0x8000));
  return btoa(binary).replaceAll("+", "-").replaceAll("/", "_").replace(/=+$/, "");
}

describe("gacha snapshot protocol", () => {
  it("decodes a v1 compressed snapshot", () => {
    const snapshot = { schemaVersion: 1, kind: "betterendfieldnext.gacha", createdAt: "2026-09-02T00:00:00Z", categories: [], pools: [] };
    const encoded = `#gacha:v1:${base64Url(deflateSync(strToU8(JSON.stringify(snapshot))))}`;
    expect(decodeGachaSnapshot(encoded)).toEqual(snapshot);
  });

  it("parses a desktop loopback snapshot", () => {
    const snapshot = { schemaVersion: 1, kind: "betterendfieldnext.gacha", createdAt: "2026-09-14T00:00:00Z", categories: [], pools: [] };
    expect(parseGachaSnapshotJson(JSON.stringify(snapshot))).toEqual(snapshot);
  });

  it("merges cloud and local snapshots by pool and six-star id", () => {
    const base = {
      schemaVersion: 1,
      kind: "betterendfieldnext.gacha",
      createdAt: "2026-09-01T00:00:00Z",
      categories: [],
      pools: [{
        poolId: "p1", poolType: "character", categoryId: "limited", category: "限定", poolName: "旧池",
        totalPulls: 40, freePulls: 0, sixStarCount: 1, upCount: 1, offRateCount: 0,
        startingPity: 0, currentPity: 10, lastSeqId: "10", sixStars: [{ id: "s1", name: "A", itemId: "chr_a", pity: 30, carryPity: 0, isUp: true, isFree: false, seqId: "10", gachaTs: "2026-08-01" }], freeSixStars: [],
      }],
    } as const;
    const local = {
      ...base,
      createdAt: "2026-09-02T00:00:00Z",
      pools: [{ ...base.pools[0], totalPulls: 55, currentPity: 15, lastSeqId: "20", sixStars: [...base.pools[0].sixStars, { id: "s2", name: "B", itemId: "chr_b", pity: 45, carryPity: 0, isUp: false, isFree: false, seqId: "20", gachaTs: "2026-09-02" }], sixStarCount: 2, upCount: 1, offRateCount: 1 }],
    } as const;
    const merged = mergeGachaSnapshots(base as unknown as GachaWebSnapshot, local as unknown as GachaWebSnapshot);
    expect(merged.pools[0].totalPulls).toBe(55);
    expect(merged.pools[0].currentPity).toBe(15);
    expect(merged.pools[0].sixStars).toHaveLength(2);
    expect(merged.categories[0]).toMatchObject({ totalPulls: 55, sixStarCount: 2, upCount: 1, offRateCount: 1 });
  });

  it("rejects an unsupported version before decoding", () => {
    expect(() => decodeGachaSnapshot("#gacha:v2:AAAA")).toThrow("不支持的寻访快照版本");
  });
});

const cloud = new Map<string, string>();
const manifest = "gacha_v1_manifest";
let fail: "" | "parts" | "verify" | "publish" | "afterPublish" | "cleanup" = "";
let writes = 0;
vi.mock("./toy", () => ({
  hasToyAbility: () => true,
  getCloudStorage: async (keys?: string[]) => {
    const values = Object.fromEntries([...cloud].filter(([key]) => !keys || keys.includes(key)));
    if (fail === "verify" && keys?.includes(manifest) && keys.length > 1) delete values[keys[0]];
    return values;
  },
  setCloudStorage: async (items: Record<string, string>) => {
    writes++;
    if (new Set([...cloud.keys(), ...Object.keys(items)]).size > 128) throw new Error("quota");
    if (manifest in items && fail === "publish") throw new Error("publish");
    for (const [key, value] of Object.entries(items)) {
      if (!/^[A-Za-z0-9_-]+$/.test(key) || new TextEncoder().encode(value).length > 1024) throw new Error("format");
      cloud.set(key, value);
      if (fail === "parts" && key !== manifest) throw new Error("parts");
      if (fail === "afterPublish" && key === manifest) throw new Error("ack");
    }
  },
  removeCloudStorage: async (keys: string[]) => {
    if (fail === "cleanup") throw new Error("cleanup");
    for (const key of keys) cloud.delete(key);
  },
}));

function fixture(changes: Partial<GachaSnapshotPool> = {}): GachaWebSnapshot {
  return {
    schemaVersion: 1, kind: "betterendfieldnext.gacha", createdAt: "2026-10-01T00:00:00Z",
    categories: [{ id: "limited", name: "限定", totalPulls: 40, sixStarCount: 1, upCount: 1, offRateCount: 0, upAveragePaidPulls: 40 }],
    pools: [{
      poolId: "p1", poolType: "character", categoryId: "limited", category: "限定", poolName: "本期",
      totalPulls: 40, freePulls: 0, sixStarCount: 1, upCount: 1, offRateCount: 0,
      startingPity: 0, currentPity: 10, lastSeqId: "100000000000000001",
      sixStars: [{ id: "s1", name: "A", itemId: "chr_a", pity: 30, carryPity: 0, isUp: true,
        isFree: false, seqId: "10", gachaTs: "2026-08-01" }], freeSixStars: [], ...changes,
    }],
  };
}

describe("gacha cloud history", () => {
  beforeEach(() => { cloud.clear(); fail = ""; writes = 0; });

  it("keeps a complete pool when a newer export only contains a tail", () => {
    const partial = fixture({ totalPulls: 8, currentPity: 3, lastSeqId: "100000000000000002" });
    partial.createdAt = "2026-12-01T00:00:00Z";
    expect(mergeGachaSnapshots(fixture(), partial).pools[0]).toMatchObject({ totalPulls: 40, currentPity: 10, lastSeqId: "100000000000000001" });
    const summary = fixture({ sixStars: [], freeSixStars: undefined });
    const restored = mergeGachaSnapshots(summary, partial).pools[0];
    expect(restored).toMatchObject({ sixStarCount: 1, upCount: 1, offRateCount: 0, currentPity: 10 });
    expect(restored.sixStars).toEqual(partial.pools[0].sixStars);
  });

  it("applies same-time corrections once across free and paid lists and leaves unknown UP unclassified", () => {
    const old = fixture();
    const correction = fixture({ totalPulls: 39, freePulls: 1, sixStars: [],
      freeSixStars: [{ ...old.pools[0].sixStars[0], isFree: true, isUp: false, isUpKnown: false }] });
    expect(gachaSyncKey(old)).not.toBe(gachaSyncKey(correction));
    const result = mergeGachaSnapshots(old, correction);
    expect(result.pools[0]).toMatchObject({ sixStars: [], sixStarCount: 1, upCount: 0, offRateCount: 0 });
    expect(result.categories[0]).toMatchObject({ upCount: 0, offRateCount: 0 });
    const known = fixture({ sixStars: [{ ...old.pools[0].sixStars[0], isUp: false, isUpKnown: true }] });
    expect(mergeGachaSnapshots(old, known).categories[0]).toMatchObject({ upCount: 0, offRateCount: 1 });
  });

  it.each(["parts", "verify", "publish"] as const)("keeps a legacy generation readable after a failed %s and allows retry", async failure => {
    const old = fixture();
    cloud.set("gacha_v1_state_0", base64Url(deflateSync(strToU8(JSON.stringify(old)))));
    cloud.set(manifest, JSON.stringify({ version: 1, parts: 1, updatedAt: old.createdAt }));
    const incoming = fixture({ totalPulls: 45, currentPity: 15, lastSeqId: "100000000000000003" });
    fail = failure;
    await expect(saveGachaCloudSnapshot(incoming)).rejects.toThrow();
    expect(await loadGachaCloudSnapshot()).toEqual(old);
    expect(cloud.size).toBe(2);
    fail = "";
    expect((await saveGachaCloudSnapshot(incoming)).changed).toBe(true);
    expect((await loadGachaCloudSnapshot())?.pools[0].currentPity).toBe(15);
    expect(cloud.has("gacha_v1_state_0")).toBe(false);
  });

  it("counts old and unrelated keys before staging, including the real 128-key boundary", async () => {
    await saveGachaCloudSnapshot(fixture());
    for (let i = cloud.size; i < 128; i++) cloud.set(`other_${i}`, "foreign");
    const before = writes;
    await expect(saveGachaCloudSnapshot(fixture({ totalPulls: 50 }))).rejects.toThrow("空间不足");
    expect(writes).toBe(before);
    expect(await loadGachaCloudSnapshot()).toEqual(fixture());
  });

  it("distinguishes an ambiguous acknowledgement and a cleanup failure from a failed publication", async () => {
    fail = "afterPublish";
    await saveGachaCloudSnapshot(fixture());
    fail = "cleanup";
    const update = await saveGachaCloudSnapshot(fixture({ totalPulls: 50 }));
    expect(update.cleanupPending).toBe(true);
    expect(await loadGachaCloudSnapshot()).toEqual(update.snapshot);
    const before = writes;
    const unchanged = await saveGachaCloudSnapshot({ ...update.snapshot, createdAt: "2026-12-02T00:00:00Z" });
    expect(unchanged.changed).toBe(false);
    expect(writes).toBe(before);
  });
});
