import { useState, useCallback, useEffect } from "react";
import { Loader2, Plus, Trash2, Save, Lock, RefreshCw, ChevronDown, ChevronUp, ShieldAlert } from "lucide-react";
import { UserStatus } from "@/types";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, jsonBody, readBody, type ApiErrorBody } from "@/backend/api/fetcher";
import type { UsersUpdateRequest } from "@sgrn/datastore/crud-requests";
import type { RegisterUserRequest } from "@sgrn/datastore/requests";
import { resetUserPassword, setUserStatus, deleteUser } from "@/backend/api/accountAdmin";
import { errorMessage } from "@/lib/errors";
import { statusBadgeLabel, type DomainRecord } from "./accounts_shared";

// ============================================================================
// USER CONFIGURATION
// ============================================================================

interface UserRecord {
    id: number;
    first_name: string;
    family_name: string;
    email: string;
    phone_number?: string | null;
    role?: string | null;
    domain?: string | null;
    status?: string | null;
    is_platform_admin?: boolean;
    can_read_personal?: boolean;
    can_write_personal?: boolean;
    can_delete_personal?: boolean;
    storage_limit?: number | null;
}

interface UserDraft {
    first_name: string;
    family_name: string;
    phone_number: string;
    domain: string;
    status: string;
    can_read_personal: boolean;
    can_write_personal: boolean;
    can_delete_personal: boolean;
}

function draftForUser(t_user: UserRecord): UserDraft {
    return {
        first_name: t_user.first_name ?? "",
        family_name: t_user.family_name ?? "",
        phone_number: t_user.phone_number ?? "",
        domain: t_user.domain ?? "",
        status: t_user.status ?? UserStatus.ACTIVE,
        can_read_personal: t_user.can_read_personal ?? false,
        can_write_personal: t_user.can_write_personal ?? false,
        can_delete_personal: t_user.can_delete_personal ?? false,
    };
}

