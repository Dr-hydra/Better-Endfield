import { createRequire } from "node:module";
import { deflateRawSync } from "node:zlib";
import { afterEach, expect, it, vi } from "vitest";

const require = createRequire(import.meta.url);
const { createHandler } = require("./functions/combat-api/index.js");
const { createStore } = require("./functions/combat-api/store.js");
const ownerToken = "local-fixture".repeat(3);
const week = 7 * 86400_000;

function payload(dps, seconds = 60) {
  const bytes = [];
  for (let value of [0x42454331, 2, 1, 2, 42, 0, 0, seconds * 100, 1, 1, dps * seconds, dps * 100, 1, 0, dps * 100]) {
    while (value >= 128) { bytes.push((value % 128) | 128); value = Math.floor(value / 128); }
    bytes.push(value);
  }
  return deflateRawSync(Buffer.from(bytes)).toString("base64url");
}

function fixture() {
  const files = new Map();
  const denied = new Set();
  const sdk = {
    getUploadMetadata: async ({ cloudPath }) => ({ data: { fileId: "local:" + cloudPath } }),
    getTempFileURL: async ({ fileList: [{ fileID }] }) => ({ fileList: [{ fileID, code: "PERMISSION_DENIED" }] }),
    uploadFile: vi.fn(async ({ cloudPath, fileContent }) => {
      files.set(cloudPath, fileContent);
      return { fileID: "local:" + cloudPath };
    }),
    deleteFile: vi.fn(async ({ fileList }) => ({
      fileList: fileList.map((fileID) => ({ fileID, code: files.delete(fileID.slice(6)) ? "SUCCESS" : "STORAGE_FILE_NONEXIST" })),
    })),
  };
  const store = createStore(sdk, "https://memory.invalid", async (url) => {
    const key = new URL(url).pathname.slice(1);
    return new Response(files.get(key), { status: denied.has(key) ? 403 : files.has(key) ? 200 : 404 });
  });
  const handler = createHandler(store);
  const request = async (httpMethod, path, body = {}) => {
    const result = await handler({ httpMethod, path, body: JSON.stringify({ ownerToken, ...body }),
      queryStringParameters: { ownerToken } });
    return { status: result.statusCode, ...JSON.parse(result.body) };
  };
  const publish = (dps, args = {}) => request("POST", "/records", { dungeonId: "test_stage", payload: payload(dps), ...args });
  const mine = async () => (await request("GET", "/me/records")).records;
  return { store, files, denied, sdk, request, publish, mine, prune: () => handler({ Type: "Timer" }) };
}
afterEach(() => vi.restoreAllMocks());

it("treats denied or malformed data as a failed read, and only a confirmed miss as absent", async () => {
  const { store, files, denied, sdk, publish } = fixture();
  const path = store.privatePath("cat/dungeon_other.json");
  denied.add(path);
  expect((await publish(1)).status).toBeGreaterThanOrEqual(400);
  expect(sdk.uploadFile).not.toHaveBeenCalled();
  const refuse = sdk.getTempFileURL;
  sdk.getTempFileURL = async ({ fileList: [{ fileID }] }) => ({ fileList: [{ fileID, code: "STORAGE_FILE_NONEXIST" }] });
  expect(await store.readPrivate("cat/dungeon_other.json")).toBeNull();
  sdk.getTempFileURL = refuse;
  denied.clear();
  files.set(path, Buffer.from('{"bad":true}'));
  expect((await publish(2)).status).toBeGreaterThanOrEqual(400);
  expect(sdk.uploadFile).not.toHaveBeenCalled();
  files.set(path, Buffer.from('{"rows":[]}')); // legacy uncompressed
  expect((await publish(3)).status).toBe(201);
  const writes = sdk.uploadFile.mock.calls.length;
  denied.add(store.privatePath("index.json"));
  expect((await publish(4)).status).toBeGreaterThanOrEqual(400);
  expect(sdk.uploadFile.mock.calls).toHaveLength(writes);
});

it("serialises updates, preserves rank timestamps on video edits, and restores one best row per owner", async () => {
  const { publish, mine, request, store } = fixture();
  const now = vi.spyOn(Date, "now").mockReturnValue(100000);
  const [low, high] = await Promise.all([publish(10), publish(20)]);
  expect([low.status, high.status]).toEqual([201, 201]);
  expect(await mine()).toHaveLength(2);
  const lowRow = (await mine()).find((row) => row.i === low.shortId);
  // Equal completion time holds the first upload on the time board.
  expect(lowRow.r).toBe(true);
  const best = await publish(30, { payload: payload(30, 40) });
  expect((await mine()).find((row) => row.i === low.shortId)).toMatchObject({ r:false, e:100000+week });
  now.mockReturnValue(200000);
  const path = "/records/" + low.shortId;
  expect((await request("PATCH", path + "/video", { bvid:"BV1234567890" })).ok).toBe(true);
  expect(await store.readScript("rec/" + low.shortId)).toMatchObject({ b:"BV1234567890", r:false, e:100000+week });
  expect((await request("PATCH", "/records/" + best.shortId + "/ranked", { optIn:false })).ok).toBe(true);
  expect((await mine()).find((row) => row.i === low.shortId)).toMatchObject({ r:true, e:0, f:0 });
  expect(await store.readScript("rec/" + best.shortId)).toMatchObject({ r:false, e:200000+week });
  expect((await request("DELETE", path, { ownerToken:"different".repeat(5) })).ok).not.toBe(true);
  expect((await store.readScript("stage/test_stage")).dps).toHaveLength(1);
  expect((await store.readScript("index")).c.dungeon_other).toBe(3);
});

