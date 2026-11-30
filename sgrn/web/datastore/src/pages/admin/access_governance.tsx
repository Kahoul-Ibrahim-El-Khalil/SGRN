import { useState, useCallback, useEffect } from "react";
import { Plus, Trash2, Shield, RefreshCw } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, readBody } from "@/backend/api/fetcher";
import {
    fetchIndexAcl,
    upsertIndexAcl,
    deleteIndexAcl,
    fetchAdminAssignments,
    grantAdminAssignment,
    revokeAdminAssignment,
    type IndexAclEntry,
    type AdminAssignment,
} from "@/backend/api/permissions";
import { fetchRoles } from "@/backend/api/roles";

interface PickerOption {
    id: number;
    label: string;
}

interface IndexAclFormState {
    subject_type: "user" | "role" | "service";
    subject_id: string;
    target_type: "domain" | "directory" | "file";
    target_id: string;
    effect: "grant" | "deny";
    can_index: "inherit" | "true" | "false";
    can_search: "inherit" | "true" | "false";
    saving: boolean;
}
const INITIAL_INDEX_ACL_FORM: IndexAclFormState = {
    subject_type: "user",
    subject_id: "",
    target_type: "domain",
    target_id: "",
    effect: "grant",
    can_index: "true",
    can_search: "true",
    saving: false,
};

interface AdminAssignFormState {
    user_id: string;
    scope: "organisation" | "domain";
    domain_id: string;
    can_manage_users: boolean;
    can_manage_keys: boolean;
    saving: boolean;
}
const INITIAL_ADMIN_ASSIGN_FORM: AdminAssignFormState = {
    user_id: "",
    scope: "domain",
    domain_id: "",
    can_manage_users: true,
    can_manage_keys: true,
    saving: false,
};

