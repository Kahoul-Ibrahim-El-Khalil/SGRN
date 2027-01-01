import type { SgrnResult } from "@sgrn/types";
import { ErrorScope } from "@sgrn/types";

export { JSON_CONTENT_TYPE, jsonBody, rawJson } from "./wire";
export type { RawJsonString } from "./wire";

export interface BrowserApiOptions {
  tokenStorageKey?: string;
  credentials?: RequestCredentials;
  onUnauthorized?: (response: Response) => void;
}

const default_options: Required<Omit<BrowserApiOptions, "onUnauthorized">> = {
  tokenStorageKey: "SGRN-TOKEN",
  credentials: "include",
};

export async function authenticatedFetch(
  t_url: string,
  t_http_options: RequestInit = {},
  t_options: BrowserApiOptions = {},
): Promise<Response> {
  const options = { ...default_options, ...t_options };
  // SGRN dashboards share one browser session. Prefer the active tab token,
  // then the persisted token, and finally the platform session cookie so a
  // dashboard opened from /sgrn/ does not ask the operator to sign in again.
  const stored_token =
    sessionStorage.getItem(options.tokenStorageKey) ||
    localStorage.getItem(options.tokenStorageKey);
  const cookie_token = document.cookie
    .split(";")
    .map((t_part) => t_part.trim())
    .find((t_part) => t_part.startsWith("SGRN_SESSION="))
    ?.slice("SGRN_SESSION=".length);
  const token =
    stored_token || (cookie_token ? decodeURIComponent(cookie_token) : null);
  const headers = new Headers(t_http_options.headers || {});

  if (token) {
    headers.set("Authorization", `Bearer ${token}`);
  }

  if (!headers.has("Accept")) {
    // The browser client speaks JSON exclusively. The server still negotiates
    // JSON / MessagePack / BEVE for non-browser (C++) clients.
    headers.set("Accept", "application/json");
  }

  const response = await fetch(t_url, {
    ...t_http_options,
    headers,
    credentials: options.credentials,
  });

  if (response.status === 401) {
    sessionStorage.removeItem(options.tokenStorageKey);
    localStorage.removeItem(options.tokenStorageKey);
    options.onUnauthorized?.(response);
  }

  return response;
}

export async function processResponse<T>(
  t_response: Response,
): Promise<SgrnResult<T>> {
  const content_type = t_response.headers.get("Content-Type") || "";

  if ([502, 503, 504].includes(t_response.status)) {
    return {
      error: `Server is currently unavailable (${t_response.status}: ${t_response.statusText})`,
      scope: ErrorScope.Network,
    };
  }

  try {
    // 204/205 and any empty 2xx body carry no payload: the operation succeeded
    // but there is nothing to decode. Treat them as success with no data.
    if (t_response.status === 204 || t_response.status === 205) {
      return { data: undefined as T };
    }

    if (content_type.includes("application/json")) {
      const text = await t_response.text();
      if (!text) {
        return t_response.ok
          ? { data: undefined as T }
          : {
              error: `HTTP Error ${t_response.status}`,
              scope: ErrorScope.Unknown,
            };
      }
      const data = JSON.parse(text) as {
        error?: string;
        scope?: ErrorScope;
      } & T;
      if (t_response.ok) return { data: data as T };

      return {
        error: data?.error || `HTTP Error ${t_response.status}`,
        scope: data?.scope || ErrorScope.Unknown,
      };
    }

    // The browser client asks for JSON exclusively, so anything else is a
    // server-side contract violation (or an empty successful body).
    const text = await t_response.text();
    if (!text) {
      return t_response.ok
        ? { data: undefined as T }
        : {
            error: `HTTP Error ${t_response.status}`,
            scope: ErrorScope.Unknown,
          };
    }
    return {
      error: t_response.ok
        ? `Expected a JSON response but received ${content_type || "an unknown format"}`
        : text.slice(0, 100),
      scope: t_response.ok ? ErrorScope.Runtime : ErrorScope.Unknown,
    };
  } catch (t_error) {
    return {
      error: `Communication Error: ${t_error instanceof Error ? t_error.message : String(t_error)}`,
      scope: ErrorScope.Network,
    };
  }
}

