import { authenticatedFetch, jsonBody, processResponse, rawJson } from "./fetcher";
import type { CreateRoleRequest, RoleTargetRequest, UpdateRoleRequest } from "@sgrn/datastore/requests";
import { AdminBackendApiEndpoints } from "../endpoints";
import type { SgrnResult } from "@sgrn/types";
import { ErrorScope } from "@sgrn/types";

export interface RoleEntry {
    id: number;
    name: string;
    description: string;
    permissions: string[];
    is_system: boolean;
    created_at: string;
    updated_at: string;
}

export interface RolesListResult {
    roles: RoleEntry[];
}

export interface GenericRoleResult {
    message: string;
    role_id?: number;
}

export async function fetchRoles(): Promise<SgrnResult<RolesListResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLES);
        return await processResponse<RolesListResult>(res);
    } catch (e) {
        return {
            error: `Fetch roles failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}

export interface RoleAssignment {
    role_id: number;
    role_name: string;
    target_type: "user" | "automated_service";
    target_id: number;
    target_label: string;
}

export interface RoleAssignmentsResult {
    assignments: RoleAssignment[];
    count: number;
}

export async function fetchRoleAssignments(): Promise<SgrnResult<RoleAssignmentsResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLE_ASSIGNMENTS);
        return await processResponse<RoleAssignmentsResult>(res);
    } catch (e) {
        return {
            error: `Fetch role assignments failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}

export async function createRole(t_role: {
    name: string;
    description?: string;
    permissions?: string[];
}): Promise<SgrnResult<GenericRoleResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLES, {
            method: "POST",
            ...jsonBody<CreateRoleRequest>({
                name: t_role.name,
                description: t_role.description,
                permissions: t_role.permissions !== undefined ? rawJson(t_role.permissions) : undefined,
            }),
        });
        return await processResponse<GenericRoleResult>(res);
    } catch (e) {
        return {
            error: `Create role failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}

export async function updateRole(
    t_id: number,
    t_role: { description?: string; permissions?: string[] },
): Promise<SgrnResult<GenericRoleResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLES_ITEM(t_id), {
            method: "PUT",
            ...jsonBody<UpdateRoleRequest>({
                description: t_role.description,
                permissions: t_role.permissions !== undefined ? rawJson(t_role.permissions) : undefined,
            }),
        });
        return await processResponse<GenericRoleResult>(res);
    } catch (e) {
        return {
            error: `Update role failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}

export async function deleteRole(t_id: number): Promise<SgrnResult<GenericRoleResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLES_ITEM(t_id), {
            method: "DELETE",
        });
        return await processResponse<GenericRoleResult>(res);
    } catch (e) {
        return {
            error: `Delete role failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}

export async function assignRole(t_payload: {
    role_id: number;
    user_id?: number;
    automated_service_id?: number;
}): Promise<SgrnResult<GenericRoleResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLES_ASSIGN, {
            method: "POST",
            ...jsonBody<RoleTargetRequest>(t_payload),
        });
        return await processResponse<GenericRoleResult>(res);
    } catch (e) {
        return {
            error: `Assign role failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}

export async function revokeRole(t_payload: {
    role_id: number;
    user_id?: number;
    automated_service_id?: number;
}): Promise<SgrnResult<GenericRoleResult>> {
    try {
        const res = await authenticatedFetch(AdminBackendApiEndpoints.ROLES_REVOKE, {
            method: "POST",
            ...jsonBody<RoleTargetRequest>(t_payload),
        });
        return await processResponse<GenericRoleResult>(res);
    } catch (e) {
        return {
            error: `Revoke role failed: ${e instanceof Error ? e.message : String(e)}`,
            scope: ErrorScope.Network,
        };
    }
}