export function UserConfigPanel() {
    const { showEvent } = useEvent();
    const [users, setUsers] = useState<UserRecord[]>([]);
    const [domains, setDomains] = useState<DomainRecord[]>([]);
    const [search, setSearch] = useState("");
    const [loading, setLoading] = useState(false);
    const [editingId, setEditingId] = useState<number | null>(null);
    const [drafts, setDrafts] = useState<Record<number, UserDraft>>({});
    const [savingId, setSavingId] = useState<number | null>(null);

    const load = useCallback(async () => {
        setLoading(true);
        setEditingId(null);
        setDrafts({});
        try {
            const res = await authenticatedFetch("/api/v1/users");
            if (!res.ok) {
                throw new Error(`Failed to load user roster (HTTP ${res.status})`);
            }
            const data = await readBody<UserRecord[]>(res);
            if (!Array.isArray(data)) {
                throw new Error("Unexpected user list format");
            }
            setUsers(data as UserRecord[]);
            const resDom = await authenticatedFetch("/api/v1/domains");
            if (resDom.ok) {
                const domData = await readBody<DomainRecord[]>(resDom);
                if (Array.isArray(domData)) {
                    setDomains(domData as DomainRecord[]);
                }
            }
        } catch (err: unknown) {
            console.error("Failed to load users:", err);
            showEvent("error", errorMessage(err, "Unable to load user roster"));
        } finally {
            setLoading(false);
        }
    }, [showEvent]);

    const loadDomains = useCallback(async () => {
        const res = await authenticatedFetch("/api/v1/domains");
        if (res.ok) {
            const data = await readBody<DomainRecord[]>(res);
            if (Array.isArray(data)) {
                setDomains(data as DomainRecord[]);
            }
        }
    }, []);

    useEffect(() => {
        loadDomains();
    }, [loadDomains]);

    useEffect(() => {
        load();
    }, [load]);

    const startEdit = useCallback((t_user: UserRecord) => {
        setEditingId((prev) => (prev === t_user.id ? null : t_user.id));
        setDrafts((prev) => ({ ...prev, [t_user.id]: draftForUser(t_user) }));
    }, []);

    const setDraft = useCallback((t_id: number, t_patch: Partial<UserDraft>) => {
        setDrafts((prev) => ({ ...prev, [t_id]: { ...prev[t_id], ...t_patch } }));
    }, []);

    const handleSave = useCallback(
        async (t_user: UserRecord) => {
            const draft = drafts[t_user.id];
            if (!draft) return;
            const first = draft.first_name.trim();
            const family = draft.family_name.trim();
            if (!first || !family) {
                showEvent("error", "First and family name are required");
                return;
            }
            const phone = draft.phone_number.trim();
            // Nullable columns cannot be cleared through the CRUD views
            // (phone_number is UNIQUE + format-checked, domain is a composite
            // FK with a NULL default). An emptied field therefore means
            // "leave unchanged", and a changed value must be valid.
            if (!phone && (t_user.phone_number || "").trim()) {
                showEvent("error", "Terminal number cannot be cleared — leave it unchanged or enter a valid one");
                return;
            }
            if (phone && !/^\+?[0-9]{7,15}$/.test(phone)) {
                showEvent("error", `Terminal number "${phone}" must match +<7..15 digits>`);
                return;
            }
            const oldDomain = t_user.domain ?? "";
            if (oldDomain && !draft.domain) {
                showEvent("error", "A user cannot be un-assigned from a domain (only re-assigned) — choose a domain");
                return;
            }
            setSavingId(t_user.id);
            try {
                const body: UsersUpdateRequest = {};
                if (first !== (t_user.first_name ?? "")) body.first_name = first;
                if (family !== (t_user.family_name ?? "")) body.family_name = family;
                if (phone !== (t_user.phone_number ?? "")) body.phone_number = phone;
                if (draft.domain !== oldDomain) body.domain = draft.domain;
                // Status is a locked column on the generated CRUD view — it
                // MUST go through the hand-written admin route (which also
                // revokes sessions and guards the last org admin), never the
                // generic PATCH (where it would be a silent no-op).
                const statusChanged = draft.status !== (t_user.status ?? "");
                if (statusChanged && draft.status !== UserStatus.ACTIVE && draft.status !== UserStatus.SUSPENDED) {
                    showEvent("error", "Users cannot be moved back to 'invited' — choose active or suspended");
                    return;
                }
                if (draft.can_read_personal !== (t_user.can_read_personal ?? false)) body.can_read_personal = draft.can_read_personal;
                if (draft.can_write_personal !== (t_user.can_write_personal ?? false)) body.can_write_personal = draft.can_write_personal;
                if (draft.can_delete_personal !== (t_user.can_delete_personal ?? false))
                    body.can_delete_personal = draft.can_delete_personal;
                if (Object.keys(body).length === 0 && !statusChanged) {
                    showEvent("info", "No changes to save");
                    setSavingId(null);
                    return;
                }
                if (Object.keys(body).length > 0) {
                    const res = await authenticatedFetch(`/api/v1/users/${t_user.id}`, {
                        method: "PATCH",
                        ...jsonBody<UsersUpdateRequest>(body),
                    });
                    if (!res.ok) {
                        const err = await readBody<ApiErrorBody>(res, {});
                        throw new Error(err.message || err.error || `Failed to update user (HTTP ${res.status})`);
                    }
                }
                if (statusChanged) {
                    const sres = await setUserStatus(t_user.id, draft.status as "active" | "suspended");
                    if (sres.error) {
                        throw new Error(sres.error);
                    }
                }
                showEvent("success", `User ${first} ${family} updated${statusChanged ? " (sessions revoked if suspended)" : ""}`);
                await load();
            } catch (err: unknown) {
                showEvent("error", errorMessage(err, "Failed to update user"));
            } finally {
                setSavingId(null);
            }
        },
        [drafts, load, showEvent],
    );

    const handleResetPassword = useCallback(
        async (t_user: UserRecord) => {
            const pw = window.prompt(`New password for ${t_user.email} (min 12 characters):`);
            if (pw === null) return;
            if (pw.length < 12) {
                showEvent("error", "Password must be at least 12 characters");
                return;
            }
            setSavingId(t_user.id);
            try {
                const res = await resetUserPassword(t_user.id, pw);
                if (res.error) throw new Error(res.error);
                showEvent("success", `Password reset for ${t_user.email} — all their sessions were revoked`);
            } catch (err: unknown) {
                showEvent("error", errorMessage(err, "Failed to reset password"));
            } finally {
                setSavingId(null);
            }
        },
        [showEvent],
    );

    const handleDeleteUser = useCallback(
        async (t_user: UserRecord) => {
            if (!window.confirm(`Soft-delete user ${t_user.email}? Their sessions are revoked immediately.`)) return;
            setSavingId(t_user.id);
            try {
                const res = await deleteUser(t_user.id);
                if (res.error) throw new Error(res.error);
                showEvent("success", `User ${t_user.email} deleted`);
                await load();
            } catch (err: unknown) {
                showEvent("error", errorMessage(err, "Failed to delete user"));
            } finally {
                setSavingId(null);
            }
        },
        [load, showEvent],
    );

    const filtered = users.filter((u) => {
        if (!search.trim()) return true;
        const needle = search.trim().toLowerCase();
        return (
            u.email?.toLowerCase().includes(needle) ||
            `${u.first_name} ${u.family_name}`.toLowerCase().includes(needle) ||
            u.domain?.toLowerCase().includes(needle)
        );
    });

    return (
        <div className="governance-panel">
            <div className="query-controls">
                <div className="query-controls-row">
                    <input
                        className="input-desktop flex-1"
                        placeholder="SEARCH NAME, EMAIL OR DOMAIN"
                        value={search}
                        onChange={(e) => setSearch(e.target.value)}
                    />
                    <button className="btn-desktop-primary w-12" onClick={load} disabled={loading} title="Reload user roster">
                        {loading ? <Loader2 className="animate-spin" size={18} /> : <RefreshCw size={18} />}
                    </button>
                </div>
            </div>

            {filtered.length === 0 ? (
                <div className="governance-empty">{loading ? "LOADING USER ROSTER..." : "NO USERS FOUND"}</div>
            ) : (
                <div className="roster-card">
                    <div className="roster-title">
                        USER CONFIGURATION — {filtered.length} USER{filtered.length === 1 ? "" : "S"}
                    </div>
                    <div className="roster-table-wrap">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>USER</th>
                                    <th>EMAIL</th>
                                    <th>DOMAIN</th>
                                    <th>STATUS</th>
                                    <th>PERSONAL NS (R/W/D)</th>
                                    <th className="text-right">OPERATIONS</th>
                                </tr>
                            </thead>
                            <tbody>
                                {filtered.map((u) => {
                                    const isEditing = editingId === u.id;
                                    return (
                                        <UserRow
                                            key={u.id}
                                            user={u}
                                            domains={domains}
                                            isEditing={isEditing}
                                            draft={drafts[u.id]}
                                            savingId={savingId}
                                            onToggle={() => startEdit(u)}
                                            onSave={() => handleSave(u)}
                                            onResetPassword={() => handleResetPassword(u)}
                                            onDelete={() => handleDeleteUser(u)}
                                            onChange={(patch) => setDraft(u.id, patch)}
                                        />
                                    );
                                })}
                            </tbody>
                        </table>
                    </div>
                </div>
            )}

            <div className="query-help">
                <strong>Inline User Configuration</strong> edits identity (names, terminal number), assigned domain, account status and
                personal namespace permissions (read / write / delete) directly against the user record. Status changes go through the admin
                lifecycle route (sessions are revoked when a user is suspended); <em>RESET PASSWORD</em> sets a new credential and revokes
                every live session; <em>DELETE</em> soft-deletes the account. Storage quotas, max file size and rate limits are configured
                in <em>Storage Admin → Quotas</em>. Drafts apply on <em>SAVE</em> — only changed fields are written. Note: a terminal number
                (unique, <code>+&lt;7..15 digits&gt;</code>) and an assigned domain cannot be cleared, only changed, and accounts cannot be
                moved back to <em>invited</em>.
            </div>
        </div>
    );
}

