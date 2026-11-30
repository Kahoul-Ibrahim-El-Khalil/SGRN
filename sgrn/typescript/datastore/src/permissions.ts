import { AdminBackendApiEndpoints } from "./web";
import { authenticatedFetch, processResponse } from "./web";
import { jsonBody } from "./wire";
import type { GrantPermissionRequest } from "./requests";
import type { SgrnResult } from "@sgrn/types";
import { ErrorScope } from "@sgrn/types";

export interface DomainPermission {
  id: number;
  user_id: number;
  email: string;
  organisation: string;
  domain: string;
  allowed_subpath: string;
  can_read: boolean;
  can_write: boolean;
  can_delete: boolean;
  can_index: boolean;
  can_search: boolean;
  note?: string;
}

export interface PermissionsList {
  permissions: DomainPermission[];
  count: number;
}

export interface RevokeResult {
  revoked: string;
  warning?: string;
}

async function request<T>(
  t_url: string,
  t_init?: RequestInit,
): Promise<SgrnResult<T>> {
  try {
    const res = await authenticatedFetch(t_url, t_init);
    return await processResponse<T>(res);
  } catch (e) {
    return {
      error: `Permissions request failed: ${e instanceof Error ? e.message : String(e)}`,
      scope: ErrorScope.Network,
    };
  }
}

export function fetchPermissions(
  t_params: {
    user_id?: string;
    email?: string;
    domain?: string;
    organisation?: string;
  } = {},
) {
  const params = new URLSearchParams();
  if (t_params.user_id?.trim()) params.set("user_id", t_params.user_id.trim());
  if (t_params.email?.trim()) params.set("email", t_params.email.trim());
  if (t_params.domain?.trim()) params.set("domain", t_params.domain.trim());
  if (t_params.organisation?.trim())
    params.set("organisation", t_params.organisation.trim());
  const query = params.toString() ? `?${params.toString()}` : "";
  return request<PermissionsList>(
    `${AdminBackendApiEndpoints.PERMISSIONS}${query}`,
  );
}

export function grantPermission(t_body: {
  user_id?: number;
  email?: string;
  organisation?: string;
  domain: string;
  allowed_subpath?: string;
  can_read?: boolean;
  can_write?: boolean;
  can_delete?: boolean;
  can_index?: boolean;
  can_search?: boolean;
}): Promise<SgrnResult<DomainPermission>> {
  return request<DomainPermission>(AdminBackendApiEndpoints.PERMISSIONS, {
    method: "POST",
    ...jsonBody<GrantPermissionRequest>(t_body),
  });
}

export function revokePermission(
  t_by:
    { id: number } | { user_id: number; organisation: string; domain: string },
) {
  const params = new URLSearchParams();
  if ("id" in t_by) {
    params.set("id", String(t_by.id));
  } else {
    params.set("user_id", String(t_by.user_id));
    params.set("organisation", t_by.organisation);
    params.set("domain", t_by.domain);
  }
  return request<RevokeResult>(
    `${AdminBackendApiEndpoints.PERMISSIONS}?${params.toString()}`,
    { method: "DELETE" },
  );
}

export interface IndexAclEntry {
  id: number;
  subject_type: "user" | "role" | "service";
  subject_id: number;
  organisation: string;
  target_type: "domain" | "directory" | "file";
  target_id: number;
  can_index?: boolean | null;
  can_search?: boolean | null;
  effect: "grant" | "deny";
  granted_by?: number | null;
  created_at: string;
}

export function fetchIndexAcl(t_organisation?: string) {
  const query = t_organisation?.trim()
    ? `?organisation=${encodeURIComponent(t_organisation.trim())}`
    : "";
  return request<{ entries: IndexAclEntry[] }>(
    `/api/v1/admin/index-acl${query}`,
  );
}

export function upsertIndexAcl(t_body: {
  subject_type: "user" | "role" | "service";
  subject_id: number;
  organisation?: string;
  target_type: "domain" | "directory" | "file";
  target_id: number;
  can_index?: boolean | null;
  can_search?: boolean | null;
  effect: "grant" | "deny";
}) {
  return request<IndexAclEntry>("/api/v1/admin/index-acl", {
    method: "POST",
    ...jsonBody(t_body),
  });
}

export function deleteIndexAcl(t_id: number) {
  return request<{ revoked: string }>(
    `/api/v1/admin/index-acl?id=${encodeURIComponent(String(t_id))}`,
    { method: "DELETE" },
  );
}

export interface AdminAssignment {
  id: number;
  organisation: string;
  user_id: number;
  scope: "organisation" | "domain";
  domain_id?: number | null;
  can_manage_users: boolean;
  can_manage_keys: boolean;
  granted_by?: number | null;
  created_at?: string;
}

export function fetchAdminAssignments() {
  return request<AdminAssignment[]>("/api/v1/admin-assignments");
}

export function grantAdminAssignment(t_body: {
  user_id: number;
  scope: "organisation" | "domain";
  organisation?: string;
  domain_id?: number | null;
  can_manage_users?: boolean;
  can_manage_keys?: boolean;
}) {
  return request<AdminAssignment>("/api/v1/admin/admin-assignments", {
    method: "POST",
    ...jsonBody(t_body),
  });
}

export function revokeAdminAssignment(t_id: number) {
  return request<{ revoked: string }>(
    `/api/v1/admin/admin-assignments/${encodeURIComponent(String(t_id))}`,
    {
      method: "DELETE",
    },
  );
}