export function GovernancePanels({ section = "all" }: { section?: "acl" | "admins" | "all" }) {
    const { showEvent } = useEvent();
    const [indexAcls, setIndexAcls] = useState<IndexAclEntry[]>([]);
    const [aclForm, setAclForm] = useState<IndexAclFormState>(INITIAL_INDEX_ACL_FORM);
    const patchAclForm = useCallback((t_patch: Partial<IndexAclFormState>) => setAclForm((prev) => ({ ...prev, ...t_patch })), []);

    const [adminAssignments, setAdminAssignments] = useState<AdminAssignment[]>([]);
    const [adminForm, setAdminForm] = useState<AdminAssignFormState>(INITIAL_ADMIN_ASSIGN_FORM);
    const patchAdminForm = useCallback((t_patch: Partial<AdminAssignFormState>) => setAdminForm((prev) => ({ ...prev, ...t_patch })), []);

    const [users, setUsers] = useState<PickerOption[]>([]);
    const [services, setServices] = useState<PickerOption[]>([]);
    const [roles, setRoles] = useState<PickerOption[]>([]);
    const [domains, setDomains] = useState<PickerOption[]>([]);

    const loadGovernanceExtras = useCallback(async () => {
        const [aclRes, admRes] = await Promise.all([fetchIndexAcl(), fetchAdminAssignments()]);
        if (aclRes.data?.entries) setIndexAcls(aclRes.data.entries);
        if (Array.isArray(admRes.data)) setAdminAssignments(admRes.data);
    }, []);

    const loadPickers = useCallback(async () => {
        const [rolesRes, usersRes, svcRes, domRes] = await Promise.all([
            fetchRoles(),
            authenticatedFetch("/api/v1/users").catch(() => null),
            authenticatedFetch("/api/v1/automated-services").catch(() => null),
            authenticatedFetch("/api/v1/domains").catch(() => null),
        ]);
        if (rolesRes.data?.roles) {
            setRoles(rolesRes.data.roles.map((r) => ({ id: r.id, label: `#${r.id} ${r.name}` })));
        }
        const parseList = async (res: Response | null, field: string, fallback: string): Promise<PickerOption[]> => {
            if (!res || !res.ok) return [];
            const data = await readBody(res);
            if (!Array.isArray(data)) return [];
            return data
                .map((row: Record<string, unknown>) => ({
                    id: Number(row.id) || 0,
                    label: `#${row.id} ${String(row[field] || `${fallback} #${row.id}`)}`,
                }))
                .filter((x) => x.id > 0);
        };
        const [uOpts, sOpts, dOpts] = await Promise.all([
            parseList(usersRes, "email", "user"),
            parseList(svcRes, "name", "service"),
            parseList(domRes, "name", "domain"),
        ]);
        setUsers(uOpts);
        setServices(sOpts);
        setDomains(dOpts);
    }, []);

    useEffect(() => {
        void loadPickers();
        void loadGovernanceExtras();
    }, [loadPickers, loadGovernanceExtras]);

    const handleSaveIndexAcl = useCallback(async () => {
        const subjectId = Number(aclForm.subject_id);
        const targetId = Number(aclForm.target_id);
        if (!Number.isInteger(subjectId) || subjectId <= 0 || !Number.isInteger(targetId) || targetId <= 0) {
            showEvent("error", "Subject ID and Target ID must be positive integers");
            return;
        }
        const toTriState = (v: "inherit" | "true" | "false"): boolean | null => (v === "inherit" ? null : v === "true");

        patchAclForm({ saving: true });
        try {
            const res = await upsertIndexAcl({
                subject_type: aclForm.subject_type,
                subject_id: subjectId,
                target_type: aclForm.target_type,
                target_id: targetId,
                effect: aclForm.effect,
                can_index: toTriState(aclForm.can_index),
                can_search: toTriState(aclForm.can_search),
            });
            if (res.error || !res.data) {
                throw new Error(res.error || "Failed to save index ACL");
            }
            showEvent("success", `Saved index ACL #${res.data.id}`);
            patchAclForm({ subject_id: "", target_id: "" });
            await loadGovernanceExtras();
        } catch (err) {
            showEvent("error", err instanceof Error ? err.message : "Failed to save index ACL");
        } finally {
            patchAclForm({ saving: false });
        }
    }, [aclForm, patchAclForm, loadGovernanceExtras, showEvent]);

    const handleDeleteIndexAcl = useCallback(
        async (id: number) => {
            const res = await deleteIndexAcl(id);
            if (res.error) {
                showEvent("error", res.error);
                return;
            }
            showEvent("success", `Removed index ACL #${id}`);
            await loadGovernanceExtras();
        },
        [loadGovernanceExtras, showEvent],
    );

    const handleGrantAdminAssignment = useCallback(async () => {
        const userId = Number(adminForm.user_id);
        const domainId = adminForm.scope === "domain" ? Number(adminForm.domain_id) : null;
        if (!Number.isInteger(userId) || userId <= 0) {
            showEvent("error", "User ID must be a positive integer");
            return;
        }
        if (adminForm.scope === "domain" && (!domainId || !Number.isInteger(domainId) || domainId <= 0)) {
            showEvent("error", "Domain ID is required for domain-scoped admins");
            return;
        }
        patchAdminForm({ saving: true });
        try {
            const res = await grantAdminAssignment({
                user_id: userId,
                scope: adminForm.scope,
                domain_id: domainId,
                can_manage_users: adminForm.can_manage_users,
                can_manage_keys: adminForm.can_manage_keys,
            });
            if (res.error || !res.data) {
                throw new Error(res.error || "Failed to assign admin");
            }
            showEvent("success", `Assigned ${res.data.scope} admin #${res.data.id}`);
            patchAdminForm({ user_id: "", domain_id: "" });
            await loadGovernanceExtras();
        } catch (err) {
            showEvent("error", err instanceof Error ? err.message : "Failed to assign admin");
        } finally {
            patchAdminForm({ saving: false });
        }
    }, [adminForm, patchAdminForm, loadGovernanceExtras, showEvent]);

    const handleRevokeAdminAssignment = useCallback(
        async (id: number) => {
            const res = await revokeAdminAssignment(id);
            if (res.error) {
                showEvent("error", res.error);
                return;
            }
            showEvent("success", `Revoked admin assignment #${id}`);
            await loadGovernanceExtras();
        },
        [loadGovernanceExtras, showEvent],
    );

    return (
        <>
            {(section === "all" || section === "acl") && (
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between">
                        <span className="flex items-center gap-2">
                            <Shield size={16} /> Index &amp; Search ACL Overrides ({indexAcls.length})
                        </span>
                        <button
                            className="btn-desktop-secondary text-xs px-2 py-1 flex items-center gap-1"
                            onClick={() => void loadGovernanceExtras()}
                        >
                            <RefreshCw size={12} /> Refresh
                        </button>
                    </div>
                    {indexAcls.length > 0 && (
                        <div className="datagrid-wrapper">
                            <table className="datagrid-industrial">
                                <thead>
                                    <tr>
                                        <th>Subject</th>
                                        <th>Target</th>
                                        <th>Effect</th>
                                        <th>Index</th>
                                        <th>Search</th>
                                        <th className="text-right">Operations</th>
                                    </tr>
                                </thead>
                                <tbody>
                                    {indexAcls.map((entry) => (
                                        <tr key={entry.id}>
                                            <td>
                                                {entry.subject_type} #{entry.subject_id}
                                            </td>
                                            <td>
                                                {entry.target_type} #{entry.target_id}
                                            </td>
                                            <td className="uppercase">{entry.effect}</td>
                                            <td>
                                                {entry.can_index === null || entry.can_index === undefined
                                                    ? "inherit"
                                                    : entry.can_index
                                                      ? "allow"
                                                      : "deny"}
                                            </td>
                                            <td>
                                                {entry.can_search === null || entry.can_search === undefined
                                                    ? "inherit"
                                                    : entry.can_search
                                                      ? "allow"
                                                      : "deny"}
                                            </td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => void handleDeleteIndexAcl(entry.id)}
                                                    >
                                                        <Trash2 size={14} />
                                                    </button>
                                                </div>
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
                            value={aclForm.subject_type}
                            onChange={(e) => patchAclForm({ subject_type: e.target.value as "user" | "role" | "service", subject_id: "" })}
                        >
                            <option value="user">USER</option>
                            <option value="role">ROLE</option>
                            <option value="service">SERVICE</option>
                        </select>
                        <select
                            className="input-desktop w-48"
                            value={aclForm.subject_id}
                            onChange={(e) => patchAclForm({ subject_id: e.target.value })}
                        >
                            <option value="">Select {aclForm.subject_type} *</option>
                            {(aclForm.subject_type === "user" ? users : aclForm.subject_type === "role" ? roles : services).map((opt) => (
                                <option key={opt.id} value={opt.id}>
                                    {opt.label}
                                </option>
                            ))}
                        </select>
                        <select
                            className="input-desktop w-36"
                            value={aclForm.target_type}
                            onChange={(e) =>
                                patchAclForm({ target_type: e.target.value as "domain" | "directory" | "file", target_id: "" })
                            }
                        >
                            <option value="domain">DOMAIN</option>
                            <option value="directory">DIRECTORY</option>
                            <option value="file">FILE</option>
                        </select>
                        {aclForm.target_type === "domain" ? (
                            <select
                                className="input-desktop w-44"
                                value={aclForm.target_id}
                                onChange={(e) => patchAclForm({ target_id: e.target.value })}
                            >
                                <option value="">Select domain *</option>
                                {domains.map((d) => (
                                    <option key={d.id} value={d.id}>
                                        {d.label}
                                    </option>
                                ))}
                            </select>
                        ) : (
                            <input
                                className="input-desktop w-32"
                                placeholder="Target ID"
                                value={aclForm.target_id}
                                onChange={(e) => patchAclForm({ target_id: e.target.value })}
                            />
                        )}
                        <select
                            className="input-desktop w-28"
                            value={aclForm.effect}
                            onChange={(e) => patchAclForm({ effect: e.target.value as "grant" | "deny" })}
                        >
                            <option value="grant">GRANT</option>
                            <option value="deny">DENY</option>
                        </select>
                        <select
                            className="input-desktop w-36"
                            value={aclForm.can_index}
                            onChange={(e) => patchAclForm({ can_index: e.target.value as "inherit" | "true" | "false" })}
                        >
                            <option value="true">INDEX: ALLOW</option>
                            <option value="false">INDEX: DENY</option>
                            <option value="inherit">INDEX: INHERIT</option>
                        </select>
                        <select
                            className="input-desktop w-36"
                            value={aclForm.can_search}
                            onChange={(e) => patchAclForm({ can_search: e.target.value as "inherit" | "true" | "false" })}
                        >
                            <option value="true">SEARCH: ALLOW</option>
                            <option value="false">SEARCH: DENY</option>
                            <option value="inherit">SEARCH: INHERIT</option>
                        </select>
                        <button className="btn-desktop-primary" onClick={() => void handleSaveIndexAcl()} disabled={aclForm.saving}>
                            <Plus size={16} />
                            <span>&nbsp;Save ACL</span>
                        </button>
                    </div>
                </div>
            )}

            {(section === "all" || section === "admins") && (
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between">
                        <span className="flex items-center gap-2">
                            <Shield size={16} /> Delegated Admin Assignments ({adminAssignments.length})
                        </span>
                    </div>
                    {adminAssignments.length > 0 && (
                        <div className="datagrid-wrapper">
                            <table className="datagrid-industrial">
                                <thead>
                                    <tr>
                                        <th>ID</th>
                                        <th>User ID</th>
                                        <th>Scope</th>
                                        <th>Domain ID</th>
                                        <th>Users</th>
                                        <th>Keys</th>
                                        <th className="text-right">Operations</th>
                                    </tr>
                                </thead>
                                <tbody>
                                    {adminAssignments.map((a) => (
                                        <tr key={a.id}>
                                            <td>#{a.id}</td>
                                            <td>#{a.user_id}</td>
                                            <td className="uppercase">{a.scope}</td>
                                            <td>{a.domain_id ? `#${a.domain_id}` : "—"}</td>
                                            <td>{a.can_manage_users ? "yes" : "no"}</td>
                                            <td>{a.can_manage_keys ? "yes" : "no"}</td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => void handleRevokeAdminAssignment(a.id)}
                                                    >
                                                        <Trash2 size={14} />
                                                    </button>
                                                </div>
                                            </td>
                                        </tr>
                                    ))}
                                </tbody>
                            </table>
                        </div>
                    )}
                    <div className="query-controls-row admin-mt-1-5">
                        <select
                            className="input-desktop w-56"
                            value={adminForm.user_id}
                            onChange={(e) => patchAdminForm({ user_id: e.target.value })}
                        >
                            <option value="">Select user *</option>
                            {users.map((u) => (
                                <option key={u.id} value={u.id}>
                                    {u.label}
                                </option>
                            ))}
                        </select>
                        <select
                            className="input-desktop w-40"
                            value={adminForm.scope}
                            onChange={(e) => patchAdminForm({ scope: e.target.value as "organisation" | "domain" })}
                        >
                            <option value="domain">DOMAIN ADMIN</option>
                            <option value="organisation">ORG ADMIN</option>
                        </select>
                        {adminForm.scope === "domain" && (
                            <select
                                className="input-desktop w-44"
                                value={adminForm.domain_id}
                                onChange={(e) => patchAdminForm({ domain_id: e.target.value })}
                            >
                                <option value="">Select domain *</option>
                                {domains.map((d) => (
                                    <option key={d.id} value={d.id}>
                                        {d.label}
                                    </option>
                                ))}
                            </select>
                        )}
                        <label className="admin-config-check">
                            <input
                                type="checkbox"
                                checked={adminForm.can_manage_users}
                                onChange={(e) => patchAdminForm({ can_manage_users: e.target.checked })}
                            />
                            <span>Manage users</span>
                        </label>
                        <label className="admin-config-check">
                            <input
                                type="checkbox"
                                checked={adminForm.can_manage_keys}
                                onChange={(e) => patchAdminForm({ can_manage_keys: e.target.checked })}
                            />
                            <span>Manage keys</span>
                        </label>
                        <button
                            className="btn-desktop-primary"
                            onClick={() => void handleGrantAdminAssignment()}
                            disabled={adminForm.saving}
                        >
                            <Plus size={16} />
                            <span>&nbsp;Assign Admin</span>
                        </button>
                    </div>
                </div>
            )}
        </>
    );
}
