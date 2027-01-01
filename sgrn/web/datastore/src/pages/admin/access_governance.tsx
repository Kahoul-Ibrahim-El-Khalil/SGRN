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

export function GovernancePanels({ section: t_section = "all" }: { section?: "acl" | "admins" | "all" }) {
    const { showEvent: show_event } = useEvent();
    const [index_acls, setIndexAcls] = useState<IndexAclEntry[]>([]);
    const [acl_form, setAclForm] = useState<IndexAclFormState>(INITIAL_INDEX_ACL_FORM);
    const patchAclForm = useCallback((t_patch: Partial<IndexAclFormState>) => setAclForm((t_prev) => ({ ...t_prev, ...t_patch })), []);

    const [admin_assignments, setAdminAssignments] = useState<AdminAssignment[]>([]);
    const [admin_form, setAdminForm] = useState<AdminAssignFormState>(INITIAL_ADMIN_ASSIGN_FORM);
    const patchAdminForm = useCallback(
        (t_patch: Partial<AdminAssignFormState>) => setAdminForm((t_prev) => ({ ...t_prev, ...t_patch })),
        [],
    );

    const [users, setUsers] = useState<PickerOption[]>([]);
    const [services, setServices] = useState<PickerOption[]>([]);
    const [roles, setRoles] = useState<PickerOption[]>([]);
    const [domains, setDomains] = useState<PickerOption[]>([]);

    const loadGovernanceExtras = useCallback(async () => {
        const [acl_res, adm_res] = await Promise.all([fetchIndexAcl(), fetchAdminAssignments()]);
        if (acl_res.data?.entries) setIndexAcls(acl_res.data.entries);
        if (Array.isArray(adm_res.data)) setAdminAssignments(adm_res.data);
    }, []);

    const loadPickers = useCallback(async () => {
        const [roles_res, users_res, svc_res, dom_res] = await Promise.all([
            fetchRoles(),
            authenticatedFetch("/api/v1/users").catch(() => null),
            authenticatedFetch("/api/v1/automated-services").catch(() => null),
            authenticatedFetch("/api/v1/domains").catch(() => null),
        ]);
        if (roles_res.data?.roles) {
            setRoles(roles_res.data.roles.map((t_r) => ({ id: t_r.id, label: `#${t_r.id} ${t_r.name}` })));
        }
        const parseList = async (t_res: Response | null, t_field: string, t_fallback: string): Promise<PickerOption[]> => {
            if (!t_res || !t_res.ok) return [];
            const data = await readBody(t_res);
            if (!Array.isArray(data)) return [];
            return data
                .map((t_row: Record<string, unknown>) => ({
                    id: Number(t_row.id) || 0,
                    label: `#${t_row.id} ${String(t_row[t_field] || `${t_fallback} #${t_row.id}`)}`,
                }))
                .filter((t_x) => t_x.id > 0);
        };
        const [u_opts, s_opts, d_opts] = await Promise.all([
            parseList(users_res, "email", "user"),
            parseList(svc_res, "name", "service"),
            parseList(dom_res, "name", "domain"),
        ]);
        setUsers(u_opts);
        setServices(s_opts);
        setDomains(d_opts);
    }, []);

    useEffect(() => {
        void loadPickers();
        void loadGovernanceExtras();
    }, [loadPickers, loadGovernanceExtras]);

    const handleSaveIndexAcl = useCallback(async () => {
        const subjectId = Number(acl_form.subject_id);
        const targetId = Number(acl_form.target_id);
        if (!Number.isInteger(subjectId) || subjectId <= 0 || !Number.isInteger(targetId) || targetId <= 0) {
            show_event("error", "Subject ID and Target ID must be positive integers");
            return;
        }
        const toTriState = (t_v: "inherit" | "true" | "false"): boolean | null => (t_v === "inherit" ? null : t_v === "true");

        patchAclForm({ saving: true });
        try {
            const res = await upsertIndexAcl({
                subject_type: acl_form.subject_type,
                subject_id: subjectId,
                target_type: acl_form.target_type,
                target_id: targetId,
                effect: acl_form.effect,
                can_index: toTriState(acl_form.can_index),
                can_search: toTriState(acl_form.can_search),
            });
            if (res.error || !res.data) {
                throw new Error(res.error || "Failed to save index ACL");
            }
            show_event("success", `Saved index ACL #${res.data.id}`);
            patchAclForm({ subject_id: "", target_id: "" });
            await loadGovernanceExtras();
        } catch (err) {
            show_event("error", err instanceof Error ? err.message : "Failed to save index ACL");
        } finally {
            patchAclForm({ saving: false });
        }
    }, [acl_form, patchAclForm, loadGovernanceExtras, show_event]);

    const handleDeleteIndexAcl = useCallback(
        async (t_id: number) => {
            const res = await deleteIndexAcl(t_id);
            if (res.error) {
                show_event("error", res.error);
                return;
            }
            show_event("success", `Removed index ACL #${t_id}`);
            await loadGovernanceExtras();
        },
        [loadGovernanceExtras, show_event],
    );

    const handleGrantAdminAssignment = useCallback(async () => {
        const userId = Number(admin_form.user_id);
        const domainId = admin_form.scope === "domain" ? Number(admin_form.domain_id) : null;
        if (!Number.isInteger(userId) || userId <= 0) {
            show_event("error", "User ID must be a positive integer");
            return;
        }
        if (admin_form.scope === "domain" && (!domainId || !Number.isInteger(domainId) || domainId <= 0)) {
            show_event("error", "Domain ID is required for domain-scoped admins");
            return;
        }
        patchAdminForm({ saving: true });
        try {
            const res = await grantAdminAssignment({
                user_id: userId,
                scope: admin_form.scope,
                domain_id: domainId,
                can_manage_users: admin_form.can_manage_users,
                can_manage_keys: admin_form.can_manage_keys,
            });
            if (res.error || !res.data) {
                throw new Error(res.error || "Failed to assign admin");
            }
            show_event("success", `Assigned ${res.data.scope} admin #${res.data.id}`);
            patchAdminForm({ user_id: "", domain_id: "" });
            await loadGovernanceExtras();
        } catch (err) {
            show_event("error", err instanceof Error ? err.message : "Failed to assign admin");
        } finally {
            patchAdminForm({ saving: false });
        }
    }, [admin_form, patchAdminForm, loadGovernanceExtras, show_event]);

    const handleRevokeAdminAssignment = useCallback(
        async (t_id: number) => {
            const res = await revokeAdminAssignment(t_id);
            if (res.error) {
                show_event("error", res.error);
                return;
            }
            show_event("success", `Revoked admin assignment #${t_id}`);
            await loadGovernanceExtras();
        },
        [loadGovernanceExtras, show_event],
    );

    return (
        <>
            {(t_section === "all" || t_section === "acl") && (
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between">
                        <span className="flex items-center gap-2">
                            <Shield size={16} /> Index &amp; Search ACL Overrides ({index_acls.length})
                        </span>
                        <button
                            className="btn-desktop-secondary text-xs px-2 py-1 flex items-center gap-1"
                            onClick={() => void loadGovernanceExtras()}
                        >
                            <RefreshCw size={12} /> Refresh
                        </button>
                    </div>
                    {index_acls.length > 0 && (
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
                                    {index_acls.map((t_entry) => (
                                        <tr key={t_entry.id}>
                                            <td>
                                                {t_entry.subject_type} #{t_entry.subject_id}
                                            </td>
                                            <td>
                                                {t_entry.target_type} #{t_entry.target_id}
                                            </td>
                                            <td className="uppercase">{t_entry.effect}</td>
                                            <td>
                                                {t_entry.can_index === null || t_entry.can_index === undefined
                                                    ? "inherit"
                                                    : t_entry.can_index
                                                      ? "allow"
                                                      : "deny"}
                                            </td>
                                            <td>
                                                {t_entry.can_search === null || t_entry.can_search === undefined
                                                    ? "inherit"
                                                    : t_entry.can_search
                                                      ? "allow"
                                                      : "deny"}
                                            </td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => void handleDeleteIndexAcl(t_entry.id)}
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
                            value={acl_form.subject_type}
                            onChange={(t_e) =>
                                patchAclForm({ subject_type: t_e.target.value as "user" | "role" | "service", subject_id: "" })
                            }
                        >
                            <option value="user">USER</option>
                            <option value="role">ROLE</option>
                            <option value="service">SERVICE</option>
                        </select>
                        <select
                            className="input-desktop w-48"
                            value={acl_form.subject_id}
                            onChange={(t_e) => patchAclForm({ subject_id: t_e.target.value })}
                        >
                            <option value="">Select {acl_form.subject_type} *</option>
                            {(acl_form.subject_type === "user" ? users : acl_form.subject_type === "role" ? roles : services).map(
                                (t_opt) => (
                                    <option key={t_opt.id} value={t_opt.id}>
                                        {t_opt.label}
                                    </option>
                                ),
                            )}
                        </select>
                        <select
                            className="input-desktop w-36"
                            value={acl_form.target_type}
                            onChange={(t_e) =>
                                patchAclForm({ target_type: t_e.target.value as "domain" | "directory" | "file", target_id: "" })
                            }
                        >
                            <option value="domain">DOMAIN</option>
                            <option value="directory">DIRECTORY</option>
                            <option value="file">FILE</option>
                        </select>
                        {acl_form.target_type === "domain" ? (
                            <select
                                className="input-desktop w-44"
                                value={acl_form.target_id}
                                onChange={(t_e) => patchAclForm({ target_id: t_e.target.value })}
                            >
                                <option value="">Select domain *</option>
                                {domains.map((t_d) => (
                                    <option key={t_d.id} value={t_d.id}>
                                        {t_d.label}
                                    </option>
                                ))}
                            </select>
                        ) : (
                            <input
                                className="input-desktop w-32"
                                placeholder="Target ID"
                                value={acl_form.target_id}
                                onChange={(t_e) => patchAclForm({ target_id: t_e.target.value })}
                            />
                        )}
                        <select
                            className="input-desktop w-28"
                            value={acl_form.effect}
                            onChange={(t_e) => patchAclForm({ effect: t_e.target.value as "grant" | "deny" })}
                        >
                            <option value="grant">GRANT</option>
                            <option value="deny">DENY</option>
                        </select>
                        <select
                            className="input-desktop w-36"
                            value={acl_form.can_index}
                            onChange={(t_e) => patchAclForm({ can_index: t_e.target.value as "inherit" | "true" | "false" })}
                        >
                            <option value="true">INDEX: ALLOW</option>
                            <option value="false">INDEX: DENY</option>
                            <option value="inherit">INDEX: INHERIT</option>
                        </select>
                        <select
                            className="input-desktop w-36"
                            value={acl_form.can_search}
                            onChange={(t_e) => patchAclForm({ can_search: t_e.target.value as "inherit" | "true" | "false" })}
                        >
                            <option value="true">SEARCH: ALLOW</option>
                            <option value="false">SEARCH: DENY</option>
                            <option value="inherit">SEARCH: INHERIT</option>
                        </select>
                        <button className="btn-desktop-primary" onClick={() => void handleSaveIndexAcl()} disabled={acl_form.saving}>
                            <Plus size={16} />
                            <span>&nbsp;Save ACL</span>
                        </button>
                    </div>
                </div>
            )}

            {(t_section === "all" || t_section === "admins") && (
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between">
                        <span className="flex items-center gap-2">
                            <Shield size={16} /> Delegated Admin Assignments ({admin_assignments.length})
                        </span>
                    </div>
                    {admin_assignments.length > 0 && (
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
                                    {admin_assignments.map((t_a) => (
                                        <tr key={t_a.id}>
                                            <td>#{t_a.id}</td>
                                            <td>#{t_a.user_id}</td>
                                            <td className="uppercase">{t_a.scope}</td>
                                            <td>{t_a.domain_id ? `#${t_a.domain_id}` : "—"}</td>
                                            <td>{t_a.can_manage_users ? "yes" : "no"}</td>
                                            <td>{t_a.can_manage_keys ? "yes" : "no"}</td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => void handleRevokeAdminAssignment(t_a.id)}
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
                            value={admin_form.user_id}
                            onChange={(t_e) => patchAdminForm({ user_id: t_e.target.value })}
                        >
                            <option value="">Select user *</option>
                            {users.map((t_u) => (
                                <option key={t_u.id} value={t_u.id}>
                                    {t_u.label}
                                </option>
                            ))}
                        </select>
                        <select
                            className="input-desktop w-40"
                            value={admin_form.scope}
                            onChange={(t_e) => patchAdminForm({ scope: t_e.target.value as "organisation" | "domain" })}
                        >
                            <option value="domain">DOMAIN ADMIN</option>
                            <option value="organisation">ORG ADMIN</option>
                        </select>
                        {admin_form.scope === "domain" && (
                            <select
                                className="input-desktop w-44"
                                value={admin_form.domain_id}
                                onChange={(t_e) => patchAdminForm({ domain_id: t_e.target.value })}
                            >
                                <option value="">Select domain *</option>
                                {domains.map((t_d) => (
                                    <option key={t_d.id} value={t_d.id}>
                                        {t_d.label}
                                    </option>
                                ))}
                            </select>
                        )}
                        <label className="admin-config-check">
                            <input
                                type="checkbox"
                                checked={admin_form.can_manage_users}
                                onChange={(t_e) => patchAdminForm({ can_manage_users: t_e.target.checked })}
                            />
                            <span>Manage users</span>
                        </label>
                        <label className="admin-config-check">
                            <input
                                type="checkbox"
                                checked={admin_form.can_manage_keys}
                                onChange={(t_e) => patchAdminForm({ can_manage_keys: t_e.target.checked })}
                            />
                            <span>Manage keys</span>
                        </label>
                        <button
                            className="btn-desktop-primary"
                            onClick={() => void handleGrantAdminAssignment()}
                            disabled={admin_form.saving}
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
