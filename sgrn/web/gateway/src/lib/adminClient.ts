/**
 * Standalone-safe client for Gateway administration via Platform control plane.
 *
 * The Gateway web dashboard must remain independently deployable without
 * `sgrn/web/shared/`. When mounted behind Platform (Nginx `/sgrn/`), this
 * client uses the shared Bearer token to read/write config, schema, and
 * security policy scripts and trigger `SIGHUP` hot-reloads or restarts.
 * When running standalone, requests return graceful unavailability errors.
 */

export type AdminFileResult = {
  path: string;
  content: string;
};

export type AdminSaveResult = {
  saved?: boolean;
  restored?: boolean;
  reloaded?: boolean;
  requires_restart?: boolean;
  path?: string;
};

export type AdminResource = "policy" | "schema" | "config";

const TOKEN_KEYS = ["SGRN-TOKEN", "auth_token", "sgrn_auth_token", "token"];

export function readAuthToken(): string {
  for (const store of [sessionStorage, localStorage]) {
    for (const key of TOKEN_KEYS) {
      const value = store.getItem(key);
      if (value && value.trim()) return value.trim();
    }
  }
  const cookie = document.cookie
    .split(";")
    .map((part) => part.trim())
    .find((part) => part.startsWith("SGRN_SESSION="));
  if (cookie) {
    return decodeURIComponent(cookie.slice("SGRN_SESSION=".length));
  }
  return "";
}

export function isPlatformMounted(): boolean {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  return (
    base.startsWith("/gateway") ||
    window.location.pathname.startsWith("/sgrn/gateway")
  );
}

function authHeaders(token: string): Record<string, string> {
  const headers: Record<string, string> = {
    "Content-Type": "application/json",
  };
  if (token) headers.Authorization = `Bearer ${token}`;
  return headers;
}

async function requestJson<T>(
  path: string,
  token: string,
  init: RequestInit = {},
): Promise<T> {
  const res = await fetch(`/sgrn/api/v1/${path}`, {
    ...init,
    headers: { ...authHeaders(token), ...(init.headers ?? {}) },
  });
  const body = await res.json().catch(() => ({}));
  if (!res.ok) {
    throw new Error(body.detail ?? body.message ?? `HTTP ${res.status}`);
  }
  return body as T;
}

export type RuntimeFilesResponse = {
  config_path: string;
  schema_path: string;
  policy_path: string;
  config: string;
  schema: string;
  policy: string;
};

async function fetchGatewayRuntimeFiles(
  resource: AdminResource,
  token: string,
): Promise<AdminFileResult> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const url = `${base}/api/runtime/files`;
  const headers: Record<string, string> = {};
  if (token) headers.Authorization = `Bearer ${token}`;
  const res = await fetch(url, { headers });
  const body = (await res
    .json()
    .catch(() => ({}))) as Partial<RuntimeFilesResponse> & {
    error?: string;
    detail?: string;
  };
  if (!res.ok) {
    throw new Error(body.detail ?? body.error ?? `HTTP ${res.status}`);
  }
  const path =
    resource === "config"
      ? (body.config_path ?? "")
      : resource === "schema"
        ? (body.schema_path ?? "")
        : (body.policy_path ?? "");
  const content =
    resource === "config"
      ? (body.config ?? "")
      : resource === "schema"
        ? (body.schema ?? "")
        : (body.policy ?? "");
  if (!content) {
    throw new Error(`Gateway did not expose a ${resource} file`);
  }
  return { path, content };
}

export async function fetchAdminFile(
  resource: AdminResource,
  token: string,
): Promise<AdminFileResult> {
  try {
    if (resource === "config") {
      const data = await requestJson<{ path: string; config: unknown }>(
        "gateway/config",
        token,
      );
      return { path: data.path, content: JSON.stringify(data.config, null, 2) };
    }
    return await requestJson<AdminFileResult>(`gateway/${resource}`, token);
  } catch {
    // Fall back to the running gateway's own launched files so the UI still
    // shows config/schema/policy when Platform has no ~/.sgrn/gateway/ dir.
    return fetchGatewayRuntimeFiles(resource, token);
  }
}

async function saveGatewayRuntimeFile(
  resource: AdminResource,
  content: string,
  token: string,
): Promise<AdminSaveResult> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const res = await fetch(`${base}/api/runtime/files`, {
    method: "PUT",
    headers: authHeaders(token),
    body: JSON.stringify({ kind: resource, content }),
  });
  const body = (await res.json().catch(() => ({}))) as AdminSaveResult & {
    error?: string;
    detail?: string;
  };
  if (!res.ok) {
    throw new Error(body.detail ?? body.error ?? `HTTP ${res.status}`);
  }
  return body;
}

async function rollbackGatewayRuntimeFile(
  resource: AdminResource,
  token: string,
): Promise<AdminSaveResult> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const res = await fetch(`${base}/api/runtime/files/rollback`, {
    method: "POST",
    headers: authHeaders(token),
    body: JSON.stringify({ kind: resource }),
  });
  const body = (await res.json().catch(() => ({}))) as AdminSaveResult & {
    error?: string;
    detail?: string;
  };
  if (!res.ok) {
    throw new Error(body.detail ?? body.error ?? `HTTP ${res.status}`);
  }
  return body;
}

export async function saveAdminFile(
  resource: AdminResource,
  content: string,
  token: string,
): Promise<AdminSaveResult> {
  try {
    const body =
      resource === "config" ? { config: JSON.parse(content) } : { content };
    return await requestJson<AdminSaveResult>(`gateway/${resource}`, token, {
      method: "PUT",
      body: JSON.stringify(body),
    });
  } catch {
    return saveGatewayRuntimeFile(resource, content, token);
  }
}

