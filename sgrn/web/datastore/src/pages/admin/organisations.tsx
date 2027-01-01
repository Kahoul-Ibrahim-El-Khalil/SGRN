// OrganisationsPanel — organisation lifecycle for the admin dashboard.
//
// Backend contract (admin-organisations.cpp):
//   GET   /api/v1/admin/organisations        list (platform: all; org admin: own row)
//   POST  /api/v1/admin/organisations        create + optional initial-admin bootstrap
//   PATCH /api/v1/admin/organisations/{name} update description / default domain / status
//
// Organisation names render into "<organisation>-<domain>" authorities, so
// '.' '@' '/' '-' and whitespace are rejected server-side — the form
// validates the same rule up front for instant feedback.
import { useCallback, useEffect, useState } from "react";
import { Building2, Loader2, Plus, RefreshCw, Save } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { authenticatedFetch, jsonBody, readBody, type ApiErrorBody } from "@/backend/api/fetcher";
import type { CreateOrganisationRequest, UpdateOrganisationRequest } from "@sgrn/datastore/requests";
import { bytesToMb, mbToBytes } from "@/backend/api/governance";
import type { OrganisationListResponse } from "@sgrn/types";
import { errorMessage } from "@/lib/errors";

interface OrganisationRow {
    name: string;
    description: string | null;
    domain: string | null;
    status: string;
    total_virtual_size: number;
    storage_limit: number | null;
    total_entry_count: number;
    entry_count_limit: number | null;
    rate_limit_rpm: number | null;
}

interface OrgDraft {
    description: string;
    domain: string;
    status: string;
}

const STATUSES = ["active", "suspended", "archived"] as const;

const STATUS_BADGE: Record<string, string> = {
    active: "badge-status badge-status--active",
    suspended: "badge-status",
    archived: "badge-status text-muted-foreground",
};

// Mirrors the server validator: empty, >64 chars, or containing any of
// ".@/-" or whitespace makes the authority name ambiguous/illegal.
function validOrgName(t_name: string): string | null {
    const name = t_name.trim();
    if (!name) return "Organisation name is required";
    if (name.length > 64) return "Organisation name must be at most 64 characters";
    if (/[\s.@/-]/.test(name)) return "Name may not contain spaces, dots, @, slashes or dashes";
    return null;
}

interface CreateOrgForm {
    name: string;
    description: string;
    domain: string;
    storageMb: string;
    entries: string;
    bootstrapAdmin: boolean;
    adminEmail: string;
    adminFirstName: string;
    adminFamilyName: string;
    adminPassword: string;
}

const INITIAL_CREATE_ORG: CreateOrgForm = {
    name: "",
    description: "",
    domain: "",
    storageMb: "",
    entries: "",
    bootstrapAdmin: false,
    adminEmail: "",
    adminFirstName: "",
    adminFamilyName: "",
    adminPassword: "",
};

