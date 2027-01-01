// Reading the leaderboard from object storage.
//
// The board objects live in a public bucket behind a CDN, but the bucket sends
// no `access-control-allow-origin`, so a cross-origin `fetch` from the Toy page
// is blocked outright. A classic <script> load is not a CORS request at all —
// it sends no `Origin` — so that is how the data comes in. The objects are
// written as `__be("<key>", <json>);` by the backend.
//
// The point of going around the cloud function is cost: in this environment the
// database bills for being awake and function egress is the priciest line on
// the price list, while a CDN read is neither.

// A retry can outlive a timed-out script, and the two scripts use the same key.
// The JSONP body runs synchronously inside its own classic script.
const pending = new WeakMap<Element, { key: string; receive: (value: unknown) => void }>();

declare global {
  interface Window {
    __be?: (key: string, value: unknown) => void;
  }
}

function ensureCallback() {
  if (typeof window === "undefined" || window.__be) return;
  window.__be = (key, value) => {
    const script = document.currentScript;
    const request = script && pending.get(script);
    if (request && request.key === key) request.receive(value);
  };
}

export interface JsonpOptions {
  /** Cache-bust granularity in ms; the query is bucketed so the CDN can still work. */
  freshness?: number;
  timeoutMs?: number;
}

/**
 * Only an explicit null payload denotes absence. The script error event
 * cannot distinguish a missing file from an interrupted connection.
 */
export function loadJsonp<T>(base: string, key: string, options: JsonpOptions = {}): Promise<T | null> {
  const { freshness = 30_000, timeoutMs = 12_000 } = options;
  if (!base) return Promise.reject(new Error("尚未配置排行榜存储地址"));
  if (typeof document === "undefined" || typeof window === "undefined")
    return Promise.reject(new Error("当前环境无法读取排行榜"));
  ensureCallback();

  return new Promise<T | null>((resolve, reject) => {
    let settled = false;
    const finish = (value: T | null, error?: Error) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      script.remove();
      pending.delete(script);
      if (error) reject(error);
      else resolve(value);
    };
    const script = document.createElement("script");
    pending.set(script, {
      key,
      receive: (value) => value === undefined
        ? finish(null, new Error("存储返回的内容无效，请重试"))
        : finish(value as T | null),
    });
    script.src = `${base}/${key}.js?t=${Math.floor(Date.now() / freshness)}`;
    script.async = true;
    script.addEventListener("error", () => finish(null, new Error("未取得排行榜或分享数据，请检查网络后重试")));
    script.addEventListener("load", () => finish(null, new Error("存储返回的内容无效，请重试")));
    const timer = setTimeout(() => finish(null, new Error("读取超时，请重试")), timeoutMs);
    try { document.head.appendChild(script); }
    catch { finish(null, new Error("无法请求排行榜或分享数据，请重试")); }
  });
}
