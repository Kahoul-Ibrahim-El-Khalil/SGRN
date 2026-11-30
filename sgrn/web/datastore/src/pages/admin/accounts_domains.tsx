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
    const { showEvent } = useEvent();
    const [domains, setDomains] = useState<DomainRecord[]>([]);
    const [drafts, setDrafts] = useState<Record<number, DomainDraft>>({});
    const [loading, setLoading] = useState(false);
    const [savingId, setSavingId] = useState<number | null>(null);
    const [creating, setCreating] = useState(false);
    const [armingDelete, setArmingDelete] = useState<number | null>(null);

    const [newName, setNewName] = useState("");
    const [newParent, setNewParent] = useState("");
    const [newPolicy, setNewPolicy] = useState<EncryptionPolicy>("optional");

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
            showEvent("error", errorMessage(err, "Unable to load domain registry"));
        } finally {
            setLoading(false);
        }
    }, [showEvent]);

    useEffect(() => {
        load();
    }, [load]);

    const handleCreate = useCallback(async () => {
        if (!newName.trim()) {
            showEvent("error", "Domain name is required");
            return;
        }
        if (domains.some((d) => d.name.toLowerCase() === newName.trim().toLowerCase())) {
            showEvent("error", `Domain "${newName.trim()}" already exists`);
            return;
        }
        setCreating(true);
        try {
            const body: DomainsCreateRequest = { name: newName.trim(), encryption_policy: newPolicy };
            if (newParent) {
                body.parent_id = Number(newParent);
            }
            const res = await authenticatedFetch("/api/v1/domains", {
                method: "POST",
                ...jsonBody<DomainsCreateRequest>(body),
            });
            if (!res.ok) {
                const err = await readBody<ApiErrorBody>(res, {});
                throw new Error(err.message || err.error || `Failed to create domain (HTTP ${res.status})`);
            }
            showEvent("success", `Domain "${newName.trim()}" registered with encryption policy: ${newPolicy}`);
            setNewName("");
            setNewParent("");
            setNewPolicy("optional");
            await load();
        } catch (err: unknown) {
            showEvent("error", errorMessage(err, "Failed to create domain"));
        } finally {
            setCreating(false);
        }
    }, [newName, newParent, newPolicy, domains, load, showEvent]);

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
                const nameChanged = draft.name.trim() !== (t_domain.name ?? "");
                const parentChanged = String(draft.parent_id ?? "null") !== String(t_domain.parent_id ?? "null");
                const policyChanged = draft.encryption_policy !== (t_domain.encryption_policy || "optional");
                if (!nameChanged && !parentChanged && !policyChanged) {
                    showEvent("info", "No changes to save");
                    setSavingId(null);
                    return;
                }
                if (nameChanged) {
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
                if (parentChanged) {
                    const mres = await authenticatedFetch(AdminBackendApiEndpoints.DOMAIN_MOVE(t_domain.id), {
                        method: "POST",
                        ...jsonBody<MoveDomainRequest>({ parent_id: draft.parent_id }),
                    });
                    if (!mres.ok) {
                        const err = await readBody<ApiErrorBody>(mres, {});
                        throw new Error(err.message || err.error || `Failed to move domain (HTTP ${mres.status})`);
                    }
                }
                if (policyChanged) {
                    const res = await authenticatedFetch(`/api/v1/domains/${t_domain.id}`, {
                        method: "PATCH",
                        ...jsonBody<DomainsUpdateRequest>({ encryption_policy: draft.encryption_policy }),
                    });
                    if (!res.ok) {
                        const err = await readBody<ApiErrorBody>(res, {});
                        throw new Error(err.message || err.error || `Failed to update domain (HTTP ${res.status})`);
                    }
                }
                showEvent("success", `Domain "${draft.name.trim()}" updated${nameChanged ? " (authorities re-labelled)" : ""}`);
                await load();
            } catch (err: unknown) {
                showEvent("error", errorMessage(err, "Failed to update domain"));
            } finally {
                setSavingId(null);
            }
        },
        [drafts, load, showEvent],
    );

    const handleDelete = useCallback(
        async (t_domain: DomainRecord) => {
            if (armingDelete !== t_domain.id) {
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
                showEvent("success", `Domain "${t_domain.name}" deleted`);
                await load();
            } catch (err: unknown) {
                showEvent("error", errorMessage(err, "Failed to delete domain"));
            }
        },
        [armingDelete, load, showEvent],
    );

    const draftFor = (t_domain: DomainRecord): DomainDraft =>
        drafts[t_domain.id] ?? {
            name: t_domain.name ?? "",
            parent_id: t_domain.parent_id ?? null,
            encryption_policy: (t_domain.encryption_policy || "optional") as EncryptionPolicy,
        };

    const setDraft = (t_domain: DomainRecord, t_patch: Partial<DomainDraft>) => {
        const next = { ...draftFor(t_domain), ...t_patch };
        setDrafts((prev) => ({ ...prev, [t_domain.id]: next }));
    };

    const hasChildren = (t_id: number): boolean => domains.some((d) => d.parent_id === t_id);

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
                        value={newName}
                        onChange={(e) => setNewName(e.target.value)}
                        maxLength={64}
                    />
                    <select className="input-desktop w-56" value={newParent} onChange={(e) => setNewParent(e.target.value)}>
                        <option value="">PARENT DOMAIN: (root)</option>
                        {domains.map((d) => (
                            <option key={d.id} value={d.id}>
                                {d.name} — {d.path || "/"}
                            </option>
                        ))}
                    </select>
                    <select
                        className="input-desktop w-56"
                        value={newPolicy}
                        onChange={(e) => setNewPolicy(e.target.value as EncryptionPolicy)}
                    >
                        {ENCRYPTION_POLICIES.map((p) => (
                            <option key={p} value={p}>
                                {ENCRYPTION_POLICY_LABELS[p]}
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
                                {domains.map((d) => {
                                    const draft = draftFor(d);
                                    const children = hasChildren(d.id);
                                    return (
                                        <tr key={d.id}>
                                            <td>
                                                <input
                                                    className="input-desktop w-44"
                                                    value={draft.name}
                                                    onChange={(e) => setDraft(d, { name: e.target.value })}
                                                    maxLength={64}
                                                />
                                            </td>
                                            <td className="font-mono text-xs text-muted-foreground">{d.path || "/"}</td>
                                            <td>
                                                <select
                                                    className="input-desktop w-48"
                                                    value={draft.parent_id === null ? "" : String(draft.parent_id)}
                                                    onChange={(e) =>
                                                        setDraft(d, { parent_id: e.target.value ? Number(e.target.value) : null })
                                                    }
                                                >
                                                    {/* Re-parenting runs through the lifecycle MOVE
                                                        route, which supports returning to root. */}
                                                    <option value="">
                                                        {d.parent_id == null ? "(root — current value)" : "(root — top level)"}
                                                    </option>
                                                    {domains
                                                        .filter((other) => other.id !== d.id)
                                                        .map((other) => (
                                                            <option key={other.id} value={other.id}>
                                                                {other.name}
                                                            </option>
                                                        ))}
                                                </select>
                                            </td>
                                            <td>
                                                <select
                                                    className={`input-desktop w-56 ${draft.encryption_policy === "required" ? "text-primary" : ""}`}
                                                    value={draft.encryption_policy}
                                                    onChange={(e) => setDraft(d, { encryption_policy: e.target.value as EncryptionPolicy })}
                                                >
                                                    {ENCRYPTION_POLICIES.map((p) => (
                                                        <option key={p} value={p}>
                                                            {ENCRYPTION_POLICY_LABELS[p]}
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
                                                        onClick={() => handleSave(d)}
                                                        disabled={savingId === d.id}
                                                        title="Save domain configuration"
                                                    >
                                                        {savingId === d.id ? (
                                                            <Loader2 className="animate-spin" size={14} />
                                                        ) : (
                                                            <Save size={14} />
                                                        )}
                                                        <span>&nbsp;SAVE</span>
                                                    </button>
                                                    <button
                                                        className={`btn-desktop h-7 px-3 ${armingDelete === d.id ? "btn-desktop-primary" : ""}`}
                                                        onClick={() => handleDelete(d)}
                                                        disabled={children}
                                                        title={children ? "Delete or reassign sub-domains first" : "Delete domain"}
                                                    >
                                                        {armingDelete === d.id ? "CONFIRM" : <Trash2 size={14} />}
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
