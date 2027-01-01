import { useState, useCallback, useEffect } from "react";
import { Loader2, Search, Plus, Trash2, RefreshCw, KeyRound, Shield } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { fetchPermissions, grantPermission, revokePermission, type DomainPermission } from "@/backend/api/permissions";
import { RolesPanel } from "./access_roles";
import { GovernancePanels } from "./access_governance";
import { useQueryTab } from "@/pages/admin/hooks/useQueryTab";

type GrantPermissions = {
    can_read: boolean;
    can_write: boolean;
    can_delete: boolean;
    can_index: boolean;
    can_search: boolean;
};

const DEFAULT_GRANT_PERMS: GrantPermissions = {
    can_read: true,
    can_write: true,
    can_delete: false,
    can_index: false,
    can_search: true,
};

interface GrantFormState {
    id: string;
    domain: string;
    subpath: string;
    perms: GrantPermissions;
    saving: boolean;
}
const INITIAL_GRANT_FORM: GrantFormState = { id: "", domain: "", subpath: "/", perms: DEFAULT_GRANT_PERMS, saving: false };

const PERMISSION_FIELDS: ReadonlyArray<{ key: keyof GrantPermissions; label: string; badgeClass: string }> = [
    { key: "can_read", label: "READ", badgeClass: "perm-badge--read" },
    { key: "can_write", label: "WRITE", badgeClass: "perm-badge--write" },
    { key: "can_delete", label: "DELETE", badgeClass: "perm-badge--delete" },
    { key: "can_index", label: "INDEX", badgeClass: "perm-badge--index" },
    { key: "can_search", label: "SEARCH", badgeClass: "perm-badge--search" },
];

const ACCESS_VIEWS = ["grants", "roles", "acl", "admins"] as const;

