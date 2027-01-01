import { useState, useCallback, useEffect } from "react";
import { Loader2, Plus, Trash2, Save, Lock, ShieldCheck, RefreshCw } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, jsonBody, readBody, type ApiErrorBody } from "@/backend/api/fetcher";
import type { DomainsCreateRequest, DomainsUpdateRequest } from "@sgrn/datastore/crud-requests";
import type { MoveDomainRequest, RenameDomainRequest } from "@sgrn/datastore/requests";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { errorMessage } from "@/lib/errors";
import { ENCRYPTION_POLICIES, ENCRYPTION_POLICY_LABELS, type DomainRecord, type EncryptionPolicy } from "./accounts_shared";

export function DomainConfigPanel() {
    const { showEvent: show_event } = useEvent();
    const [domains, setDomains] = useState<DomainRecord[]>([]);
    const [drafts, setDrafts] = useState<Record<number, DomainDraft>>({});
    const [loading, setLoading] = useState(false);
    const [saving_id, setSavingId] = useState<number | null>(null);
    const [creating, setCreating] = useState(false);
    const [arming_delete, setArmingDelete] = useState<number | null>(null);

    const [new_name, setNewName] = useState("");
    const [new_parent, setNewParent] = useState("");
    const [new_policy, setNewPolicy] = useState<EncryptionPolicy>("optional");

    const load = useCallback(async () => {
        setLoading(true);
        setDrafts({});
        setArmingDelete(null);
        try {
            const res = await authenticatedFetch("/api/v1/domains");
            if (!res.ok) {
                throw new Error(`Failed to load domains (HTTP ${res.status})`);
            }
            const data = await readBody<DomainRecord[]>(res);
            if (!Array.isArray(data)) {
                throw new Error("Unexpected domain list format");
            }
            setDomains(data as DomainRecord[]);
        } catch (err: unknown) {
            console.error("Failed to load domains:", err);
            show_event("error", errorMessage(err, "Unable to load domain registry"));
        } finally {
            setLoading(false);
        }
    }, [show_event]);

    useEffect(() => {
        load();
    }, [load]);

    const handleCreate = useCallback(async () => {
        if (!new_name.trim()) {
            show_event("error", "Domain name is required");
            return;
        }
        if (domains.some((t_d) => t_d.name.toLowerCase() === new_name.trim().toLowerCase())) {
            show_event("error", `Domain "${new_name.trim()}" already exists`);
            return;
        }
        setCreating(true);
        try {
            const body: DomainsCreateRequest = { name: new_name.trim(), encryption_policy: new_policy };
            if (new_parent) {
                body.parent_id = Number(new_parent);
            }
            const res = await authenticatedFetch("/api/v1/domains", {
                method: "POST",
                ...jsonBody<DomainsCreateRequest>(body),
            });
            if (!res.ok) {
                const err = await readBody<ApiErrorBody>(res, {});
                throw new Error(err.message || err.error || `Failed to create domain (HTTP ${res.status})`);
            }
            show_event("success", `Domain "${new_name.trim()}" registered with encryption policy: ${new_policy}`);
            setNewName("");
            setNewParent("");
            setNewPolicy("optional");
            await load();
        } catch (err: unknown) {
            show_event("error", errorMessage(err, "Failed to create domain"));
        } finally {
            setCreating(false);
        }
    }, [new_name, new_parent, new_policy, domains, load, show_event]);

    const handleSave = useCallback(
        async (t_domain: DomainRecord) => {
            const draft = drafts[t_domain.id];
            if (!draft) return;
            setSavingId(t_domain.id);
            try {
                // Name and parent changes go through the hand-written
                // lifecycle routes (admin-domains.cpp): rename re-labels every
                // authority in the sub-tree, move supports re-parenting to
                // root (the generated CRUD view cannot clear a NULL column).
                // Only the encryption policy rides the generic CRUD PATCH.
                const name_changed = draft.name.trim() !== (t_domain.name ?? "");
                const parent_changed = String(draft.parent_id ?? "null") !== String(t_domain.parent_id ?? "null");
                const policy_changed = draft.encryption_policy !== (t_domain.encryption_policy || "optional");
                if (!name_changed && !parent_changed && !policy_changed) {
                    show_event("info", "No changes to save");
                    setSavingId(null);
                    return;
                }
                if (name_changed) {
                    if (!draft.name.trim()) {
                        throw new Error("Domain name must not be empty");
                    }
                    const rres = await authenticatedFetch(AdminBackendApiEndpoints.DOMAIN_RENAME(t_domain.id), {
                        method: "POST",
                        ...jsonBody<RenameDomainRequest>({ name: draft.name.trim() }),
                    });
                    if (!rres.ok) {
                        const err = await readBody<ApiErrorBody>(rres, {});
                        throw new Error(err.message || err.error || `Failed to rename domain (HTTP ${rres.status})`);
                    }
                }
                if (parent_changed) {
                    const mres = await authenticatedFetch(AdminBackendApiEndpoints.DOMAIN_MOVE(t_domain.id), {
                        method: "POST",
                        ...jsonBody<MoveDomainRequest>({ parent_id: draft.parent_id }),
                    });
                    if (!mres.ok) {
                        const err = await readBody<ApiErrorBody>(mres, {});
                        throw new Error(err.message || err.error || `Failed to move domain (HTTP ${mres.status})`);
                    }
                }
                if (policy_changed) {
                    const res = await authenticatedFetch(`/api/v1/domains/${t_domain.id}`, {
                        method: "PATCH",
                        ...jsonBody<DomainsUpdateRequest>({ encryption_policy: draft.encryption_policy }),
                    });
                    if (!res.ok) {
                        const err = await readBody<ApiErrorBody>(res, {});
                        throw new Error(err.message || err.error || `Failed to update domain (HTTP ${res.status})`);
                    }
                }
                show_event("success", `Domain "${draft.name.trim()}" updated${name_changed ? " (authorities re-labelled)" : ""}`);
                await load();
            } catch (err: unknown) {
                show_event("error", errorMessage(err, "Failed to update domain"));
            } finally {
                setSavingId(null);
            }
        },
        [drafts, load, show_event],
    );

    const handleDelete = useCallback(
        async (t_domain: DomainRecord) => {
            if (arming_delete !== t_domain.id) {
                setArmingDelete(t_domain.id);
                return;
            }
            setArmingDelete(null);
            try {
                const res = await authenticatedFetch(`/api/v1/domains/${t_domain.id}`, { method: "DELETE" });
                if (!res.ok && res.status !== 204) {
                    const err = await readBody<ApiErrorBody>(res, {});
                    throw new Error(err.message || err.error || `Failed to delete domain (HTTP ${res.status})`);
                }
                show_event("success", `Domain "${t_domain.name}" deleted`);
                await load();
            } catch (err: unknown) {
                show_event("error", errorMessage(err, "Failed to delete domain"));
            }
        },
        [arming_delete, load, show_event],
    );

    const draftFor = (t_domain: DomainRecord): DomainDraft =>
        drafts[t_domain.id] ?? {
            name: t_domain.name ?? "",
            parent_id: t_domain.parent_id ?? null,
            encryption_policy: (t_domain.encryption_policy || "optional") as EncryptionPolicy,
        };

    const setDraft = (t_domain: DomainRecord, t_patch: Partial<DomainDraft>) => {
        const next = { ...draftFor(t_domain), ...t_patch };
        setDrafts((t_prev) => ({ ...t_prev, [t_domain.id]: next }));
    };

    const hasChildren = (t_id: number): boolean => domains.some((t_d) => t_d.parent_id === t_id);

    return (
        <div className="governance-panel">
            <div className="query-controls-row flex items-center justify-between">
                <div className="flex items-center gap-2">
                    <ShieldCheck size={18} className="text-primary" />
                    <span className="font-semibold text-sm tracking-wider">DOMAIN REGISTRY — {domains.length} DOMAINS</span>
                </div>
                <button className="btn-desktop h-8 px-3" onClick={load} disabled={loading} title="Reload domain registry">
                    <RefreshCw size={14} className={loading ? "animate-spin" : ""} />
                    <span>&nbsp;RELOAD</span>
                </button>
            </div>

            <div className="roster-card">
                <div className="roster-title">REGISTER DOMAIN</div>
                <div className="query-controls-row">
                    <input
                        className="input-desktop w-64"
                        placeholder="DOMAIN NAME *"
                        value={new_name}
                        onChange={(t_e) => setNewName(t_e.target.value)}
                        maxLength={64}
                    />
                    <select className="input-desktop w-56" value={new_parent} onChange={(t_e) => setNewParent(t_e.target.value)}>
                        <option value="">PARENT DOMAIN: (root)</option>
                        {domains.map((t_d) => (
                            <option key={t_d.id} value={t_d.id}>
                                {t_d.name} — {t_d.path || "/"}
                            </option>
                        ))}
                    </select>
                    <select
                        className="input-desktop w-56"
                        value={new_policy}
                        onChange={(t_e) => setNewPolicy(t_e.target.value as EncryptionPolicy)}
                    >
                        {ENCRYPTION_POLICIES.map((t_p) => (
                            <option key={t_p} value={t_p}>
                                {ENCRYPTION_POLICY_LABELS[t_p]}
                            </option>
                        ))}
                    </select>
                    <button className="btn-desktop-primary" onClick={handleCreate} disabled={creating}>
                        {creating ? <Loader2 className="animate-spin" size={18} /> : <Plus size={18} />}
                        <span>&nbsp;CREATE</span>
                    </button>
                </div>
            </div>

            {domains.length > 0 ? (
                <div className="roster-card">
                    <div className="roster-title">CONFIGURE DOMAINS</div>
                    <div className="roster-table-wrap">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>DOMAIN</th>
                                    <th>PATH</th>
                                    <th>PARENT</th>
                                    <th>ENCRYPTION POLICY</th>
                                    <th className="text-right">OPERATIONS</th>
                                </tr>
                            </thead>
                            <tbody>
                                {domains.map((t_d) => {
                                    const draft = draftFor(t_d);
                                    const children = hasChildren(t_d.id);
                                    return (
                                        <tr key={t_d.id}>
                                            <td>
                                                <input
                                                    className="input-desktop w-44"
                                                    value={draft.name}
                                                    onChange={(t_e) => setDraft(t_d, { name: t_e.target.value })}
                                                    maxLength={64}
                                                />
                                            </td>
                                            <td className="font-mono text-xs text-muted-foreground">{t_d.path || "/"}</td>
                                            <td>
                                                <select
                                                    className="input-desktop w-48"
                                                    value={draft.parent_id === null ? "" : String(draft.parent_id)}
                                                    onChange={(t_e) =>
                                                        setDraft(t_d, { parent_id: t_e.target.value ? Number(t_e.target.value) : null })
                                                    }
                                                >
                                                    {/* Re-parenting runs through the lifecycle MOVE
                                                        route, which supports returning to root. */}
                                                    <option value="">
                                                        {t_d.parent_id == null ? "(root — current value)" : "(root — top level)"}
                                                    </option>
                                                    {domains
                                                        .filter((t_other) => t_other.id !== t_d.id)
                                                        .map((t_other) => (
                                                            <option key={t_other.id} value={t_other.id}>
                                                                {t_other.name}
                                                            </option>
                                                        ))}
                                                </select>
                                            </td>
                                            <td>
                                                <select
                                                    className={`input-desktop w-56 ${draft.encryption_policy === "required" ? "text-primary" : ""}`}
                                                    value={draft.encryption_policy}
                                                    onChange={(t_e) =>
                                                        setDraft(t_d, { encryption_policy: t_e.target.value as EncryptionPolicy })
                                                    }
                                                >
                                                    {ENCRYPTION_POLICIES.map((t_p) => (
                                                        <option key={t_p} value={t_p}>
                                                            {ENCRYPTION_POLICY_LABELS[t_p]}
                                                        </option>
                                                    ))}
                                                </select>
                                            </td>
                                            <td>
                                                <div className="admin-actions-right">
                                                    {draft.encryption_policy === "required" && (
                                                        <span
                                                            className="badge-status badge-status--active"
                                                            title="Uploads enforce encryption-at-rest"
                                                        >
                                                            <Lock size={10} className="inline mr-1" />
                                                            ENFORCE AES-256-GCM
                                                        </span>
                                                    )}
                                                    <button
                                                        className="btn-desktop h-7 px-3"
                                                        onClick={() => handleSave(t_d)}
                                                        disabled={saving_id === t_d.id}
                                                        title="Save domain configuration"
                                                    >
                                                        {saving_id === t_d.id ? (
                                                            <Loader2 className="animate-spin" size={14} />
                                                        ) : (
                                                            <Save size={14} />
                                                        )}
                                                        <span>&nbsp;SAVE</span>
                                                    </button>
                                                    <button
                                                        className={`btn-desktop h-7 px-3 ${arming_delete === t_d.id ? "btn-desktop-primary" : ""}`}
                                                        onClick={() => handleDelete(t_d)}
                                                        disabled={children}
                                                        title={children ? "Delete or reassign sub-domains first" : "Delete domain"}
                                                    >
                                                        {arming_delete === t_d.id ? "CONFIRM" : <Trash2 size={14} />}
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
                <div className="governance-empty">{loading ? "LOADING DOMAIN REGISTRY..." : "NO DOMAINS FOUND"}</div>
            )}

            <div className="query-help">
                <strong>Domain Configuration</strong> covers hierarchy (parent domain — the path is recomputed automatically), name, and the{" "}
                <strong>encryption upload policy</strong>:
                <ul className="list-disc pl-5 mt-1 space-y-1">
                    <li>
                        <strong>none:</strong> uploads are stored in plaintext; encryption requests are ignored.
                    </li>
                    <li>
                        <strong>optional:</strong> uploads are encrypted (AES-256-GCM) when the uploader toggles encryption in the Drive
                        toolbar.
                    </li>
                    <li>
                        <strong>required:</strong> every upload is strictly encrypted with AES-256-GCM; plaintext uploads are rejected.
                    </li>
                </ul>
                <span className="mt-1 block">
                    Delete is disabled while sub-domains reference the parent. Renaming re-labels every authority under the sub-tree and
                    re-parenting (including back to root) goes through the lifecycle <code>rename</code>/<code>move</code> routes.
                </span>
            </div>
        </div>
    );
}

interface DomainDraft {
    name: string;
    parent_id: number | null;
    encryption_policy: EncryptionPolicy;
}
