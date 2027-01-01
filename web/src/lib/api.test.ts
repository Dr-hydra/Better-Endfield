import { afterEach, beforeEach, expect, it, vi } from "vitest";
import type { CombatRecord } from "../types.combat";

vi.mock("./dict", () => ({
  ensureIdSpace: async () => ({}),
  dictionary: { zones: {} },
  stageCategory: (id: string) => id === "known" ? { id: "arena" } : undefined,
}));
vi.mock("./bec", () => ({
  encodeSnapshot: () => new Uint8Array([1, 2, 3]),
  decodeSnapshot: () => ({ dungeonId: "known" }),
}));

class Script extends EventTarget {
  src = "";
  async = false;
  remove = vi.fn();
}
const scripts: Script[] = [];
const browser: { __be?: (key: string, value: unknown) => void } = {};
const dom = {
  currentScript: null as Script | null,
  createElement: () => new Script(),
  head: { appendChild: (script: Script) => scripts.push(script) },
};
function reply(script: Script, key: string, payload: unknown) {
  dom.currentScript = script;
  browser.__be?.(key, payload);
  dom.currentScript = null;
  script.dispatchEvent(new Event("load"));
}
function fail(script: Script) {
  script.dispatchEvent(new Event("error"));
}

beforeEach(() => {
  vi.resetModules();
  vi.stubEnv("VITE_CLOUDBASE_API", "https://api.invalid/");
  vi.stubEnv("VITE_COMBAT_STORAGE", "https://storage.invalid/");
  vi.stubGlobal("window", browser);
  vi.stubGlobal("document", dom);
});
afterEach(() => {
  vi.useRealTimers();
  vi.unstubAllEnvs();
  vi.unstubAllGlobals();
  delete browser.__be;
  scripts.length = 0;
});

it("distinguishes an explicit miss from a load error, invalid response or absent backend", async () => {
  const { getPublicRecord } = await import("./api");
  const lost = getPublicRecord("abc123");
  fail(scripts[0]);
  await expect(lost).rejects.toThrow("网络");
  const expired = getPublicRecord("abc123");
  reply(scripts[1], "rec/abc123", null);
  await expect(expired).rejects.toThrow("过期");
  const invalid = getPublicRecord("abc123");
  reply(scripts[2], "rec/other", null);
  await expect(invalid).rejects.toThrow("无效");
  expect(scripts.every((script) => script.remove.mock.calls.length === 1)).toBe(true);
  const { loadJsonp } = await import("./jsonp");
  await expect(loadJsonp("", "index")).rejects.toThrow("未配置");
});

it("does not let late JSONP for a timed-out request satisfy a retry with the same key", async () => {
  const { getPublicRecord } = await import("./api");
  vi.useFakeTimers();
  const timedOut = expect(getPublicRecord("abc123")).rejects.toThrow("超时");
  await vi.advanceTimersByTimeAsync(12000);
  await timedOut;
  const retry = getPublicRecord("abc123");
  reply(scripts[0], "rec/abc123", null);
  reply(scripts[1], "rec/abc123", { i: "abc123", p: "AQID", t: 1000, r: false, e: 3000 });
  expect((await retry).meta).toMatchObject({ ranked: false, expireAt: new Date(3000).toISOString() });
});

it("accepts legacy absent boards only when another successful read confirms there are no entries", async () => {
  const { getCategoryBoard, getBoard, getIndex } = await import("./api");
  const category = getCategoryBoard("arena");
  fail(scripts[0]);
  await Promise.resolve();
  reply(scripts[1], "index", { c: { arena: 1 } });
  await expect(category).rejects.toThrow("网络");
  const empty = getBoard("known");
  fail(scripts[2]);
  await Promise.resolve();
  reply(scripts[3], "cat/arena", { c: "arena", t: 100, s: {} });
  await expect(empty).resolves.toBeNull();
  const malformed = getIndex();
  reply(scripts[4], "index", { c: { arena: -1 } });
  await expect(malformed).rejects.toThrow("格式");
  const wrong = getBoard("known");
  reply(scripts[5], "stage/known", { d: "other", e: 0, t: 1, dps: [], time: [] });
  await expect(wrong).rejects.toThrow("格式");
});

it("requires a confirmed share ID, reuses the request after a lost acknowledgement and checks toggle replies", async () => {
  const { publishRecord, setRecordRanked, deletePublicRecord } = await import("./api");
  const request = vi.fn()
    .mockResolvedValueOnce(new Response("OK"))
    .mockResolvedValueOnce(Response.json({ categoryId: "arena" }))
    .mockResolvedValueOnce(Response.json({ shortId: "rec123", categoryId: "arena" }))
    .mockResolvedValueOnce(Response.json({ shortId: "rec456", categoryId: "arena" }))
    .mockResolvedValueOnce(Response.json({}))
    .mockResolvedValueOnce(Response.json({ ok: false, message: "拒绝" }, { status: 403 }));
  vi.stubGlobal("fetch", request);
  vi.stubGlobal("crypto", { randomUUID: vi.fn().mockReturnValueOnce("same-request-key").mockReturnValue("new-request-key") });
  const record = { squad: [], dungeonId: "known" } as unknown as CombatRecord;
  const args = { record, ownerToken: "offline-user", nickname: "test" };
  await expect(publishRecord(args)).rejects.toThrow("确认");
  await expect(publishRecord(args)).rejects.toThrow("分享编号");
  expect((await publishRecord(args)).shortId).toBe("rec123");
  expect((await publishRecord(args)).shortId).toBe("rec456");
  expect(request.mock.calls.map(([, options]) => JSON.parse(options.body).requestId))
    .toEqual(["same-request-key", "same-request-key", "same-request-key", "new-request-key"]);
  await expect(setRecordRanked("rec123", args.ownerToken, false)).rejects.toThrow("确认");
  await expect(deletePublicRecord("rec123", args.ownerToken)).rejects.toThrow("拒绝");
});

it("keeps failed deletions visible and converts legacy loss time to the cleanup date", async () => {
  const { myRecords } = await import("./api");
  const row = { i: "rec123", d: "known", du: 10, dp: 5, t: 1, f: 100 };
  vi.stubGlobal("fetch", vi.fn().mockResolvedValue(Response.json({ records: [
    row, { ...row, i: "rec456", e: 0, r: false, pendingRemoval: true },
  ] })));
  const records = await myRecords("offline");
  expect(records[0]).toMatchObject({ ranked: false, expireAt: new Date(100 + 7 * 86400000).toISOString() });
  expect(records[1]).toMatchObject({ ranked: false, expireAt: null, pendingRemoval: true });
});
