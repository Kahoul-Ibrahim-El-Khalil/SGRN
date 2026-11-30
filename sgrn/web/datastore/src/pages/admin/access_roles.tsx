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
    const { showEvent } = useEvent();
    const [roles, setRoles] = useState<RoleEntry[]>([]);
    const [assignments, setAssignments] = useState<RoleAssignment[]>([]);
    const [loadingRoles, setLoadingRoles] = useState(false);
    const [newRoleForm, setNewRoleForm] = useState<NewRoleFormState>(INITIAL_NEW_ROLE_FORM);
    const patchNewRoleForm = useCallback((t_patch: Partial<NewRoleFormState>) => setNewRoleForm((prev) => ({ ...prev, ...t_patch })), []);

    const [roleEdits, setRoleEdits] = useState<Record<number, { description: string; perms: string }>>({});
    const [busyRoleId, setBusyRoleId] = useState<number | null>(null);
    const [armingDeleteRoleId, setArmingDeleteRoleId] = useState<number | null>(null);
    const [assignState, setAssignState] = useState<RoleAssignState>(INITIAL_ROLE_ASSIGN_STATE);
    const patchAssignState = useCallback((t_patch: Partial<RoleAssignState>) => setAssignState((prev) => ({ ...prev, ...t_patch })), []);

    const roleEditFor = useCallback(
        (t_role: RoleEntry): { description: string; perms: string } =>
            roleEdits[t_role.id] ?? {
                description: t_role.description || "",
                perms: Array.isArray(t_role.permissions) ? t_role.permissions.join(", ") : "",
            },
        [roleEdits],
    );

    const setRoleEdit = useCallback((t_role: RoleEntry, t_patch: Partial<{ description: string; perms: string }>) => {
        setRoleEdits((prev) => ({
            ...prev,
            [t_role.id]: {
                ...(prev[t_role.id] ?? {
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
                const parsed: AssignTarget[] = data.map((entry: Record<string, unknown>) =>
                    t_kind === "user"
                        ? { id: Number(entry.id) || 0, label: String(entry.email || `user #${entry.id}`) }
                        : { id: Number(entry.id) || 0, label: String(entry.name || `service #${entry.id}`) },
                );
                patchAssignState({ targets: parsed.filter((t) => t.id > 0) });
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
            showEvent("error", "Unable to load dynamic roles");
        } finally {
            setLoadingRoles(false);
        }
    }, [showEvent]);

    useEffect(() => {
        void loadRoles();
        void loadAssignTargets("user");
    }, [loadRoles, loadAssignTargets]);

    const handleUpdateRole = useCallback(
        async (t_role: RoleEntry) => {
            const edit = roleEdits[t_role.id];
            if (!edit) return;
            const permsArray = edit.perms
                .split(",")
                .map((p) => p.trim())
                .filter(Boolean);
            const descriptionChanged = edit.description !== (t_role.description || "");
            const permsChanged = JSON.stringify(permsArray) !== JSON.stringify(Array.isArray(t_role.permissions) ? t_role.permissions : []);
            if (!descriptionChanged && !permsChanged) {
                showEvent("info", "No role changes to save");
                return;
            }
            setBusyRoleId(t_role.id);
            try {
                const body: Record<string, unknown> = {};
                if (descriptionChanged) body.description = edit.description;
                if (permsChanged) body.permissions = permsArray;
                const result = await updateRole(t_role.id, body);
                if (result.error || !result.data) {
                    throw new Error(result.error || "Failed to update role");
                }
                showEvent("success", `Role '${t_role.name}' updated`);
                setRoleEdits((prev) => {
                    const next = { ...prev };
                    delete next[t_role.id];
                    return next;
                });
                await loadRoles();
            } catch (error) {
                showEvent("error", error instanceof Error ? error.message : "Failed to update role");
            } finally {
                setBusyRoleId(null);
            }
        },
        [roleEdits, loadRoles, showEvent],
    );

    const handleDeleteRole = useCallback(
        async (t_role: RoleEntry) => {
            if (t_role.is_system) {
                showEvent("error", "System roles cannot be deleted");
                return;
            }
            if (armingDeleteRoleId !== t_role.id) {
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
                showEvent("success", `Role '${t_role.name}' deleted`);
                await loadRoles();
            } catch (error) {
                showEvent("error", error instanceof Error ? error.message : "Failed to delete role");
            } finally {
                setBusyRoleId(null);
            }
        },
        [armingDeleteRoleId, loadRoles, showEvent],
    );

    const handleAssignRevokeRole = useCallback(
        async (t_revoke: boolean) => {
            const roleId = Number(assignState.roleId);
            const targetId = Number(assignState.targetId);
            if (!roleId || !targetId) {
                showEvent("error", "Select both a target and a role");
                return;
            }
            patchAssignState({ assigning: true });
            try {
                const payload =
                    assignState.targetKind === "user"
                        ? { role_id: roleId, user_id: targetId }
                        : { role_id: roleId, automated_service_id: targetId };
                const result = t_revoke ? await revokeRole(payload) : await assignRole(payload);
                if (result.error || !result.data) {
                    throw new Error(result.error || (t_revoke ? "Failed to revoke role" : "Failed to assign role"));
                }
                showEvent(
                    "success",
                    `${t_revoke ? "Revoked" : "Assigned"} role #${roleId} ${t_revoke ? "from" : "to"} ${
                        assignState.targetKind === "user" ? "user" : "service"
                    } #${targetId}`,
                );
                await loadRoles();
            } catch (error) {
                showEvent("error", error instanceof Error ? error.message : t_revoke ? "Failed to revoke role" : "Failed to assign role");
            } finally {
                patchAssignState({ assigning: false });
            }
        },
        [assignState.roleId, assignState.targetId, assignState.targetKind, patchAssignState, loadRoles, showEvent],
    );

    const handleCreateRole = useCallback(async () => {
        if (!newRoleForm.name.trim()) {
            showEvent("error", "Role name is required");
            return;
        }
        patchNewRoleForm({ creating: true });
        try {
            const permsArray = newRoleForm.perms
                .split(",")
                .map((p) => p.trim())
                .filter(Boolean);
            const result = await createRole({
                name: newRoleForm.name.trim(),
                description: newRoleForm.description.trim(),
                permissions: permsArray,
            });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to create role");
            }
            showEvent("success", `Custom role '${newRoleForm.name.trim()}' created successfully`);
            setNewRoleForm(INITIAL_NEW_ROLE_FORM);
            await loadRoles();
        } catch (error) {
            showEvent("error", error instanceof Error ? error.message : "Failed to create role");
        } finally {
            patchNewRoleForm({ creating: false });
        }
    }, [newRoleForm.name, newRoleForm.description, newRoleForm.perms, patchNewRoleForm, loadRoles, showEvent]);

    return (
        <div className="roster-card admin-mt-2">
            <div className="roster-title flex items-center justify-between">
                <span className="flex items-center gap-2">
                    <Shield size={16} /> Dynamic RBAC Roles & Permissions Matrix
                </span>
                <button className="btn-desktop-primary" onClick={loadRoles} disabled={loadingRoles}>
                    {loadingRoles ? <Loader2 className="animate-spin" size={18} /> : <RefreshCw size={14} />}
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
                            {roles.map((r) => (
                                <tr key={r.id}>
                                    <td>#{r.id}</td>
                                    <td className="admin-cell-bold">{r.name}</td>
                                    <td>
                                        <input
                                            className="input-desktop w-44"
                                            value={roleEditFor(r).description}
                                            placeholder="Description"
                                            onChange={(e) => setRoleEdit(r, { description: e.target.value })}
                                        />
                                    </td>
                                    <td>
                                        <span className={`role-badge ${r.is_system ? "role-badge--system" : "role-badge--custom"}`}>
                                            {r.is_system ? "SYSTEM" : "CUSTOM"}
                                        </span>
                                    </td>
                                    <td>
                                        <div className="admin-inline-row admin-inline-row--top">
                                            <input
                                                className="input-desktop font-mono admin-input-wide"
                                                value={roleEditFor(r).perms}
                                                placeholder="storage:read, storage:write"
                                                onChange={(e) => setRoleEdit(r, { perms: e.target.value })}
                                            />
                                            <button
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => handleUpdateRole(r)}
                                                disabled={busyRoleId === r.id || r.is_system}
                                                title={r.is_system ? "System roles are read-only" : "Save description / permissions"}
                                            >
                                                {busyRoleId === r.id ? <Loader2 className="animate-spin" size={14} /> : <Save size={14} />}
                                            </button>
                                            <button
                                                className={`btn-desktop h-7 px-3 ${
                                                    armingDeleteRoleId === r.id ? "btn-desktop-primary btn-desktop--danger" : ""
                                                }`}
                                                onClick={() => handleDeleteRole(r)}
                                                onBlur={() => {
                                                    if (armingDeleteRoleId === r.id) setArmingDeleteRoleId(null);
                                                }}
                                                disabled={busyRoleId === r.id || r.is_system}
                                                title={r.is_system ? "System roles cannot be deleted" : "Delete this custom role"}
                                            >
                                                {armingDeleteRoleId === r.id ? "Confirm Delete" : <Trash2 size={14} />}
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
                            {assignments.map((a, idx) => (
                                <tr key={`${a.role_id}-${a.target_type}-${a.target_id}-${idx}`}>
                                    <td className="admin-cell-bold">
                                        #{a.role_id} {a.role_name}
                                    </td>
                                    <td className="font-mono">{a.target_label}</td>
                                    <td>
                                        <span className="badge-status">{a.target_type === "user" ? "USER" : "SERVICE"}</span>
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
                    value={assignState.targetKind}
                    onChange={(e) => {
                        const kind = e.target.value as "user" | "service";
                        patchAssignState({ targetKind: kind });
                        loadAssignTargets(kind);
                    }}
                >
                    <option value="user">USER</option>
                    <option value="service">SERVICE</option>
                </select>
                <select
                    className="input-desktop flex-1"
                    value={assignState.targetId}
                    onChange={(e) => patchAssignState({ targetId: e.target.value })}
                >
                    <option value="">TARGET {assignState.targetKind.toUpperCase()} *</option>
                    {assignState.targets.map((t) => (
                        <option key={t.id} value={t.id}>
                            {t.label}
                        </option>
                    ))}
                </select>
                <select
                    className="input-desktop w-56"
                    value={assignState.roleId}
                    onChange={(e) => patchAssignState({ roleId: e.target.value })}
                >
                    <option value="">ROLE *</option>
                    {roles.map((r) => (
                        <option key={r.id} value={r.id}>
                            #{r.id} {r.name}
                        </option>
                    ))}
                </select>
                <button
                    className="btn-desktop-primary"
                    onClick={() => handleAssignRevokeRole(false)}
                    disabled={assignState.assigning}
                    title="Grant this role to the target (self-assignment is refused server-side)"
                >
                    {assignState.assigning ? <Loader2 className="animate-spin" size={18} /> : <UserPlus size={18} />}
                    <span>&nbsp;Assign</span>
                </button>
                <button
                    className="btn-desktop"
                    onClick={() => handleAssignRevokeRole(true)}
                    disabled={assignState.assigning}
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
                    value={newRoleForm.name}
                    onChange={(e) => patchNewRoleForm({ name: e.target.value })}
                />
                <input
                    className="input-desktop flex-1"
                    placeholder="Description"
                    value={newRoleForm.description}
                    onChange={(e) => patchNewRoleForm({ description: e.target.value })}
                />
                <input
                    className="input-desktop flex-1"
                    placeholder="Permissions (e.g. storage:read, storage:write)"
                    value={newRoleForm.perms}
                    onChange={(e) => patchNewRoleForm({ perms: e.target.value })}
                />
                <button className="btn-desktop-primary" onClick={handleCreateRole} disabled={newRoleForm.creating}>
                    {newRoleForm.creating ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                    <span>&nbsp;Create Role</span>
                </button>
            </div>
        </div>
    );
}
