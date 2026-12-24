export interface User { id: string; login: string; avatar: string; profile_url: string }
export interface Upload { id: string; url: string; filename: string; size: number }
export interface SocialStats { likes: number; comments: number; liked: boolean }
export interface Comment { id: string; body: string; created_at: number; author: User; canDelete: boolean; authorBanned?: boolean; canBan?: boolean }
export interface CommentPage { items: Comment[]; total: number; page: number; pages: number }
export interface Release { id: string; number: number; url: string; version: string; notes: string; created_at: number; file: Upload | null }
export interface Resource {
  id: string; name: string; type: string; target_ids: string[]; thumbnail: string; description: string; cover: string;
  created_at: number; updated_at: number; author: User; latest: Release;
  releases?: Release[]; images: Upload[]; cover_link: string; likes: number; comments: number; downloads: number; liked: boolean;
  visibility: 'public' | 'author-hidden' | 'admin-hidden'; author_hidden: boolean; admin_hidden: boolean; hide_reason: string;
  authorBanned?: boolean; authorBanReason?: string; canBanAuthor?: boolean;
}
export interface AdminUser {
  id: string; login: string; avatar: string; profile_url: string; github_id: string;
  is_admin: boolean; banned: boolean; banned_at: number | null; ban_reason: string;
  works_count: number; comments_count: number;
}
export interface AdminUserPage { items: AdminUser[]; total: number; bannedTotal: number; page: number; pages: number }
export interface Session { user: User | null; csrf: string; githubEnabled: boolean; emailEnabled: boolean; email: string; isAdmin: boolean; canUploadFiles: boolean; uploadLimits?: { imageBytes: number; fileBytes: number; imagesPerWork: number } }
export interface Catalog { items: Resource[]; counts: Record<string, number>; total: number; page: number; pages: number }
export interface Draft { name: string; type: string; target_ids: string[]; url: string; version: string; cover: string; description: string; notes: string; file_id: string; image_ids: string[] }
export const blankDraft = (): Draft => ({ name: "", type: "", target_ids: [], url: "", version: "", cover: "", description: "", notes: "", file_id: "", image_ids: [] });
export const base = import.meta.env.BASE_URL;
export class ApiError extends Error {
  constructor(message: string, public readonly details: { visibility?: string; reason?: string } = {}) { super(message); }
}

export async function request<T>(path: string, init?: RequestInit): Promise<T> {
  let response: Response;
  try { response = await fetch(`${base}api/${path}`, { credentials: "same-origin", ...init }); }
  catch { throw new Error("网络连接失败，请检查网络后重试。"); }
  let result;
  try { result = await response.json(); }
  catch { throw new Error("服务响应异常，请稍后重试。"); }
  if (!response.ok) throw new ApiError(result.error || "请求失败，请稍后重试。", result);
  return result as T;
}

export async function authRequest<T>(path: string, init?: RequestInit): Promise<T> {
  let response: Response;
  try { response = await fetch(`${base}auth/${path}`, { credentials: "same-origin", ...init }); }
  catch { throw new Error("网络连接失败，请检查网络后重试。"); }
  let result;
  try { result = await response.json(); }
  catch { throw new Error("服务响应异常，请稍后重试。"); }
  if (!response.ok) throw new ApiError(result.error || "请求失败，请稍后重试。", result);
  return result as T;
}

export function write<T>(path: string, method: string, body: unknown, csrf: string) {
  return request<T>(path, { method, headers: { "Content-Type": "application/json", "X-CSRF-Token": csrf }, body: JSON.stringify(body) });
}

export function updateProfile(body: { login: string; avatar: string }, csrf: string) {
  return write<Session>("profile", "PUT", body, csrf);
}

