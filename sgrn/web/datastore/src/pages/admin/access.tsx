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
    const { showEvent } = useEvent();
    const [rows, setRows] = useState<DomainPermission[]>([]);
    const [searchEmail, setSearchEmail] = useState("");
    const [searchDomain, setSearchDomain] = useState("");
    const [accessView, setAccessView] = useQueryTab<"grants" | "roles" | "acl" | "admins">("access", "grants", ACCESS_VIEWS);
    const [loading, setLoading] = useState(false);
    const [armingDelete, setArmingDelete] = useState<number | null>(null);

    const [grantForm, setGrantForm] = useState<GrantFormState>(INITIAL_GRANT_FORM);
    const patchGrantForm = useCallback((t_patch: Partial<GrantFormState>) => setGrantForm((prev) => ({ ...prev, ...t_patch })), []);

    const load = useCallback(async () => {
        setLoading(true);
        try {
            const result = await fetchPermissions({ email: searchEmail, domain: searchDomain });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load permissions");
            }
            setRows(result.data.permissions);
        } catch (error) {
            console.error("Failed to fetch permissions:", error);
            showEvent("error", "Unable to load domain permissions");
        } finally {
            setLoading(false);
        }
    }, [searchEmail, searchDomain, showEvent]);

    const handleGrant = useCallback(async () => {
        if (!grantForm.id.trim() || !grantForm.domain.trim()) {
            showEvent("error", "User (id or email) and domain are required");
            return;
        }
        patchGrantForm({ saving: true });
        try {
            const idNum = Number(grantForm.id.trim());
            const body: {
                user_id?: number;
                email?: string;
                domain: string;
                allowed_subpath: string;
            } & GrantPermissions = {
                domain: grantForm.domain.trim(),
                allowed_subpath: grantForm.subpath.trim() || "/",
                ...grantForm.perms,
            };
            if (Number.isInteger(idNum) && idNum > 0 && String(idNum) === grantForm.id.trim()) {
                body.user_id = idNum;
            } else {
                body.email = grantForm.id.trim();
            }
            const result = await grantPermission(body);
            if (result.error || !result.data) {
                throw new Error(result.error || "Grant failed");
            }
            showEvent("success", `Access granted: ${result.data.email} → ${result.data.domain}`);
            if (result.data.note) {
                showEvent("warning", result.data.note);
            }
            setGrantForm(INITIAL_GRANT_FORM);
            await load();
        } catch (error) {
            showEvent("error", error instanceof Error ? error.message : "Grant failed");
        } finally {
            patchGrantForm({ saving: false });
        }
    }, [grantForm, patchGrantForm, load, showEvent]);

    const handleRevoke = useCallback(
        async (t_row: DomainPermission) => {
            if (armingDelete !== t_row.id) {
                setArmingDelete(t_row.id);
                return;
            }
            setArmingDelete(null);
            try {
                const result = await revokePermission({ id: t_row.id });
                if (result.error || !result.data) {
                    throw new Error(result.error || "Revoke failed");
                }
                showEvent("success", `Revoked: ${t_row.email} → ${t_row.domain}`);
                if (result.data.warning) {
                    showEvent("warning", result.data.warning);
                }
                await load();
            } catch (error) {
                showEvent("error", error instanceof Error ? error.message : "Revoke failed");
            }
        },
        [armingDelete, load, showEvent],
    );

    useEffect(() => {
        void load();
    }, [load]);

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <button
                        className={`admin-mode-btn ${accessView === "grants" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("grants")}
                    >
                        <KeyRound size={15} /> <span>Domain Grants</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${accessView === "roles" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("roles")}
                    >
                        <Shield size={15} /> <span>RBAC Roles</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${accessView === "acl" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("acl")}
                    >
                        <span>Index &amp; Search ACLs</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${accessView === "admins" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setAccessView("admins")}
                    >
                        <span>Delegated Admins</span>
                    </button>
                </div>
            </div>

            {accessView === "grants" && (
                <>
                    <div className="query-controls">
                        <div className="query-controls-row">
                            <input
                                className="input-desktop flex-1"
                                placeholder="Search email"
                                value={searchEmail}
                                onChange={(e) => setSearchEmail(e.target.value)}
                                onKeyDown={(e) => {
                                    if (e.key === "Enter") load();
                                }}
                            />
                            <input
                                className="input-desktop w-64"
                                placeholder="Domain"
                                value={searchDomain}
                                onChange={(e) => setSearchDomain(e.target.value)}
                                onKeyDown={(e) => {
                                    if (e.key === "Enter") load();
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
                                        {rows.map((r) => (
                                            <tr key={r.id}>
                                                <td>
                                                    <div className="admin-cell-bold">{r.email}</div>
                                                    <div className="admin-cell-muted">
                                                        #{r.user_id} · {r.organisation}
                                                    </div>
                                                </td>
                                                <td className="admin-cell-primary">{r.domain}</td>
                                                <td>
                                                    <code>{r.allowed_subpath}</code>
                                                </td>
                                                <td>
                                                    <div className="admin-inline-row">
                                                        {PERMISSION_FIELDS.map(({ key, label, badgeClass }) => (
                                                            <span
                                                                key={key}
                                                                className={`perm-badge ${badgeClass} ${r[key] ? "" : "perm-badge--off"}`}
                                                            >
                                                                {label}
                                                            </span>
                                                        ))}
                                                    </div>
                                                </td>
                                                <td>
                                                    <div className="admin-actions-right">
                                                        <button
                                                            className={`btn-desktop h-7 px-3 ${armingDelete === r.id ? "btn-desktop-primary btn-desktop--danger" : ""}`}
                                                            onClick={() => handleRevoke(r)}
                                                        >
                                                            {armingDelete === r.id ? "Confirm Revoke" : <Trash2 size={14} />}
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
                                value={grantForm.id}
                                onChange={(e) => patchGrantForm({ id: e.target.value })}
                            />
                            <input
                                className="input-desktop w-64"
                                placeholder="Domain"
                                value={grantForm.domain}
                                onChange={(e) => patchGrantForm({ domain: e.target.value })}
                            />
                            <input
                                className="input-desktop w-64"
                                placeholder="Subpath (default /)"
                                value={grantForm.subpath}
                                onChange={(e) => patchGrantForm({ subpath: e.target.value })}
                            />
                            {PERMISSION_FIELDS.map(({ key, label }) => (
                                <label key={key} className="admin-config-check">
                                    <input
                                        type="checkbox"
                                        checked={grantForm.perms[key]}
                                        onChange={(e) =>
                                            setGrantForm((prev) => ({ ...prev, perms: { ...prev.perms, [key]: e.target.checked } }))
                                        }
                                    />
                                    <span>{label}</span>
                                </label>
                            ))}
                            <button className="btn-desktop-primary" onClick={handleGrant} disabled={grantForm.saving}>
                                {grantForm.saving ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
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

            {accessView === "roles" && <RolesPanel />}
            {accessView === "acl" && <GovernancePanels section="acl" />}
            {accessView === "admins" && <GovernancePanels section="admins" />}
        </div>
    );
}
