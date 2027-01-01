// Browser storage is optional. Keep unsaved values and deletion markers alive
// on this page if the browser blocks access or the quota is exhausted.
const volatile = new Map<string, string | null>();

export function readLocal(key: string): string | null {
  if (volatile.has(key)) return volatile.get(key) ?? null;
  try { return localStorage.getItem(key); } catch { return null; }
}

export function saveLocal(key: string, value: string | null): boolean {
  try {
    if (value === null) localStorage.removeItem(key);
    else localStorage.setItem(key, value);
    volatile.delete(key);
    return true;
  } catch {
    volatile.set(key, value);
    return false;
  }
}

export function draftKeys(account: string | undefined, mode: "edit" | "release" | "new", id = "") {
  const prefix = "be-resource-draft:";
  const slot = `${mode}:${id}`;
  const anonymous = `${prefix}guest:${slot}`;
  return {
    current: account ? `${prefix}account:${encodeURIComponent(account)}:${slot}` : anonymous,
    // Old keys had no owner. Never display their contents without an explicit choice.
    recoverable: [...(account ? [anonymous] : []), prefix + slot],
  };
}