export async function rollbackAdminFile(
  resource: AdminResource,
  token: string,
): Promise<AdminSaveResult> {
  try {
    return await requestJson<AdminSaveResult>(
      `gateway/${resource}/rollback`,
      token,
      {
        method: "POST",
      },
    );
  } catch {
    return rollbackGatewayRuntimeFile(resource, token);
  }
}

export type IdentityInfo = {
  provider: string;
  authenticated: boolean;
  email?: string;
  admin_level?: number;
  is_platform_admin?: boolean;
};

export async function fetchIdentityInfo(
  token: string,
): Promise<IdentityInfo | null> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  try {
    const headers: Record<string, string> = {};
    if (token) headers.Authorization = `Bearer ${token}`;
    const res = await fetch(`${base}/api/identity/me`, { headers });
    if (!res.ok) return null;
    return (await res.json()) as IdentityInfo;
  } catch {
    return null;
  }
}

export function isAdminIdentity(info: IdentityInfo | null): boolean {
  // In standalone local mode (no external identity provider), allow local admin.
  if (!info || info.provider === "local") return true;
  if (!info.authenticated) return false;
  return info.is_platform_admin === true || (info.admin_level ?? 0) >= 3;
}

// ── Independent Gateway Accounts & Path Visibility (SQLite) ─────────────────

export type GatewayUser = {
  id: number;
  username: string;
  role: "admin" | "operator" | "viewer";
  source: "local" | "datastore";
  created_at: number;
};

export type GatewayPathRule = {
  id: number;
  path_prefix: string;
  visibility: "public" | "private";
  user_id: number;
  access: "read" | "write";
  created_at: number;
};

export type GatewayAuthStatus = {
  initialized: boolean;
  db_available: boolean;
  authenticated: boolean;
  user?: GatewayUser;
};

const GW_LOCAL_TOKEN_KEY = "sgrn_gateway_local_token";

export function readGatewayLocalToken(): string {
  return (
    sessionStorage.getItem(GW_LOCAL_TOKEN_KEY) ??
    localStorage.getItem(GW_LOCAL_TOKEN_KEY) ??
    ""
  );
}

export function saveGatewayLocalToken(token: string): void {
  if (token) {
    sessionStorage.setItem(GW_LOCAL_TOKEN_KEY, token);
  } else {
    sessionStorage.removeItem(GW_LOCAL_TOKEN_KEY);
    localStorage.removeItem(GW_LOCAL_TOKEN_KEY);
  }
}

async function gwApi<T>(
  path: string,
  token: string,
  init: RequestInit = {},
): Promise<T> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const headers: Record<string, string> = {
    "Content-Type": "application/json",
  };
  if (token) headers.Authorization = `Bearer ${token}`;
  const res = await fetch(`${base}/api/gateway/${path}`, {
    ...init,
    headers: { ...headers, ...(init.headers ?? {}) },
  });
  const body = await res.json().catch(() => ({}));
  if (!res.ok) {
    throw new Error(
      (body as { error?: string; detail?: string }).error ??
        (body as { detail?: string }).detail ??
        `HTTP ${res.status}`,
    );
  }
  return body as T;
}

export function fetchGatewayAuthMe(token: string): Promise<GatewayAuthStatus> {
  return gwApi<GatewayAuthStatus>("auth/me", token);
}

export function bootstrapGatewayAdmin(
  username: string,
  password: string,
): Promise<{ token: string; user: GatewayUser }> {
  return gwApi("auth/bootstrap", "", {
    method: "POST",
    body: JSON.stringify({ username, password }),
  });
}

export function loginGatewayLocal(
  username: string,
  password: string,
): Promise<{ token: string; user: GatewayUser }> {
  return gwApi("auth/login", "", {
    method: "POST",
    body: JSON.stringify({ username, password }),
  });
}

export function logoutGatewayLocal(token: string): Promise<unknown> {
  return gwApi("auth/logout", token, { method: "POST" });
}

export async function listGatewayUsers(token: string): Promise<GatewayUser[]> {
  const data = await gwApi<{ users: GatewayUser[] }>("users", token);
  return data.users ?? [];
}

export function createGatewayUser(
  payload: {
    username: string;
    password: string;
    role: "admin" | "operator" | "viewer";
    source?: "local" | "datastore";
  },
  token: string,
): Promise<GatewayUser> {
  return gwApi<GatewayUser>("users", token, {
    method: "POST",
    body: JSON.stringify(payload),
  });
}

export function deleteGatewayUser(id: number, token: string): Promise<unknown> {
  return gwApi(`users/${id}`, token, { method: "DELETE" });
}

export async function listGatewayPathRules(
  token: string,
): Promise<GatewayPathRule[]> {
  const data = await gwApi<{ rules: GatewayPathRule[] }>("path-rules", token);
  return data.rules ?? [];
}

export function createGatewayPathRule(
  payload: {
    path_prefix: string;
    visibility: "public" | "private";
    user_id: number;
    access: "read" | "write";
  },
  token: string,
): Promise<GatewayPathRule> {
  return gwApi<GatewayPathRule>("path-rules", token, {
    method: "POST",
    body: JSON.stringify(payload),
  });
}

export function deleteGatewayPathRule(
  id: number,
  token: string,
): Promise<unknown> {
  return gwApi(`path-rules/${id}`, token, { method: "DELETE" });
}

export async function triggerGatewayAction(
  action: "reload" | "restart",
  token: string,
): Promise<unknown> {
  return requestJson(`gateway/${action}`, token, { method: "POST" });
}
