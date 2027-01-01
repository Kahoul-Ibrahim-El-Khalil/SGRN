import { useState, useCallback, useEffect } from "react";
import { Loader2, Plus, Trash2, Shield, RefreshCw, Save, UserPlus, UserMinus } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, readBody } from "@/backend/api/fetcher";
import {
    fetchRoles,
    fetchRoleAssignments,
    createRole,
    updateRole,
    deleteRole,
    assignRole,
    revokeRole,
    type RoleEntry,
    type RoleAssignment,
} from "@/backend/api/roles";

interface AssignTarget {
    id: number;
    label: string;
}

interface NewRoleFormState {
    name: string;
    description: string;
    perms: string;
    creating: boolean;
}
const INITIAL_NEW_ROLE_FORM: NewRoleFormState = { name: "", description: "", perms: "", creating: false };

interface RoleAssignState {
    targetKind: "user" | "service";
    targets: AssignTarget[];
    targetId: string;
    roleId: string;
    assigning: boolean;
}
const INITIAL_ROLE_ASSIGN_STATE: RoleAssignState = {
    targetKind: "user",
    targets: [],
    targetId: "",
    roleId: "",
    assigning: false,
};

export function RolesPanel() {
    const { showEvent: show_event } = useEvent();
    const [roles, setRoles] = useState<RoleEntry[]>([]);
    const [assignments, setAssignments] = useState<RoleAssignment[]>([]);
    const [loading_roles, setLoadingRoles] = useState(false);
    const [new_role_form, setNewRoleForm] = useState<NewRoleFormState>(INITIAL_NEW_ROLE_FORM);
    const patchNewRoleForm = useCallback(
        (t_patch: Partial<NewRoleFormState>) => setNewRoleForm((t_prev) => ({ ...t_prev, ...t_patch })),
        [],
    );

    const [role_edits, setRoleEdits] = useState<Record<number, { description: string; perms: string }>>({});
    const [busy_role_id, setBusyRoleId] = useState<number | null>(null);
    const [arming_delete_role_id, setArmingDeleteRoleId] = useState<number | null>(null);
    const [assign_state, setAssignState] = useState<RoleAssignState>(INITIAL_ROLE_ASSIGN_STATE);
    const patchAssignState = useCallback(
        (t_patch: Partial<RoleAssignState>) => setAssignState((t_prev) => ({ ...t_prev, ...t_patch })),
        [],
    );

    const roleEditFor = useCallback(
        (t_role: RoleEntry): { description: string; perms: string } =>
            role_edits[t_role.id] ?? {
                description: t_role.description || "",
                perms: Array.isArray(t_role.permissions) ? t_role.permissions.join(", ") : "",
            },
        [role_edits],
    );

    const setRoleEdit = useCallback((t_role: RoleEntry, t_patch: Partial<{ description: string; perms: string }>) => {
        setRoleEdits((t_prev) => ({
            ...t_prev,
            [t_role.id]: {
                ...(t_prev[t_role.id] ?? {
                    description: t_role.description || "",
                    perms: Array.isArray(t_role.permissions) ? t_role.permissions.join(", ") : "",
                }),
                ...t_patch,
            },
        }));
    }, []);

    const loadAssignTargets = useCallback(
        async (t_kind: "user" | "service") => {
            patchAssignState({ targets: [], targetId: "" });
            try {
                const res = await authenticatedFetch(t_kind === "user" ? "/api/v1/users" : "/api/v1/automated-services");
                if (!res.ok) return;
                const data = await readBody(res);
                if (!Array.isArray(data)) return;
                const parsed: AssignTarget[] = data.map((t_entry: Record<string, unknown>) =>
                    t_kind === "user"
                        ? { id: Number(t_entry.id) || 0, label: String(t_entry.email || `user #${t_entry.id}`) }
                        : { id: Number(t_entry.id) || 0, label: String(t_entry.name || `service #${t_entry.id}`) },
                );
                patchAssignState({ targets: parsed.filter((t_t) => t_t.id > 0) });
            } catch {
                // directory is best-effort; assignment still works by typing an id
            }
        },
        [patchAssignState],
    );

    const loadRoles = useCallback(async () => {
        setLoadingRoles(true);
        try {
            const result = await fetchRoles();
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load roles");
            }
            setRoles(result.data.roles);
            const aresult = await fetchRoleAssignments();
            if (!aresult.error && aresult.data) {
                setAssignments(aresult.data.assignments);
            }
        } catch (error) {
            console.error("Failed to fetch roles:", error);
            show_event("error", "Unable to load dynamic roles");
        } finally {
            setLoadingRoles(false);
        }
    }, [show_event]);

    useEffect(() => {
        void loadRoles();
        void loadAssignTargets("user");
    }, [loadRoles, loadAssignTargets]);

    const handleUpdateRole = useCallback(
        async (t_role: RoleEntry) => {
            const edit = role_edits[t_role.id];
            if (!edit) return;
            const perms_array = edit.perms
                .split(",")
                .map((t_p) => t_p.trim())
                .filter(Boolean);
            const description_changed = edit.description !== (t_role.description || "");
            const perms_changed =
                JSON.stringify(perms_array) !== JSON.stringify(Array.isArray(t_role.permissions) ? t_role.permissions : []);
            if (!description_changed && !perms_changed) {
                show_event("info", "No role changes to save");
                return;
            }
            setBusyRoleId(t_role.id);
            try {
                const body: Record<string, unknown> = {};
                if (description_changed) body.description = edit.description;
                if (perms_changed) body.permissions = perms_array;
                const result = await updateRole(t_role.id, body);
                if (result.error || !result.data) {
                    throw new Error(result.error || "Failed to update role");
                }
                show_event("success", `Role '${t_role.name}' updated`);
                setRoleEdits((t_prev) => {
                    const next = { ...t_prev };
                    delete next[t_role.id];
                    return next;
                });
                await loadRoles();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : "Failed to update role");
            } finally {
                setBusyRoleId(null);
            }
        },
        [role_edits, loadRoles, show_event],
    );

    const handleDeleteRole = useCallback(
        async (t_role: RoleEntry) => {
            if (t_role.is_system) {
                show_event("error", "System roles cannot be deleted");
                return;
            }
            if (arming_delete_role_id !== t_role.id) {
                setArmingDeleteRoleId(t_role.id);
                return;
            }
            setArmingDeleteRoleId(null);
            setBusyRoleId(t_role.id);
            try {
                const result = await deleteRole(t_role.id);
                if (result.error || !result.data) {
                    throw new Error(result.error || "Failed to delete role");
                }
                show_event("success", `Role '${t_role.name}' deleted`);
                await loadRoles();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : "Failed to delete role");
            } finally {
                setBusyRoleId(null);
            }
        },
        [arming_delete_role_id, loadRoles, show_event],
    );

    const handleAssignRevokeRole = useCallback(
        async (t_revoke: boolean) => {
            const roleId = Number(assign_state.roleId);
            const targetId = Number(assign_state.targetId);
            if (!roleId || !targetId) {
                show_event("error", "Select both a target and a role");
                return;
            }
            patchAssignState({ assigning: true });
            try {
                const payload =
                    assign_state.targetKind === "user"
                        ? { role_id: roleId, user_id: targetId }
                        : { role_id: roleId, automated_service_id: targetId };
                const result = t_revoke ? await revokeRole(payload) : await assignRole(payload);
                if (result.error || !result.data) {
                    throw new Error(result.error || (t_revoke ? "Failed to revoke role" : "Failed to assign role"));
                }
                show_event(
                    "success",
                    `${t_revoke ? "Revoked" : "Assigned"} role #${roleId} ${t_revoke ? "from" : "to"} ${
                        assign_state.targetKind === "user" ? "user" : "service"
                    } #${targetId}`,
                );
                await loadRoles();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : t_revoke ? "Failed to revoke role" : "Failed to assign role");
            } finally {
                patchAssignState({ assigning: false });
            }
        },
        [assign_state.roleId, assign_state.targetId, assign_state.targetKind, patchAssignState, loadRoles, show_event],
    );

    const handleCreateRole = useCallback(async () => {
        if (!new_role_form.name.trim()) {
            show_event("error", "Role name is required");
            return;
        }
        patchNewRoleForm({ creating: true });
        try {
            const perms_array = new_role_form.perms
                .split(",")
                .map((t_p) => t_p.trim())
                .filter(Boolean);
            const result = await createRole({
                name: new_role_form.name.trim(),
                description: new_role_form.description.trim(),
                permissions: perms_array,
            });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to create role");
            }
            show_event("success", `Custom role '${new_role_form.name.trim()}' created successfully`);
            setNewRoleForm(INITIAL_NEW_ROLE_FORM);
            await loadRoles();
        } catch (error) {
            show_event("error", error instanceof Error ? error.message : "Failed to create role");
        } finally {
            patchNewRoleForm({ creating: false });
        }
    }, [new_role_form.name, new_role_form.description, new_role_form.perms, patchNewRoleForm, loadRoles, show_event]);

    return (
        <div className="roster-card admin-mt-2">
            <div className="roster-title flex items-center justify-between">
                <span className="flex items-center gap-2">
                    <Shield size={16} /> Dynamic RBAC Roles & Permissions Matrix
                </span>
                <button className="btn-desktop-primary" onClick={loadRoles} disabled={loading_roles}>
                    {loading_roles ? <Loader2 className="animate-spin" size={18} /> : <RefreshCw size={14} />}
                    <span>&nbsp;Refresh Roles</span>
                </button>
            </div>

            {roles.length > 0 && (
                <div className="datagrid-wrapper admin-mt-1">
                    <table className="datagrid-industrial">
                        <thead>
                            <tr>
                                <th>ID</th>
                                <th>Name</th>
                                <th>Description</th>
                                <th>Type</th>
                                <th>Permissions</th>
                            </tr>
                        </thead>
                        <tbody>
                            {roles.map((t_r) => (
                                <tr key={t_r.id}>
                                    <td>#{t_r.id}</td>
                                    <td className="admin-cell-bold">{t_r.name}</td>
                                    <td>
                                        <input
                                            className="input-desktop w-44"
                                            value={roleEditFor(t_r).description}
                                            placeholder="Description"
                                            onChange={(t_e) => setRoleEdit(t_r, { description: t_e.target.value })}
                                        />
                                    </td>
                                    <td>
                                        <span className={`role-badge ${t_r.is_system ? "role-badge--system" : "role-badge--custom"}`}>
                                            {t_r.is_system ? "SYSTEM" : "CUSTOM"}
                                        </span>
                                    </td>
                                    <td>
                                        <div className="admin-inline-row admin-inline-row--top">
                                            <input
                                                className="input-desktop font-mono admin-input-wide"
                                                value={roleEditFor(t_r).perms}
                                                placeholder="storage:read, storage:write"
                                                onChange={(t_e) => setRoleEdit(t_r, { perms: t_e.target.value })}
                                            />
                                            <button
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => handleUpdateRole(t_r)}
                                                disabled={busy_role_id === t_r.id || t_r.is_system}
                                                title={t_r.is_system ? "System roles are read-only" : "Save description / permissions"}
                                            >
                                                {busy_role_id === t_r.id ? (
                                                    <Loader2 className="animate-spin" size={14} />
                                                ) : (
                                                    <Save size={14} />
                                                )}
                                            </button>
                                            <button
                                                className={`btn-desktop h-7 px-3 ${
                                                    arming_delete_role_id === t_r.id ? "btn-desktop-primary btn-desktop--danger" : ""
                                                }`}
                                                onClick={() => handleDeleteRole(t_r)}
                                                onBlur={() => {
                                                    if (arming_delete_role_id === t_r.id) setArmingDeleteRoleId(null);
                                                }}
                                                disabled={busy_role_id === t_r.id || t_r.is_system}
                                                title={t_r.is_system ? "System roles cannot be deleted" : "Delete this custom role"}
                                            >
                                                {arming_delete_role_id === t_r.id ? "Confirm Delete" : <Trash2 size={14} />}
                                            </button>
                                        </div>
                                    </td>
                                </tr>
                            ))}
                        </tbody>
                    </table>
                </div>
            )}

            {assignments.length > 0 && (
                <div className="datagrid-wrapper admin-mt-1">
                    <table className="datagrid-industrial">
                        <thead>
                            <tr>
                                <th colSpan={3} className="admin-th-left">
                                    Current Role Assignments — {assignments.length}
                                </th>
                            </tr>
                            <tr>
                                <th>Role</th>
                                <th>Target</th>
                                <th>Type</th>
                            </tr>
                        </thead>
                        <tbody>
                            {assignments.map((t_a, t_idx) => (
                                <tr key={`${t_a.role_id}-${t_a.target_type}-${t_a.target_id}-${t_idx}`}>
                                    <td className="admin-cell-bold">
                                        #{t_a.role_id} {t_a.role_name}
                                    </td>
                                    <td className="font-mono">{t_a.target_label}</td>
                                    <td>
                                        <span className="badge-status">{t_a.target_type === "user" ? "USER" : "SERVICE"}</span>
                                    </td>
                                </tr>
                            ))}
                        </tbody>
                    </table>
                </div>
            )}

            <div className="query-controls-row admin-mt-1-5">
                <select
                    className="input-desktop w-32"
                    value={assign_state.targetKind}
                    onChange={(t_e) => {
                        const kind = t_e.target.value as "user" | "service";
                        patchAssignState({ targetKind: kind });
                        loadAssignTargets(kind);
                    }}
                >
                    <option value="user">USER</option>
                    <option value="service">SERVICE</option>
                </select>
                <select
                    className="input-desktop flex-1"
                    value={assign_state.targetId}
                    onChange={(t_e) => patchAssignState({ targetId: t_e.target.value })}
                >
                    <option value="">TARGET {assign_state.targetKind.toUpperCase()} *</option>
                    {assign_state.targets.map((t_t) => (
                        <option key={t_t.id} value={t_t.id}>
                            {t_t.label}
                        </option>
                    ))}
                </select>
                <select
                    className="input-desktop w-56"
                    value={assign_state.roleId}
                    onChange={(t_e) => patchAssignState({ roleId: t_e.target.value })}
                >
                    <option value="">ROLE *</option>
                    {roles.map((t_r) => (
                        <option key={t_r.id} value={t_r.id}>
                            #{t_r.id} {t_r.name}
                        </option>
                    ))}
                </select>
                <button
                    className="btn-desktop-primary"
                    onClick={() => handleAssignRevokeRole(false)}
                    disabled={assign_state.assigning}
                    title="Grant this role to the target (self-assignment is refused server-side)"
                >
                    {assign_state.assigning ? <Loader2 className="animate-spin" size={18} /> : <UserPlus size={18} />}
                    <span>&nbsp;Assign</span>
                </button>
                <button
                    className="btn-desktop"
                    onClick={() => handleAssignRevokeRole(true)}
                    disabled={assign_state.assigning}
                    title="Revoke this role from the target"
                >
                    <UserMinus size={18} />
                    <span>&nbsp;Revoke</span>
                </button>
            </div>

            <div className="query-controls-row admin-mt-1-5">
                <input
                    className="input-desktop w-48"
                    placeholder="Role name"
                    value={new_role_form.name}
                    onChange={(t_e) => patchNewRoleForm({ name: t_e.target.value })}
                />
                <input
                    className="input-desktop flex-1"
                    placeholder="Description"
                    value={new_role_form.description}
                    onChange={(t_e) => patchNewRoleForm({ description: t_e.target.value })}
                />
                <input
                    className="input-desktop flex-1"
                    placeholder="Permissions (e.g. storage:read, storage:write)"
                    value={new_role_form.perms}
                    onChange={(t_e) => patchNewRoleForm({ perms: t_e.target.value })}
                />
                <button className="btn-desktop-primary" onClick={handleCreateRole} disabled={new_role_form.creating}>
                    {new_role_form.creating ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                    <span>&nbsp;Create Role</span>
                </button>
            </div>
        </div>
    );
}
