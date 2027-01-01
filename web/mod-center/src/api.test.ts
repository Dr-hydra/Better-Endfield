import { afterEach, expect, test, vi } from "vitest";
import { upload } from "./api";
import { draftKeys, readLocal, saveLocal } from "./storage";

const id = "10101010-a0a0-b0b0-c0c0-111111111111";
const file = new File(["data"], "100%续传.zip", { lastModified: 123 });
const key = `endfield-upload:${encodeURIComponent(file.name)}:4:123:account:author`;
const pending = { id, size: 4, offset: 0, chunkSize: 4 };
const complete = { id, size: 4, filename: file.name, url: `/media/${id}` };
const confirmed = () => Response.json({ id, size: 4, offset: 4, completed: complete });
const send = (status?: (value: string) => void) => upload(file, "file", "csrf", () => {}, status, "author");

function browser() {
  const items = new Map<string, string>();
  const storage = {
    getItem: vi.fn((k: string) => items.get(k) ?? null),
    setItem: vi.fn((k: string, v: string) => { items.set(k, v); }),
    removeItem: vi.fn((k: string) => { items.delete(k); }),
  };
  const fetch = vi.fn<typeof globalThis.fetch>();
  vi.stubGlobal("fetch", fetch);
  vi.stubGlobal("localStorage", storage);
  saveLocal(key, null);
  return { fetch, storage };
}
afterEach(() => vi.unstubAllGlobals());

test("a timeout or server outage leaves the previous session intact", async () => {
  const { fetch } = browser();
  saveLocal(key, id);
  fetch.mockRejectedValueOnce(new DOMException("timeout", "TimeoutError"))
    .mockResolvedValueOnce(Response.json({ error: "later" }, { status: 503 }));
  for (let i = 0; i < 2; ++i) {
    await expect(send()).rejects.toThrow(/确认上传/);
    expect(readLocal(key)).toBe(id);
  }
  expect(fetch.mock.calls.map(([, options]) => options?.method)).toEqual(["GET", "GET"]);
});

test("expiry permits a fresh session, lost responses are confirmed without replay", async () => {
  const { fetch, storage } = browser();
  saveLocal(key, id);
  storage.removeItem.mockImplementation(() => { throw new Error("storage locked"); });
  let chunks = 0;
  vi.stubGlobal("XMLHttpRequest", class {
    onerror?: () => void;
    open() {}
    setRequestHeader() {}
    send() { chunks++; this.onerror?.(); }
  });
  fetch.mockResolvedValueOnce(Response.json({ error: "expired" }, { status: 404 }))
    .mockResolvedValueOnce(Response.json(pending))
    .mockResolvedValueOnce(Response.json({ ...pending, offset: 4 }))
    .mockRejectedValueOnce(new Error("lost response"))
    .mockResolvedValueOnce(confirmed());
  await expect(send()).resolves.toEqual(complete);
  expect(JSON.parse(String(fetch.mock.calls[1][1]?.body))).toEqual({ filename: file.name, size: 4 });
  expect(chunks).toBe(1);
  expect(fetch.mock.calls.map(([, options]) => options?.method)).toEqual(["GET", "POST", "GET", "POST", "GET"]);
  expect(readLocal(key)).toBeNull();
});

test("unavailable storage keeps the active upload in memory through a retry", async () => {
  const { fetch, storage } = browser();
  storage.getItem.mockImplementation(() => { throw new Error("storage denied"); });
  storage.setItem.mockImplementation(() => { throw new Error("quota"); });
  fetch.mockResolvedValueOnce(Response.json({ ...pending, offset: 4 }))
    .mockRejectedValueOnce(new Error("offline"))
    .mockRejectedValueOnce(new Error("offline"))
    .mockResolvedValueOnce(confirmed());
  const status = vi.fn();
  await expect(send(status)).rejects.toThrow(/确认上传/);
  expect(status).toHaveBeenCalledWith(expect.stringContaining("刷新"));
  expect(readLocal(key)).toBe(id);
  await expect(send()).resolves.toEqual(complete);
  expect(fetch.mock.calls[3][1]?.method).toBe("GET");
  expect(readLocal(key)).toBeNull();
});

test("drafts are scoped by account, operation and work, with explicit unowned recovery", () => {
  const { storage } = browser();
  const author = draftKeys("author", "new");
  const guest = draftKeys(undefined, "new");
  saveLocal(guest.current, "guest");
  saveLocal(author.current, "author");
  expect(readLocal(draftKeys("other", "new").current)).toBeNull();
  expect(author.recoverable).toContain(guest.current);
  expect(author.recoverable).toContain("be-resource-draft:new:");
  expect(draftKeys("other", "new").recoverable).not.toContain(author.current);
  expect(draftKeys("author", "release", "a").current).not.toBe(draftKeys("author", "edit", "a").current);
  expect(draftKeys("author", "edit", "b").current).not.toBe(draftKeys("author", "edit", "a").current);
  storage.removeItem.mockImplementation(() => { throw new Error("disabled"); });
  expect(saveLocal(author.current, null)).toBe(false);
  expect(readLocal(author.current)).toBeNull();
  expect(readLocal(guest.current)).toBe("guest");
});
