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
    .map((t_part) => t_part.trim())
    .find((t_part) => t_part.startsWith("SGRN_SESSION="));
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

function authHeaders(t_token: string): Record<string, string> {
  const headers: Record<string, string> = {
    "Content-Type": "application/json",
  };
  if (t_token) headers.Authorization = `Bearer ${t_token}`;
  return headers;
}

async function requestJson<T>(
  t_path: string,
  t_token: string,
  t_init: RequestInit = {},
): Promise<T> {
  const res = await fetch(`/sgrn/api/v1/${t_path}`, {
    ...t_init,
    headers: { ...authHeaders(t_token), ...(t_init.headers ?? {}) },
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
  t_resource: AdminResource,
  t_token: string,
): Promise<AdminFileResult> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const url = `${base}/api/runtime/files`;
  const headers: Record<string, string> = {};
  if (t_token) headers.Authorization = `Bearer ${t_token}`;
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
    t_resource === "config"
      ? (body.config_path ?? "")
      : t_resource === "schema"
        ? (body.schema_path ?? "")
        : (body.policy_path ?? "");
  const content =
    t_resource === "config"
      ? (body.config ?? "")
      : t_resource === "schema"
        ? (body.schema ?? "")
        : (body.policy ?? "");
  if (!content) {
    throw new Error(`Gateway did not expose a ${t_resource} file`);
  }
  return { path, content };
}

export async function fetchAdminFile(
  t_resource: AdminResource,
  t_token: string,
): Promise<AdminFileResult> {
  try {
    if (t_resource === "config") {
      const data = await requestJson<{ path: string; config: unknown }>(
        "gateway/config",
        t_token,
      );
      return { path: data.path, content: JSON.stringify(data.config, null, 2) };
    }
    return await requestJson<AdminFileResult>(`gateway/${t_resource}`, t_token);
  } catch {
    // Fall back to the running gateway's own launched files so the UI still
    // shows config/schema/policy when Platform has no ~/.sgrn/gateway/ dir.
    return fetchGatewayRuntimeFiles(t_resource, t_token);
  }
}

async function saveGatewayRuntimeFile(
  t_resource: AdminResource,
  t_content: string,
  t_token: string,
): Promise<AdminSaveResult> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const res = await fetch(`${base}/api/runtime/files`, {
    method: "PUT",
    headers: authHeaders(t_token),
    body: JSON.stringify({ kind: t_resource, content: t_content }),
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
  t_resource: AdminResource,
  t_token: string,
): Promise<AdminSaveResult> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const res = await fetch(`${base}/api/runtime/files/rollback`, {
    method: "POST",
    headers: authHeaders(t_token),
    body: JSON.stringify({ kind: t_resource }),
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
  t_resource: AdminResource,
  t_content: string,
  t_token: string,
): Promise<AdminSaveResult> {
  try {
    const body =
      t_resource === "config"
        ? { config: JSON.parse(t_content) }
        : { content: t_content };
    return await requestJson<AdminSaveResult>(
      `gateway/${t_resource}`,
      t_token,
      {
        method: "PUT",
        body: JSON.stringify(body),
      },
    );
  } catch {
    return saveGatewayRuntimeFile(t_resource, t_content, t_token);
  }
}

export async function rollbackAdminFile(
  t_resource: AdminResource,
  t_token: string,
): Promise<AdminSaveResult> {
  try {
    return await requestJson<AdminSaveResult>(
      `gateway/${t_resource}/rollback`,
      t_token,
      {
        method: "POST",
      },
    );
  } catch {
    return rollbackGatewayRuntimeFile(t_resource, t_token);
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
  t_token: string,
): Promise<IdentityInfo | null> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  try {
    const headers: Record<string, string> = {};
    if (t_token) headers.Authorization = `Bearer ${t_token}`;
    const res = await fetch(`${base}/api/identity/me`, { headers });
    if (!res.ok) return null;
    return (await res.json()) as IdentityInfo;
  } catch {
    return null;
  }
}

export function isAdminIdentity(t_info: IdentityInfo | null): boolean {
  // In standalone local mode (no external identity provider), allow local admin.
  if (!t_info || t_info.provider === "local") return true;
  if (!t_info.authenticated) return false;
  return t_info.is_platform_admin === true || (t_info.admin_level ?? 0) >= 3;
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

export function saveGatewayLocalToken(t_token: string): void {
  if (t_token) {
    sessionStorage.setItem(GW_LOCAL_TOKEN_KEY, t_token);
  } else {
    sessionStorage.removeItem(GW_LOCAL_TOKEN_KEY);
    localStorage.removeItem(GW_LOCAL_TOKEN_KEY);
  }
}

async function gwApi<T>(
  t_path: string,
  t_token: string,
  t_init: RequestInit = {},
): Promise<T> {
  const base =
    (window as unknown as { __SGRN_BASE__?: string }).__SGRN_BASE__ ?? "";
  const headers: Record<string, string> = {
    "Content-Type": "application/json",
  };
  if (t_token) headers.Authorization = `Bearer ${t_token}`;
  const res = await fetch(`${base}/api/gateway/${t_path}`, {
    ...t_init,
    headers: { ...headers, ...(t_init.headers ?? {}) },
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

export function fetchGatewayAuthMe(
  t_token: string,
): Promise<GatewayAuthStatus> {
  return gwApi<GatewayAuthStatus>("auth/me", t_token);
}

export function bootstrapGatewayAdmin(
  t_username: string,
  t_password: string,
): Promise<{ token: string; user: GatewayUser }> {
  return gwApi("auth/bootstrap", "", {
    method: "POST",
    body: JSON.stringify({ username: t_username, password: t_password }),
  });
}

export function loginGatewayLocal(
  t_username: string,
  t_password: string,
): Promise<{ token: string; user: GatewayUser }> {
  return gwApi("auth/login", "", {
    method: "POST",
    body: JSON.stringify({ username: t_username, password: t_password }),
  });
}

export function logoutGatewayLocal(t_token: string): Promise<unknown> {
  return gwApi("auth/logout", t_token, { method: "POST" });
}

export async function listGatewayUsers(
  t_token: string,
): Promise<GatewayUser[]> {
  const data = await gwApi<{ users: GatewayUser[] }>("users", t_token);
  return data.users ?? [];
}

export function createGatewayUser(
  t_payload: {
    username: string;
    password: string;
    role: "admin" | "operator" | "viewer";
    source?: "local" | "datastore";
  },
  t_token: string,
): Promise<GatewayUser> {
  return gwApi<GatewayUser>("users", t_token, {
    method: "POST",
    body: JSON.stringify(t_payload),
  });
}

export function deleteGatewayUser(
  t_id: number,
  t_token: string,
): Promise<unknown> {
  return gwApi(`users/${t_id}`, t_token, { method: "DELETE" });
}

export async function listGatewayPathRules(
  t_token: string,
): Promise<GatewayPathRule[]> {
  const data = await gwApi<{ rules: GatewayPathRule[] }>("path-rules", t_token);
  return data.rules ?? [];
}

export function createGatewayPathRule(
  t_payload: {
    path_prefix: string;
    visibility: "public" | "private";
    user_id: number;
    access: "read" | "write";
  },
  t_token: string,
): Promise<GatewayPathRule> {
  return gwApi<GatewayPathRule>("path-rules", t_token, {
    method: "POST",
    body: JSON.stringify(t_payload),
  });
}

export function deleteGatewayPathRule(
  t_id: number,
  t_token: string,
): Promise<unknown> {
  return gwApi(`path-rules/${t_id}`, t_token, { method: "DELETE" });
}

export async function triggerGatewayAction(
  t_action: "reload" | "restart",
  t_token: string,
): Promise<unknown> {
  return requestJson(`gateway/${t_action}`, t_token, { method: "POST" });
}