/** One user renders as its main row plus — while editing — a full-width editor row. */
function UserRow(props: {
    user: UserRecord;
    domains: DomainRecord[];
    isEditing: boolean;
    draft?: UserDraft;
    savingId: number | null;
    onToggle: () => void;
    onSave: () => void;
    onResetPassword: () => void;
    onDelete: () => void;
    onChange: (t_patch: Partial<UserDraft>) => void;
}) {
    const { user, domains, isEditing, draft, savingId, onToggle, onSave, onResetPassword, onDelete, onChange } = props;
    const colSpan = 6;
    return (
        <>
            <tr>
                <td>
                    <div className="admin-cell-bold">
                        {user.first_name} {user.family_name}
                    </div>
                    {user.is_platform_admin && (
                        <div className="admin-cell-muted">
                            <ShieldAlert size={10} className="inline mr-1" />
                            platform admin
                        </div>
                    )}
                </td>
                <td>{user.email}</td>
                <td className="admin-cell-primary">{user.domain || "GLOBAL"}</td>
                <td>
                    <span
                        className={`badge-status ${user.status === UserStatus.ACTIVE ? "badge-status--active" : "text-muted-foreground"}`}
                    >
                        {statusBadgeLabel(user.status)}
                    </span>
                </td>
                <td className="text-xs font-mono">
                    {user.can_read_personal ? "R" : "-"}
                    {user.can_write_personal ? "W" : "-"}
                    {user.can_delete_personal ? "D" : "-"}
                </td>
                <td>
                    <div className="admin-actions-right">
                        <button className={`btn-desktop h-7 px-3 ${isEditing ? "btn-desktop-primary" : ""}`} onClick={onToggle}>
                            {isEditing ? <ChevronUp size={14} /> : <ChevronDown size={14} />}
                            <span>&nbsp;{isEditing ? "CLOSE" : "CONFIGURE"}</span>
                        </button>
                    </div>
                </td>
            </tr>
            {isEditing && draft && (
                <tr>
                    <td colSpan={colSpan}>
                        <div className="query-controls-row flex-wrap gap-2 py-1">
                            <input
                                className="input-desktop w-44"
                                placeholder="FIRST NAME"
                                value={draft.first_name}
                                onChange={(e) => onChange({ first_name: e.target.value })}
                                maxLength={64}
                            />
                            <input
                                className="input-desktop w-44"
                                placeholder="FAMILY NAME"
                                value={draft.family_name}
                                onChange={(e) => onChange({ family_name: e.target.value })}
                                maxLength={64}
                            />
                            <select
                                className="input-desktop w-56"
                                value={draft.domain}
                                onChange={(e) => onChange({ domain: e.target.value })}
                            >
                                <option value={""} disabled={Boolean(user.domain)}>
                                    {user.domain ? "DOMAIN (cannot clear)" : "DOMAIN: GLOBAL (none)"}
                                </option>
                                {domains.map((d) => (
                                    <option key={d.id} value={d.name}>
                                        {d.name}
                                    </option>
                                ))}
                            </select>
                            <input
                                className="input-desktop w-44"
                                placeholder="TERMINAL NUMBER (max 15 digits)"
                                value={draft.phone_number}
                                onChange={(e) => onChange({ phone_number: e.target.value })}
                                maxLength={16}
                            />
                            <select
                                className="input-desktop w-40"
                                value={draft.status}
                                onChange={(e) => onChange({ status: e.target.value })}
                            >
                                <option value={UserStatus.ACTIVE}>ACTIVE</option>
                                <option value={UserStatus.SUSPENDED}>SUSPENDED</option>
                                <option value={UserStatus.INVITED} disabled={user.status !== UserStatus.INVITED}>
                                    INVITED (REGISTRATION ONLY)
                                </option>
                            </select>
                        </div>
                        <div className="query-controls-row flex-wrap gap-2 pb-1">
                            <label className="admin-config-check">
                                <input
                                    type="checkbox"
                                    checked={draft.can_read_personal}
                                    onChange={(e) => onChange({ can_read_personal: e.target.checked })}
                                />
                                <span>READ PERSONAL NS</span>
                            </label>
                            <label className="admin-config-check">
                                <input
                                    type="checkbox"
                                    checked={draft.can_write_personal}
                                    onChange={(e) => onChange({ can_write_personal: e.target.checked })}
                                />
                                <span>WRITE PERSONAL NS</span>
                            </label>
                            <label className="admin-config-check">
                                <input
                                    type="checkbox"
                                    checked={draft.can_delete_personal}
                                    onChange={(e) => onChange({ can_delete_personal: e.target.checked })}
                                />
                                <span>DELETE PERSONAL NS</span>
                            </label>
                            <button
                                className="btn-desktop"
                                onClick={onResetPassword}
                                disabled={savingId === user.id}
                                title="Reset this user's password (revokes all their sessions)"
                            >
                                <Lock size={14} />
                                <span>&nbsp;RESET PASSWORD</span>
                            </button>
                            <button
                                className="btn-desktop"
                                onClick={onDelete}
                                disabled={savingId === user.id}
                                title="Soft-delete this user (revokes all their sessions)"
                            >
                                <Trash2 size={14} />
                                <span>&nbsp;DELETE</span>
                            </button>
                            <button
                                className="btn-desktop-primary"
                                onClick={onSave}
                                disabled={savingId === user.id}
                                title="Apply user configuration"
                            >
                                {savingId === user.id ? <Loader2 className="animate-spin" size={18} /> : <Save size={18} />}
                                <span>&nbsp;SAVE</span>
                            </button>
                        </div>
                    </td>
                </tr>
            )}
        </>
    );
}