export default function PermissionsPanel() {
    const { showEvent: show_event } = useEvent();
    const [rows, setRows] = useState<DomainPermission[]>([]);
    const [search_email, setSearchEmail] = useState("");
    const [search_domain, setSearchDomain] = useState("");
    const [access_view, setAccessView] = useQueryTab<"grants" | "roles" | "acl" | "admins">("access", "grants", ACCESS_VIEWS);
    const [loading, setLoading] = useState(false);
    const [arming_delete, setArmingDelete] = useState<number | null>(null);

    const [grant_form, setGrantForm] = useState<GrantFormState>(INITIAL_GRANT_FORM);
    const patchGrantForm = useCallback((t_patch: Partial<GrantFormState>) => setGrantForm((t_prev) => ({ ...t_prev, ...t_patch })), []);

    const load = useCallback(async () => {
        setLoading(true);
        try {
            const result = await fetchPermissions({ email: search_email, domain: search_domain });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load permissions");
            }
            setRows(result.data.permissions);
        } catch (error) {
            console.error("Failed to fetch permissions:", error);
            show_event("error", "Unable to load domain permissions");
        } finally {
            setLoading(false);
        }
    }, [search_email, search_domain, show_event]);

    const handleGrant = useCallback(async () => {
        if (!grant_form.id.trim() || !grant_form.domain.trim()) {
            show_event("error", "User (id or email) and domain are required");
            return;
        }
        patchGrantForm({ saving: true });
        try {
            const id_num = Number(grant_form.id.trim());
            const body: {
                user_id?: number;
                email?: string;
                domain: string;
                allowed_subpath: string;
            } & GrantPermissions = {
                domain: grant_form.domain.trim(),
                allowed_subpath: grant_form.subpath.trim() || "/",
                ...grant_form.perms,
            };
            if (Number.isInteger(id_num) && id_num > 0 && String(id_num) === grant_form.id.trim()) {
                body.user_id = id_num;
            } else {
                body.email = grant_form.id.trim();
            }
            const result = await grantPermission(body);
            if (result.error || !result.data) {
                throw new Error(result.error || "Grant failed");
            }
            show_event("success", `Access granted: ${result.data.email} → ${result.data.domain}`);
            if (result.data.note) {
                show_event("warning", result.data.note);
            }
            setGrantForm(INITIAL_GRANT_FORM);
            await load();
        } catch (error) {
            show_event("error", error instanceof Error ? error.message : "Grant failed");
        } finally {
            patchGrantForm({ saving: false });
        }
    }, [grant_form, patchGrantForm, load, show_event]);

    const handleRevoke = useCallback(
        async (t_row: DomainPermission) => {
            if (arming_delete !== t_row.id) {
                setArmingDelete(t_row.id);
                return;
            }
            setArmingDelete(null);
            try {
                const result = await revokePermission({ id: t_row.id });
                if (result.error || !result.data) {
                    throw new Error(result.error || "Revoke failed");
                }
                show_event("success", `Revoked: ${t_row.email} → ${t_row.domain}`);
                if (result.data.warning) {
                    show_event("warning", result.data.warning);
                }
                await load();
            } catch (error) {
                show_event("error", error instanceof Error ? error.message : "Revoke failed");
            }
        },
        [arming_delete, load, show_event],
    );

    useEffect(() => {
        void load();
    }, [load]);

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <button
                        className={`admin-mode-btn ${access_view === "grants" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("grants")}
                    >
                        <KeyRound size={15} /> <span>Domain Grants</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${access_view === "roles" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("roles")}
                    >
                        <Shield size={15} /> <span>RBAC Roles</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${access_view === "acl" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("acl")}
                    >
                        <span>Index &amp; Search ACLs</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${access_view === "admins" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("admins")}
                    >
                        <span>Delegated Admins</span>
                    </button>
                </div>
            </div>

            {access_view === "grants" && (
                <>
                    <div className="query-controls">
                        <div className="query-controls-row">
                            <input
                                className="input-desktop flex-1"
                                placeholder="Search email"
                                value={search_email}
                                onChange={(t_e) => setSearchEmail(t_e.target.value)}
                                onKeyDown={(t_e) => {
                                    if (t_e.key === "Enter") load();
                                }}
                            />
                            <input
                                className="input-desktop w-64"
                                placeholder="Domain"
                                value={search_domain}
                                onChange={(t_e) => setSearchDomain(t_e.target.value)}
                                onKeyDown={(t_e) => {
                                    if (t_e.key === "Enter") load();
                                }}
                            />
                            <button className="btn-desktop-primary w-12" onClick={load} disabled={loading}>
                                {loading ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                            </button>
                        </div>
                    </div>

                    {rows.length > 0 && (
                        <div className="roster-card">
                            <div className="roster-title flex items-center justify-between">
                                <span>
                                    Domain Grants — {rows.length} ROW{rows.length === 1 ? "" : "S"}
                                </span>
                                <button
                                    className="btn-desktop-secondary text-xs px-2 py-1 flex items-center gap-1"
                                    onClick={load}
                                    disabled={loading}
                                >
                                    <RefreshCw size={12} className={loading ? "animate-spin" : ""} /> Refresh
                                </button>
                            </div>
                            <div className="datagrid-wrapper">
                                <table className="datagrid-industrial">
                                    <thead>
                                        <tr>
                                            <th>User</th>
                                            <th>Domain</th>
                                            <th>Subpath</th>
                                            <th>Capabilities</th>
                                            <th className="text-right">Operations</th>
                                        </tr>
                                    </thead>
                                    <tbody>
                                        {rows.map((t_r) => (
                                            <tr key={t_r.id}>
                                                <td>
                                                    <div className="admin-cell-bold">{t_r.email}</div>
                                                    <div className="admin-cell-muted">
                                                        #{t_r.user_id} · {t_r.organisation}
                                                    </div>
                                                </td>
                                                <td className="admin-cell-primary">{t_r.domain}</td>
                                                <td>
                                                    <code>{t_r.allowed_subpath}</code>
                                                </td>
                                                <td>
                                                    <div className="admin-inline-row">
                                                        {PERMISSION_FIELDS.map(
                                                            ({ key: t_key, label: t_label, badgeClass: t_badge_class }) => (
                                                                <span
                                                                    key={t_key}
                                                                    className={`perm-badge ${t_badge_class} ${t_r[t_key] ? "" : "perm-badge--off"}`}
                                                                >
                                                                    {t_label}
                                                                </span>
                                                            ),
                                                        )}
                                                    </div>
                                                </td>
                                                <td>
                                                    <div className="admin-actions-right">
                                                        <button
                                                            className={`btn-desktop h-7 px-3 ${arming_delete === t_r.id ? "btn-desktop-primary btn-desktop--danger" : ""}`}
                                                            onClick={() => handleRevoke(t_r)}
                                                        >
                                                            {arming_delete === t_r.id ? "Confirm Revoke" : <Trash2 size={14} />}
                                                        </button>
                                                    </div>
                                                </td>
                                            </tr>
                                        ))}
                                    </tbody>
                                </table>
                            </div>
                        </div>
                    )}

                    <div className="roster-card">
                        <div className="roster-title flex items-center gap-2">
                            <Plus size={16} /> Grant Domain Access
                        </div>
                        <div className="query-controls-row">
                            <input
                                className="input-desktop w-64"
                                placeholder="User ID or email"
                                value={grant_form.id}
                                onChange={(t_e) => patchGrantForm({ id: t_e.target.value })}
                            />
                            <input
                                className="input-desktop w-64"
                                placeholder="Domain"
                                value={grant_form.domain}
                                onChange={(t_e) => patchGrantForm({ domain: t_e.target.value })}
                            />
                            <input
                                className="input-desktop w-64"
                                placeholder="Subpath (default /)"
                                value={grant_form.subpath}
                                onChange={(t_e) => patchGrantForm({ subpath: t_e.target.value })}
                            />
                            {PERMISSION_FIELDS.map(({ key: t_key, label: t_label }) => (
                                <label key={t_key} className="admin-config-check">
                                    <input
                                        type="checkbox"
                                        checked={grant_form.perms[t_key]}
                                        onChange={(t_e) =>
                                            setGrantForm((t_prev) => ({
                                                ...t_prev,
                                                perms: { ...t_prev.perms, [t_key]: t_e.target.checked },
                                            }))
                                        }
                                    />
                                    <span>{t_label}</span>
                                </label>
                            ))}
                            <button className="btn-desktop-primary" onClick={handleGrant} disabled={grant_form.saving}>
                                {grant_form.saving ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                                <span>&nbsp;Grant</span>
                            </button>
                        </div>
                    </div>

                    <div className="query-help">
                        <strong>Zero-trust:</strong> a user with no grant row for a domain is denied outright — granting the first row is
                        what unlocks them, revoking the last one locks them out again. Subpath sandboxes them inside one tree; the domain
                        must already exist in the user's organisation.
                    </div>
                </>
            )}

            {access_view === "roles" && <RolesPanel />}
            {access_view === "acl" && <GovernancePanels section="acl" />}
            {access_view === "admins" && <GovernancePanels section="admins" />}
        </div>
    );
}