export const AdminBackendApiEndpoints = {
  REGISTER_USER: "/api/v1/admin/users/register",
  LIST_USERS: "/api/v1/admin/users",
  REGISTER_AUTOMATED_SERVICE: "/api/v1/admin/automated-services/register",
  LIST_AUTOMATED_SERVICES: "/api/v1/automated-services",
  UPDATE_AUTOMATED_SERVICE_METADATA: (t_id: number) =>
    `/api/v1/admin/automated-services/${t_id}/metadata`,
  AUTOMATED_SERVICE_ITEM: (t_id: number) =>
    `/api/v1/admin/automated-services/${t_id}`,
  AUTOMATED_SERVICE_STATUS: (t_id: number) =>
    `/api/v1/admin/automated-services/${t_id}/status`,
  ROTATE_AUTOMATED_SERVICE_TOKEN:
    "/api/v1/admin/automated-services/rotate-token",
  STORAGE_OVERVIEW: "/api/v1/admin/storage/overview",
  STORAGE_ORPHANS: "/api/v1/admin/storage/orphans",
  STORAGE_PURGE_ORPHANS: "/api/v1/admin/storage/orphans/purge",
  STORAGE_SEARCH: "/api/v1/admin/storage/search",
  SYSTEM_CONFIG: "/api/v1/admin/system/config",
  STORAGE_FORMATS: "/api/v1/admin/storage/formats",
  QUOTAS: "/api/v1/admin/quotas",
  ROLES: "/api/v1/admin/roles",
  ROLES_ITEM: (t_id: number) => `/api/v1/admin/roles/${t_id}`,
  ROLES_ASSIGN: "/api/v1/admin/roles/assign",
  ROLES_REVOKE: "/api/v1/admin/roles/revoke",
  AUDIT_LOGS: "/api/v1/admin/audit-logs",
  AUDIT_VERIFY: "/api/v1/admin/audit-logs/verify",
  ROLE_ASSIGNMENTS: "/api/v1/admin/roles/assignments",
  QUOTAS_DOMAIN: (t_id: number) => `/api/v1/admin/quotas/domain/${t_id}`,
  DOMAINS: "/api/v1/admin/domains",
  DOMAIN_ITEM: (t_id: number) => `/api/v1/admin/domains/${t_id}`,
  DOMAIN_RENAME: (t_id: number) => `/api/v1/admin/domains/${t_id}/rename`,
  DOMAIN_MOVE: (t_id: number) => `/api/v1/admin/domains/${t_id}/move`,
  ACCOUNT_ADMIN: "/api/v1/admin/users/register",
  ACCOUNTS: "/api/v1/admin/users",
  ACCOUNT_ITEM: (t_id: number) => `/api/v1/admin/users/${t_id}`,
  ACCOUNT_STATUS: (t_id: number) => `/api/v1/admin/users/${t_id}/status`,
  ACCOUNT_PASSWORD: (t_id: number) => `/api/v1/admin/users/${t_id}/password`,
  QUOTAS_ORG: "/api/v1/admin/quotas/organisation",
  ORGANISATIONS: "/api/v1/admin/organisations",
  QUOTAS_USER: (t_id: number) => `/api/v1/admin/quotas/user/${t_id}`,
  QUOTAS_SERVICE: (t_id: number) => `/api/v1/admin/quotas/service/${t_id}`,
  PERMISSIONS: "/api/v1/admin/permissions",
  ANALYTICS_OVERVIEW: "/api/v1/admin/analytics/overview",
  ANALYTICS_BREAKDOWN: "/api/v1/admin/analytics/breakdown",
  INDEXING_JOBS: "/api/v1/admin/indexing/jobs",
  INDEXING_EVENTS: "/api/v1/admin/indexing/events",
  METAPROBE_SESSIONS: "/api/v1/admin/metaprobe/sessions",
  METAPROBE_SESSION_ITEM: (t_token: string) =>
    `/api/v1/admin/metaprobe/sessions/${encodeURIComponent(t_token)}`,
  WEBHOOKS: "/api/v1/admin/webhooks",
  WEBHOOK_ITEM: (t_id: number) => `/api/v1/admin/webhooks/${t_id}`,
} as const;

export const SessionBackendApiEndpoints = {
  SIGN_IN: "/api/v1/auth/user/signin",
  SIGN_OUT: "/api/v1/auth/user/signout",
  UPDATE_PASSWORD: "/api/v1/auth/user/password",
} as const;

export const QueryListBackendApiEndpoints = {
  LIST_ORGANISATIONS: "/api/v1/query/organisations",
  LIST_STATUSES: "/api/v1/query/statuses",
  LIST_DOMAINS: "/api/v1/domains",
  QUERY_USER_INFO: "/api/v1/query/user/info",
  UPDATE_USER_INFO: "/api/v1/query/user/info",
} as const;

export const StorageBackendApiEndpoints = {
  UPLOAD: "/api/v1/storage/files",
  DOWNLOAD: "/api/v1/storage/files",
  DELETE: "/api/v1/storage/drive/delete",
  UPLOAD_INIT: "/api/v1/storage/upload/init",
  UPLOAD_CHUNK: "/api/v1/storage/upload/chunk",
  UPLOAD_STATUS: "/api/v1/storage/upload/status",
  UPLOAD_COMPLETE: "/api/v1/storage/upload/complete",
  UPLOAD_ABORT: "/api/v1/storage/upload/abort",
  CONSTRAINTS: "/api/v1/storage/info",
  GET_STATS: "/api/v1/storage/stats",
  FILES_METADATA: "/api/v1/storage/files/metadata",
  VERSIONS: "/api/v1/storage/files/versions",
  DRIVE_LIST: "/api/v1/storage/drive/list",
  DRIVE_MKDIR: "/api/v1/storage/drive/mkdir",
  DRIVE_MOVE: "/api/v1/storage/drive/move",
  DRIVE_DELETE: "/api/v1/storage/drive/delete",
  DRIVE_ZIP: "/api/v1/storage/drive/zip",
  DRIVE_BULK: "/api/v1/storage/drive/bulk",
  PATH_BASE: "/api/v1/storage/files",
  INDEXING_BOOTSTRAP: "/api/v1/indexing/bootstrap",
  INDEXING_INDEX: "/api/v1/indexing/index",
  INDEXING_PENDING: "/api/v1/indexing/pending",
  INDEXING_STATUS: "/api/v1/indexing/status",
  INDEXING_DOCUMENT: "/api/v1/indexing/document",
  SEARCH: "/api/v1/search",
  SEARCH_DOCUMENT: "/api/v1/search/document",
  SEARCH_DOCUMENT_FILE: "/api/v1/search/document/file",
  SEARCH_CHUNK: "/api/v1/search/chunk",
  SEARCH_EXPORT_AUDIT: "/api/v1/search/export/audit",
} as const;