it("recovers an interrupted first publication without creating another record", async () => {
  const { publish, store, mine, prune } = fixture();
  const write = vi.spyOn(store, "writeScript").mockRejectedValueOnce(new Error("offline"));
  const args = { requestId:"upload-local-12345" };
  expect((await publish(5, args)).status).toBeGreaterThanOrEqual(400);
  expect((await store.readPrivate("cat/dungeon_other.json")).pending).toBeDefined();
  await prune();
  const first = await publish(5, args);
  expect(first.status).toBe(201);
  expect((await publish(5, args)).shortId).toBe(first.shortId);
  expect(await mine()).toHaveLength(1);
  expect((await store.readPrivate("cat/dungeon_other.json")).pending).toBeUndefined();
  expect(write.mock.calls.some(([key]) => key === "rec/" + first.shortId)).toBe(true);
});

it("retains failed deletes for retry and prunes an opted-out share only after seven days", async () => {
  const { publish, mine, request, store, sdk, prune } = fixture();
  const now = vi.spyOn(Date, "now").mockReturnValue(100000);
  const { shortId } = await publish(10);
  const path = "/records/" + shortId;
  sdk.deleteFile.mockResolvedValueOnce({ fileList: [{ code:"DENIED" }] });
  expect((await request("DELETE", path)).status).toBeGreaterThanOrEqual(400);
  expect(await store.readScript("rec/" + shortId)).toBeTruthy();
  expect(await mine()).toMatchObject([{ i: shortId, pendingRemoval: true }]);
  expect((await request("DELETE", path)).ok).toBe(true);
  expect(await store.readScript("rec/" + shortId)).toBeNull();
  expect((await store.readScript("stage/test_stage")).e).toBe(0);
  const second = await publish(20, { optIn:false });
  now.mockReturnValue(100000+week-1);
  expect((await prune()).deleted).toBe(0);
  now.mockReturnValue(100000+week);
  expect((await prune()).deleted).toBe(1);
  expect(await mine()).toEqual([]);
  expect(await store.readScript("rec/" + second.shortId)).toBeNull();
});

it("rejects invalid stage identities instead of publishing a truncated ID", async () => {
  const { publish, files } = fixture();
  expect((await publish(1, { dungeonId:"x".repeat(65) })).status).toBe(400);
  expect(files.size).toBe(0);
});

it("preserves indexed data when the category disappears and refuses to manufacture an empty deletion", async () => {
  const { publish, store, files, sdk, request } = fixture();
  const { shortId } = await publish(30);
  files.delete(store.privatePath("cat/dungeon_other.json"));
  const writes = sdk.uploadFile.mock.calls.length;
  expect((await publish(31)).status).toBeGreaterThanOrEqual(400);
  expect((await request("DELETE", "/records/" + shortId)).status).toBeGreaterThanOrEqual(400);
  expect((await request("GET", "/me/records")).status).toBeGreaterThanOrEqual(400);
  expect(sdk.uploadFile.mock.calls).toHaveLength(writes);
  expect(await store.readScript("rec/" + shortId)).toBeTruthy();
});

it("keeps the final deletion discoverable if the public index write fails", async () => {
  const { publish, store, request, mine, prune } = fixture();
  const { shortId } = await publish(10);
  const write = store.writeScript;
  let interrupted = true;
  vi.spyOn(store, "writeScript").mockImplementation(async (key, value) => {
    if (key === "index" && interrupted) {
      interrupted = false;
      throw new Error("lost index acknowledgement");
    }
    return write(key, value);
  });
  expect((await request("DELETE", "/records/" + shortId)).ok).not.toBe(true);
  expect((await store.readPrivate("index.json")).c).toMatchObject({ dungeon_other: 0 });
  expect(await mine()).toMatchObject([{ pendingRemoval: true }]);
  await prune();
  expect(await mine()).toEqual([]);
  expect((await store.readScript("index")).c).toEqual({});
  expect((await store.readPrivate("index.json")).c).toEqual({});
  expect((await store.readPrivate("cat/dungeon_other.json")).pending).toBeUndefined();
});