async function resumableFileUpload(file: File, csrf: string, onProgress: (value: number) => void, onStatus?: (value: string) => void): Promise<Upload> {
  type UploadSession = { id: string; offset: number; size: number; chunkSize: number };
  const jsonRequest = async <T,>(path: string, method: string, body?: unknown): Promise<T> => {
    const response = await fetch(`${base}api/${path}`, { method, credentials: "same-origin", headers: { "X-CSRF-Token": csrf, ...(body === undefined ? {} : { "Content-Type": "application/json" }) }, ...(body === undefined ? {} : { body: JSON.stringify(body) }), signal: AbortSignal.timeout(30000) });
    const result = await response.json().catch(() => ({}));
    if (!response.ok) throw Object.assign(new Error(result.error || "上传请求失败。"), { status: response.status });
    return result as T;
  };
  const resumeKey = `endfield-upload:${encodeURIComponent(file.name)}:${file.size}:${file.lastModified}`;
  let session: UploadSession | undefined;
  const previousId = localStorage.getItem(resumeKey);
  if (previousId) {
    try { session = await jsonRequest<UploadSession>(`uploads/sessions/${previousId}`, "GET"); }
    catch { localStorage.removeItem(resumeKey); }
  }
  if (!session) {
    session = await jsonRequest<UploadSession>("uploads/sessions", "POST", { filename: file.name, size: file.size });
    localStorage.setItem(resumeKey, session.id);
  }
  let offset = session.offset, failures = 0;
  onStatus?.(""); onProgress(0);
  while (offset < file.size) {
    const end = Math.min(offset + session.chunkSize, file.size), chunk = file.slice(offset, end);
    try {
      await new Promise<void>((resolve, reject) => {
        const xhr = new XMLHttpRequest(); xhr.open("PATCH", `${base}api/uploads/sessions/${session.id}`); xhr.timeout = 900000;
        xhr.setRequestHeader("Content-Type", "application/offset+octet-stream"); xhr.setRequestHeader("X-CSRF-Token", csrf); xhr.setRequestHeader("Upload-Offset", String(offset));
        xhr.onload = () => xhr.status >= 200 && xhr.status < 300 ? resolve() : reject(Object.assign(new Error("分片未被服务器确认。"), { status: xhr.status }));
        xhr.onerror = xhr.ontimeout = () => reject(new Error("网络暂时中断。")); xhr.send(chunk);
      });
      const confirmed = await jsonRequest<UploadSession>(`uploads/sessions/${session.id}`, "GET");
      offset = confirmed.offset; failures = 0; onStatus?.(""); onProgress(Math.floor(offset / file.size * 100));
    } catch (error) {
      // A response can be lost after the server has saved the chunk. Query its
      // committed offset before retrying so bytes are never appended twice.
      try {
        const confirmed = await jsonRequest<UploadSession>(`uploads/sessions/${session.id}`, "GET");
        if (confirmed.offset > offset) { offset = confirmed.offset; failures = 0; onProgress(Math.floor(offset / file.size * 100)); continue; }
      } catch { /* Keep the same session and retry after the backoff. */ }
      if ((error as { status?: number }).status === 403 || (error as { status?: number }).status === 413) throw error;
      failures++;
      if (failures > 8) throw new Error("网络持续不稳定，已保留上传进度；请稍后重新选择同一文件继续上传。");
      onStatus?.("网络不稳，正在查询进度并重试…");
      await new Promise(resolve => setTimeout(resolve, Math.min(30000, 1000 * 2 ** (failures - 1))));
    }
  }
  onStatus?.("分片已全部确认，正在完成文件…");
  const result = await jsonRequest<Upload>(`uploads/sessions/${session.id}/complete`, "POST");
  localStorage.removeItem(resumeKey); onProgress(100); onStatus?.(""); return result;
}

export function upload(file: File, kind: "image" | "file", csrf: string, onProgress: (value: number) => void, onStatus?: (value: string) => void): Promise<Upload> {
  if (kind === "file") return resumableFileUpload(file, csrf, onProgress, onStatus);
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open("POST", `${base}api/uploads?kind=${kind}`); xhr.timeout = 900000;
    xhr.setRequestHeader("Content-Type", "application/octet-stream"); xhr.setRequestHeader("X-CSRF-Token", csrf); xhr.setRequestHeader("X-Upload-Name", encodeURIComponent(file.name));
    xhr.upload.onprogress = event => { if (event.lengthComputable) onProgress(Math.round(event.loaded / event.total * 100)); };
    xhr.onerror = xhr.ontimeout = () => reject(new Error("上传失败，请检查网络后重试。"));
    xhr.onload = () => { try { const result = JSON.parse(xhr.responseText); if (xhr.status < 200 || xhr.status >= 300) reject(new Error(result.error || "上传失败，请检查网络后重试。")); else resolve(result); } catch { reject(new Error("服务响应异常，请稍后重试。")); } };
    xhr.send(file);
  });
}