export function OrganisationsPanel() {
    const { showEvent: show_event } = useEvent();
    const [orgs, setOrgs] = useState<OrganisationRow[]>([]);
    const [drafts, setDrafts] = useState<Record<string, OrgDraft>>({});
    const [loading, setLoading] = useState(false);
    const [saving_name, setSavingName] = useState<string | null>(null);

    // Create form state
    const [creating, setCreating] = useState(false);
    const [create_form, setCreateForm] = useState<CreateOrgForm>(INITIAL_CREATE_ORG);
    const patchCreateForm = useCallback((t_patch: Partial<CreateOrgForm>) => setCreateForm((t_prev) => ({ ...t_prev, ...t_patch })), []);

    const load = useCallback(async () => {
        setLoading(true);
        setDrafts({});
        try {
            const res = await authenticatedFetch(AdminBackendApiEndpoints.ORGANISATIONS);
            if (!res.ok) {
                throw new Error(`Failed to load organisations (HTTP ${res.status})`);
            }
            const data = await readBody<OrganisationListResponse>(res);
            if (!Array.isArray(data.organisations)) {
                throw new Error("Unexpected organisation list format");
            }
            setOrgs(data.organisations as OrganisationRow[]);
        } catch (err: unknown) {
            console.error("Failed to load organisations:", err);
            show_event("error", errorMessage(err, "Unable to load organisations"));
        } finally {
            setLoading(false);
        }
    }, [show_event]);

    useEffect(() => {
        load();
    }, [load]);

    const draftFor = (t_org: OrganisationRow): OrgDraft =>
        drafts[t_org.name] ?? {
            description: t_org.description ?? "",
            domain: t_org.domain ?? "",
            status: t_org.status,
        };

    const setDraft = (t_org: OrganisationRow, t_patch: Partial<OrgDraft>) => {
        const next = { ...draftFor(t_org), ...t_patch };
        setDrafts((t_prev) => ({ ...t_prev, [t_org.name]: next }));
    };

    const handleCreate = useCallback(async () => {
        const name_error = validOrgName(create_form.name);
        if (name_error) {
            show_event("error", name_error);
            return;
        }
        if (create_form.bootstrapAdmin) {
            if (!create_form.adminEmail.trim() || !create_form.adminFirstName.trim() || !create_form.adminFamilyName.trim()) {
                show_event("error", "Initial admin email, first and family name are required");
                return;
            }
            if (create_form.adminPassword.length < 12) {
                show_event("error", "Initial admin password must be at least 12 characters");
                return;
            }
        }

        const storage_bytes = mbToBytes(create_form.storageMb);
        if (create_form.storageMb.trim() && storage_bytes === null) {
            show_event("error", "Storage cap must be a non-negative MB value");
            return;
        }
        const entry_limit = create_form.entries.trim() === "" ? null : Number(create_form.entries);
        if (entry_limit !== null && (!Number.isInteger(entry_limit) || entry_limit < 0)) {
            show_event("error", "Entry cap must be a non-negative integer");
            return;
        }

        setCreating(true);
        try {
            const body: CreateOrganisationRequest = {
                name: create_form.name.trim(),
                storage_limit: storage_bytes,
                entry_count_limit: entry_limit,
            };
            if (create_form.description.trim()) body.description = create_form.description.trim();
            if (create_form.domain.trim()) body.domain = create_form.domain.trim().toLowerCase();
            if (create_form.bootstrapAdmin) {
                body.admin = {
                    email: create_form.adminEmail.trim().toLowerCase(),
                    first_name: create_form.adminFirstName.trim(),
                    family_name: create_form.adminFamilyName.trim(),
                    password: create_form.adminPassword,
                };
            }
            const res = await authenticatedFetch(AdminBackendApiEndpoints.ORGANISATIONS, {
                method: "POST",
                ...jsonBody<CreateOrganisationRequest>(body),
            });
            const data = await readBody<ApiErrorBody>(res, {});
            if (!res.ok) {
                throw new Error(data.message || data.error || `Failed to create organisation (HTTP ${res.status})`);
            }
            show_event("success", `Organisation "${create_form.name.trim()}" created`);
            setCreateForm(INITIAL_CREATE_ORG);
            await load();
        } catch (err: unknown) {
            show_event("error", errorMessage(err, "Failed to create organisation"));
        } finally {
            setCreating(false);
        }
    }, [create_form, load, show_event]);

    const handleSave = useCallback(
        async (t_org: OrganisationRow) => {
            const draft = draftFor(t_org);
            setSavingName(t_org.name);
            try {
                const body: UpdateOrganisationRequest = {
                    description: draft.description.trim() ? draft.description.trim() : null,
                    domain: draft.domain.trim() ? draft.domain.trim().toLowerCase() : null,
                    status: draft.status,
                };
                const res = await authenticatedFetch(`${AdminBackendApiEndpoints.ORGANISATIONS}/${encodeURIComponent(t_org.name)}`, {
                    method: "PATCH",
                    ...jsonBody<UpdateOrganisationRequest>(body),
                });
                const data = await readBody<ApiErrorBody>(res, {});
                if (!res.ok) {
                    throw new Error(data.message || data.error || `Failed to update organisation (HTTP ${res.status})`);
                }
                show_event("success", `Organisation "${t_org.name}" updated`);
                await load();
            } catch (err: unknown) {
                show_event("error", errorMessage(err, "Failed to update organisation"));
            } finally {
                setSavingName(null);
            }
        },
        [drafts, load, show_event],
    );

    return (
        <div className="governance-panel">
            <div className="query-controls-row flex items-center justify-between">
                <div className="flex items-center gap-2">
                    <Building2 size={18} className="text-primary" />
                    <span className="font-semibold text-sm tracking-wider">ORGANISATION REGISTRY — {orgs.length} ROWS</span>
                </div>
                <button className="btn-desktop h-8 px-3" onClick={load} disabled={loading} title="Reload organisation registry">
                    <RefreshCw size={14} className={loading ? "animate-spin" : ""} />
                    <span>&nbsp;RELOAD</span>
                </button>
            </div>

            <div className="roster-card">
                <div className="roster-title">CREATE ORGANISATION</div>
                <div className="query-controls-row">
                    <input
                        className="input-desktop w-64"
                        placeholder="NAME (no spaces . @ / -) *"
                        value={create_form.name}
                        onChange={(t_e) => patchCreateForm({ name: t_e.target.value })}
                        maxLength={64}
                    />
                    <input
                        className="input-desktop flex-1"
                        placeholder="DESCRIPTION"
                        value={create_form.description}
                        onChange={(t_e) => patchCreateForm({ description: t_e.target.value })}
                        maxLength={256}
                    />
                    <input
                        className="input-desktop w-48"
                        placeholder="DEFAULT DOMAIN"
                        value={create_form.domain}
                        onChange={(t_e) => patchCreateForm({ domain: t_e.target.value })}
                        maxLength={64}
                    />
                </div>
                <div className="query-controls-row">
                    <input
                        className="input-desktop w-40"
                        type="number"
                        min={0}
                        step="any"
                        placeholder="STORAGE CAP (MB)"
                        value={create_form.storageMb}
                        onChange={(t_e) => patchCreateForm({ storageMb: t_e.target.value })}
                    />
                    <input
                        className="input-desktop w-40"
                        type="number"
                        min={0}
                        step={1}
                        placeholder="ENTRY CAP"
                        value={create_form.entries}
                        onChange={(t_e) => patchCreateForm({ entries: t_e.target.value })}
                    />
                    <label className="admin-config-check">
                        <input
                            type="checkbox"
                            checked={create_form.bootstrapAdmin}
                            onChange={(t_e) => patchCreateForm({ bootstrapAdmin: t_e.target.checked })}
                        />
                        <span>BOOTSTRAP INITIAL ADMIN</span>
                    </label>
                    <button className="btn-desktop-primary" onClick={handleCreate} disabled={creating}>
                        {creating ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                        <span>&nbsp;CREATE</span>
                    </button>
                </div>
                {create_form.bootstrapAdmin && (
                    <div className="query-controls-row">
                        <input
                            className="input-desktop w-64"
                            placeholder="ADMIN EMAIL *"
                            value={create_form.adminEmail}
                            onChange={(t_e) => patchCreateForm({ adminEmail: t_e.target.value })}
                            maxLength={128}
                        />
                        <input
                            className="input-desktop w-44"
                            placeholder="ADMIN FIRST NAME *"
                            value={create_form.adminFirstName}
                            onChange={(t_e) => patchCreateForm({ adminFirstName: t_e.target.value })}
                            maxLength={64}
                        />
                        <input
                            className="input-desktop w-44"
                            placeholder="ADMIN FAMILY NAME *"
                            value={create_form.adminFamilyName}
                            onChange={(t_e) => patchCreateForm({ adminFamilyName: t_e.target.value })}
                            maxLength={64}
                        />
                        <input
                            className="input-desktop w-56"
                            type="password"
                            placeholder="INITIAL PASSWORD (min 12) *"
                            value={create_form.adminPassword}
                            onChange={(t_e) => patchCreateForm({ adminPassword: t_e.target.value })}
                        />
                    </div>
                )}
            </div>

            {orgs.length > 0 ? (
                <div className="roster-card">
                    <div className="roster-title">CONFIGURE ORGANISATIONS</div>
                    <div className="roster-table-wrap">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>ORGANISATION</th>
                                    <th>DESCRIPTION</th>
                                    <th>DEFAULT DOMAIN</th>
                                    <th>STATUS</th>
                                    <th>USED / CAP</th>
                                    <th className="text-right">OPERATIONS</th>
                                </tr>
                            </thead>
                            <tbody>
                                {orgs.map((org) => {
                                    const draft = draftFor(org);
                                    return (
                                        <tr key={org.name}>
                                            <td className="admin-cell-bold">{org.name}</td>
                                            <td>
                                                <input
                                                    className="input-desktop w-56"
                                                    value={draft.description}
                                                    onChange={(t_e) => setDraft(org, { description: t_e.target.value })}
                                                    maxLength={256}
                                                    placeholder="—"
                                                />
                                            </td>
                                            <td>
                                                <input
                                                    className="input-desktop w-40 font-mono"
                                                    value={draft.domain}
                                                    onChange={(t_e) => setDraft(org, { domain: t_e.target.value })}
                                                    maxLength={64}
                                                    placeholder="—"
                                                />
                                            </td>
                                            <td>
                                                <select
                                                    className="input-desktop w-32"
                                                    value={draft.status}
                                                    onChange={(t_e) => setDraft(org, { status: t_e.target.value })}
                                                >
                                                    {STATUSES.map((t_s) => (
                                                        <option key={t_s} value={t_s}>
                                                            {t_s.toUpperCase()}
                                                        </option>
                                                    ))}
                                                </select>
                                                <span className={`${STATUS_BADGE[draft.status] ?? "badge-status"} ml-2`}>
                                                    {draft.status.toUpperCase()}
                                                </span>
                                            </td>
                                            <td className="text-xs text-muted-foreground">
                                                {bytesToMb(org.total_virtual_size)} MB /{" "}
                                                {org.storage_limit === null ? "∞" : `${bytesToMb(org.storage_limit)} MB`} ·{" "}
                                                {org.total_entry_count} / {org.entry_count_limit === null ? "∞" : org.entry_count_limit}
                                            </td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => handleSave(org)}
                                                        disabled={saving_name === org.name}
                                                        title="Save organisation configuration"
                                                    >
                                                        {saving_name === org.name ? (
                                                            <Loader2 className="animate-spin" size={14} />
                                                        ) : (
                                                            <Save size={14} />
                                                        )}
                                                        <span>&nbsp;SAVE</span>
                                                    </button>
                                                </div>
                                            </td>
                                        </tr>
                                    );
                                })}
                            </tbody>
                        </table>
                    </div>
                </div>
            ) : (
                <div className="governance-empty">{loading ? "LOADING ORGANISATIONS..." : "NO ORGANISATIONS FOUND"}</div>
            )}

            <div className="query-help">
                <strong>Organisation Lifecycle:</strong> creating an organisation bootstraps its default domain and (optionally) an initial
                administrator account atomically. Status transitions: <em>active</em> → <em>suspended</em> (sessions revoked, sign-ins
                rejected) → <em>archived</em>. You cannot suspend or archive your own organisation. Storage/entry caps set here apply
                organisation-wide; per-user, per-service and per-domain caps are managed in the Quotas ledger.
            </div>
        </div>
    );
}