// ============================================================================
// DOMAIN CONFIGURATION
// ============================================================================

// ============================================================================
// REGISTER USER FORM
// ============================================================================

interface RegisterUserFormState {
    email: string;
    password: string;
    organisation: string;
    first_name: string;
    family_name: string;
}

const INITIAL_REGISTER_USER: RegisterUserFormState = {
    email: "",
    password: "",
    organisation: "",
    first_name: "",
    family_name: "",
};

export function RegisterUserForm() {
    const { showEvent } = useEvent();
    const [loading, setLoading] = useState(false);
    const [creating, setCreating] = useState(false);
    const [form, setForm] = useState<RegisterUserFormState>(INITIAL_REGISTER_USER);
    const patchForm = useCallback((t_patch: Partial<RegisterUserFormState>) => setForm((prev) => ({ ...prev, ...t_patch })), []);

    const load = useCallback(async () => {
        const res = await authenticatedFetch("/api/v1/query/organisations");
        if (res.ok) {
            const data = await readBody<Array<{ id: number | string; name: string }>>(res);
            if (Array.isArray(data) && data.length > 0) {
                setForm((prev) => ({ ...prev, organisation: data[0].name }));
            }
        }
    }, []);

    useEffect(() => {
        load();
    }, [load]);

    // Initialize loading state
    useEffect(() => {
        setLoading(false);
    }, []);

    const handleSubmit = async (e: React.FormEvent) => {
        e.preventDefault();
        if (!form.email || !form.password || !form.organisation || !form.first_name || !form.family_name) {
            showEvent("error", "All fields are required");
            return;
        }
        setCreating(true);
        try {
            const res = await authenticatedFetch("/api/v1/admin/users/register", {
                method: "POST",
                ...jsonBody<RegisterUserRequest>(form),
            });
            const data = await readBody<ApiErrorBody>(res, {});
            if (res.ok) {
                showEvent("success", "User registered successfully");
                setForm((prev) => ({ ...INITIAL_REGISTER_USER, organisation: prev.organisation }));
                await load();
            } else {
                showEvent("error", data.error || "Failed to register user");
            }
        } catch (err: unknown) {
            showEvent("error", errorMessage(err, "Network error during registration"));
        } finally {
            setCreating(false);
        }
    };

    return (
        <div className="reg-form-card">
            <h3>Register New User</h3>
            <form onSubmit={handleSubmit} className="reg-form">
                <div className="reg-input-group">
                    <input
                        className="input-desktop"
                        placeholder="EMAIL *"
                        value={form.email}
                        onChange={(e) => patchForm({ email: e.target.value })}
                        required
                    />
                    <input
                        className="input-desktop"
                        placeholder="PASSWORD (min 12 chars) *"
                        type="password"
                        value={form.password}
                        onChange={(e) => patchForm({ password: e.target.value })}
                        required
                    />
                </div>
                <div className="reg-input-group">
                    <input
                        className="input-desktop"
                        placeholder="ORGANISATION *"
                        value={form.organisation}
                        onChange={(e) => patchForm({ organisation: e.target.value })}
                        required
                    />
                    <input
                        className="input-desktop"
                        placeholder="FIRST NAME *"
                        value={form.first_name}
                        onChange={(e) => patchForm({ first_name: e.target.value })}
                        required
                    />
                    <input
                        className="input-desktop"
                        placeholder="FAMILY NAME *"
                        value={form.family_name}
                        onChange={(e) => patchForm({ family_name: e.target.value })}
                        required
                    />
                </div>
                <button className="btn-desktop-primary" type="submit" disabled={creating || loading}>
                    {creating ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                    <span>&nbsp;REGISTER</span>
                </button>
            </form>
        </div>
    );
}
