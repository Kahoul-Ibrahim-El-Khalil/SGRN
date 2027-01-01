import { useState, useEffect, useCallback, useMemo } from "react";
import { Loader2, Save, RefreshCw, TriangleAlert, Activity, Webhook, Plus, Trash2, LogOut } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, jsonBody, readBody } from "@/backend/api/fetcher";
import type { RegisterWebhookRequest } from "@sgrn/datastore/requests";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import type { ActiveSessionResponse, SessionRevokedResponse } from "@sgrn/types";
import {
    fetchSystemConfig,
    updateSystemConfig,
    getFieldValue,
    setFieldValue,
    type SystemConfigDocument,
    type SystemConfigFieldSpec,
    type SystemConfigSaveResult,
} from "@/backend/api/system_config";
import { errorMessage } from "@/lib/errors";

function LiveSessionsSection() {
    const [sessions, setSessions] = useState<ActiveSessionResponse[]>([]);
    const [loading, setLoading] = useState(false);
    const [revoking, setRevoking] = useState<string | null>(null);
    const { showEvent: show_event } = useEvent();

    const loadSessions = useCallback(async () => {
        setLoading(true);
        try {
            const res = await authenticatedFetch(AdminBackendApiEndpoints.METAPROBE_SESSIONS);
            if (res.ok) {
                const data = await readBody<ActiveSessionResponse[]>(res);
                setSessions(Array.isArray(data) ? data : []);
            }
        } catch (e) {
            console.error(e);
        } finally {
            setLoading(false);
        }
    }, []);

    const revokeSession = useCallback(
        async (t_token: string, t_actor: string) => {
            if (!window.confirm(`Terminate the live session of ${t_actor}?`)) return;
            setRevoking(t_token);
            try {
                const res = await authenticatedFetch(AdminBackendApiEndpoints.METAPROBE_SESSION_ITEM(t_token), { method: "DELETE" });
                const data = await readBody<SessionRevokedResponse & { error?: string }>(res, {});
                if (!res.ok) {
                    throw new Error(data.error || `Failed to revoke session (HTTP ${res.status})`);
                }
                show_event("success", `Session of ${t_actor} terminated`);
                await loadSessions();
            } catch (e: unknown) {
                console.error(e);
                show_event("error", errorMessage(e, "Failed to revoke session"));
            } finally {
                setRevoking(null);
            }
        },
        [loadSessions, show_event],
    );

    useEffect(() => {
        loadSessions();
        const timer = setInterval(loadSessions, 5000);
        return () => clearInterval(timer);
    }, [loadSessions]);

    return (
        <div className="admin-config-section mb-6">
            <div className="admin-config-section-header flex justify-between items-center">
                <div className="flex items-center gap-2">
                    <Activity className="text-emerald-500" size={20} />
                    <h3 className="font-semibold text-lg">Live Active Sessions ({sessions.length})</h3>
                </div>
                <button onClick={loadSessions} className="btn-desktop text-xs flex items-center gap-1">
                    <RefreshCw className={loading ? "animate-spin" : ""} size={14} /> Refresh
                </button>
            </div>
            <div className="admin-table-wrapper mt-3">
                <table className="admin-table text-sm w-full">
                    <thead>
                        <tr>
                            <th>Actor</th>
                            <th>Type</th>
                            <th>IP Address</th>
                            <th>Created At</th>
                            <th>Expires At</th>
                            <th className="text-right">Operations</th>
                        </tr>
                    </thead>
                    <tbody>
                        {sessions.length === 0 ? (
                            <tr>
                                <td colSpan={6} className="text-center py-4 text-gray-500">
                                    No active sessions found
                                </td>
                            </tr>
                        ) : (
                            sessions.map((t_s, t_idx) => (
                                <tr key={t_idx}>
                                    <td className="font-mono">{t_s.actor_name}</td>
                                    <td>
                                        <span
                                            className={`badge-status ${t_s.actor_type === "automated_service" ? "badge-status--active" : ""}`}
                                        >
                                            {t_s.actor_type}
                                        </span>
                                    </td>
                                    <td className="font-mono">{t_s.ip}</td>
                                    <td className="text-xs text-gray-400">{t_s.created_at}</td>
                                    <td className="text-xs text-gray-400">{t_s.expires_at}</td>
                                    <td>
                                        <div className="admin-actions-right">
                                            <button
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => revokeSession(t_s.token, t_s.actor_name)}
                                                disabled={revoking === t_s.token}
                                                title="Terminate this session immediately (audited as session.revoked)"
                                            >
                                                {revoking === t_s.token ? (
                                                    <Loader2 size={14} className="animate-spin" />
                                                ) : (
                                                    <LogOut size={14} />
                                                )}
                                                <span>&nbsp;REVOKE</span>
                                            </button>
                                        </div>
                                    </td>
                                </tr>
                            ))
                        )}
                    </tbody>
                </table>
            </div>
        </div>
    );
}

function WebhooksSection() {
    const [webhooks, setWebhooks] = useState<WebhookRecord[]>([]);
    const [url, setUrl] = useState("");
    const [secret, setSecret] = useState("");
    const [loading, setLoading] = useState(false);
    const [creating, setCreating] = useState(false);

    const loadWebhooks = useCallback(async () => {
        setLoading(true);
        try {
            const res = await authenticatedFetch(AdminBackendApiEndpoints.WEBHOOKS);
            if (res.ok) {
                const data = await readBody(res);
                setWebhooks(Array.isArray(data) ? (data as WebhookRecord[]) : []);
            }
        } catch (e) {
            console.error(e);
        } finally {
            setLoading(false);
        }
    }, []);

    useEffect(() => {
        loadWebhooks();
    }, [loadWebhooks]);

    const handleCreate = async (t_e: React.FormEvent) => {
        t_e.preventDefault();
        if (!url) return;
        setCreating(true);
        try {
            const res = await authenticatedFetch(AdminBackendApiEndpoints.WEBHOOKS, {
                method: "POST",
                ...jsonBody<RegisterWebhookRequest>({ url, secret }),
            });
            if (res.ok) {
                setUrl("");
                setSecret("");
                await loadWebhooks();
            }
        } catch (e) {
            console.error(e);
        } finally {
            setCreating(false);
        }
    };

    const handleDelete = async (t_id: number) => {
        try {
            const res = await authenticatedFetch(AdminBackendApiEndpoints.WEBHOOK_ITEM(t_id), { method: "DELETE" });
            if (res.ok) {
                await loadWebhooks();
            }
        } catch (e) {
            console.error(e);
        }
    };

    return (
        <div className="admin-config-section mb-6">
            <div className="admin-config-section-header flex justify-between items-center">
                <div className="flex items-center gap-2">
                    <Webhook className="text-indigo-500" size={20} />
                    <h3 className="font-semibold text-lg">System Webhook Subscriptions</h3>
                </div>
                <button onClick={loadWebhooks} className="btn-desktop text-xs flex items-center gap-1">
                    <RefreshCw className={loading ? "animate-spin" : ""} size={14} /> Refresh
                </button>
            </div>

            <form onSubmit={handleCreate} className="flex gap-2 mt-3 mb-4">
                <input
                    type="url"
                    required
                    placeholder="https://example.com/webhook"
                    value={url}
                    onChange={(t_e) => setUrl(t_e.target.value)}
                    className="input-desktop flex-1 text-sm"
                />
                <input
                    type="text"
                    placeholder="Secret Key (Optional)"
                    value={secret}
                    onChange={(t_e) => setSecret(t_e.target.value)}
                    className="input-desktop w-48 text-sm"
                />
                <button type="submit" disabled={creating} className="btn-desktop-primary flex items-center gap-1 text-sm">
                    {creating ? <Loader2 className="animate-spin" size={16} /> : <Plus size={16} />} Register Webhook
                </button>
            </form>

            <div className="admin-table-wrapper">
                <table className="admin-table text-sm w-full">
                    <thead>
                        <tr>
                            <th>URL</th>
                            <th>Status</th>
                            <th>Created At</th>
                            <th className="text-right">Actions</th>
                        </tr>
                    </thead>
                    <tbody>
                        {webhooks.length === 0 ? (
                            <tr>
                                <td colSpan={4} className="text-center py-4 text-gray-500">
                                    No webhooks registered
                                </td>
                            </tr>
                        ) : (
                            webhooks.map((t_w) => (
                                <tr key={t_w.id}>
                                    <td className="font-mono text-xs">{t_w.url}</td>
                                    <td>
                                        <span className={`badge-status ${t_w.is_active ? "badge-status--active" : ""}`}>
                                            {t_w.is_active ? "ACTIVE" : "INACTIVE"}
                                        </span>
                                    </td>
                                    <td className="text-xs text-gray-400">{t_w.created_at}</td>
                                    <td className="text-right">
                                        <button onClick={() => handleDelete(t_w.id)} className="text-red-400 hover:text-red-600 p-1">
                                            <Trash2 size={16} />
                                        </button>
                                    </td>
                                </tr>
                            ))
                        )}
                    </tbody>
                </table>
            </div>
        </div>
    );
}

interface WebhookRecord {
    id: number;
    url: string;
    is_active: boolean;
    created_at?: string;
}

function isDirty(t_original: unknown, t_current: unknown): boolean {
    return JSON.stringify(t_original ?? null) !== JSON.stringify(t_current ?? null);
}

function FieldEditor({
    t_spec,
    t_value,
    t_on_change,
}: {
    t_spec: SystemConfigFieldSpec;
    t_value: unknown;
    t_on_change: (t_next: unknown) => void;
}) {
    if (t_spec.type === "bool") {
        return (
            <label className="admin-config-check">
                <input type="checkbox" checked={t_value === true} onChange={(t_e) => t_on_change(t_e.target.checked)} />
                <span>{t_value === true ? "ON" : "OFF"}</span>
            </label>
        );
    }
    if (t_spec.type === "string[]") {
        const text = Array.isArray(t_value) ? t_value.join(", ") : "";
        return (
            <input
                className="input-desktop flex-1"
                value={text}
                placeholder={t_value !== undefined ? "" : "—"}
                onChange={(t_e) => {
                    const items = t_e.target.value
                        .split(",")
                        .map((t_s) => t_s.trim())
                        .filter((t_s) => t_s.length > 0);
                    t_on_change(items);
                }}
            />
        );
    }
    if (t_spec.type === "uint" || t_spec.type === "double") {
        return (
            <input
                className="input-desktop w-64"
                type="number"
                step={t_spec.type === "double" ? "0.1" : "1"}
                min={t_spec.min}
                max={t_spec.max}
                value={typeof t_value === "number" || typeof t_value === "string" ? t_value : ""}
                placeholder={t_value !== undefined ? "" : "—"}
                onChange={(t_e) => {
                    if (t_e.target.value === "") {
                        t_on_change(undefined);
                        return;
                    }
                    t_on_change(t_spec.type === "double" ? Number(t_e.target.value) : Math.trunc(Number(t_e.target.value)));
                }}
            />
        );
    }
    return (
        <input
            className="input-desktop flex-1"
            type="text"
            value={typeof t_value === "number" || typeof t_value === "string" ? t_value : ""}
            placeholder={t_value !== undefined ? "" : "—"}
            onChange={(t_e) => t_on_change(t_e.target.value)}
        />
    );
}

export default function SystemConfigPanel() {
    const { showEvent: show_event } = useEvent();
    const [doc, setDoc] = useState<SystemConfigDocument | null>(null);
    const [draft, setDraft] = useState<Record<string, unknown>>({});
    const [loading, setLoading] = useState(false);
    const [saving, setSaving] = useState(false);
    const [last_result, setLastResult] = useState<SystemConfigSaveResult | null>(null);

    const load = useCallback(async () => {
        setLoading(true);
        setLastResult(null);
        try {
            const result = await fetchSystemConfig();
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load system config");
            }
            setDoc(result.data);
            setDraft(JSON.parse(JSON.stringify(result.data.values ?? {})) as Record<string, unknown>);
        } catch (error) {
            console.error("Failed to fetch system config:", error);
            show_event("error", "Unable to load system config");
        } finally {
            setLoading(false);
        }
    }, [show_event]);

    useEffect(() => {
        load();
    }, [load]);

    const sections = useMemo(() => {
        const order: string[] = [];
        const grouped = new Map<string, SystemConfigFieldSpec[]>();
        for (const spec of doc?.schema ?? []) {
            if (!grouped.has(spec.section)) {
                grouped.set(spec.section, []);
                order.push(spec.section);
            }
            grouped.get(spec.section)!.push(spec);
        }
        return order.map((t_name) => ({ name: t_name, fields: grouped.get(t_name)! }));
    }, [doc]);

    const dirty_paths = useMemo(() => {
        if (!doc) return [];
        return (doc.schema ?? [])
            .filter((t_s) => isDirty(getFieldValue(doc.values, t_s.path), getFieldValue(draft, t_s.path)))
            .map((t_s) => t_s.path);
    }, [doc, draft]);

    const handleSave = useCallback(async () => {
        if (!doc || dirty_paths.length === 0) return;
        setSaving(true);
        try {
            // Send only changed leaves: smaller blast radius, clearer report.
            let diff: Record<string, unknown> = {};
            for (const path of dirty_paths) {
                diff = setFieldValue(diff, path, getFieldValue(draft, path));
            }
            const result = await updateSystemConfig(diff);
            if (result.error || !result.data) {
                throw new Error(result.error || "Save failed");
            }
            setLastResult(result.data);
            if (result.data.applied_hot.length > 0) {
                show_event("success", `${result.data.applied_hot.length} setting(s) applied live`);
            }
            if (result.data.restart_required.length > 0) {
                show_event("warning", `${result.data.restart_required.length} setting(s) need a restart`);
            }
            if (result.data.warnings.length > 0) {
                for (const w of result.data.warnings) show_event("warning", w);
            }
            await load();
        } catch (error) {
            console.error("System config save failed:", error);
            show_event("error", error instanceof Error ? error.message : "System config save failed");
        } finally {
            setSaving(false);
        }
    }, [doc, draft, dirty_paths, load, show_event]);

    if (loading && !doc) {
        return (
            <div className="query-builder">
                <Loader2 className="animate-spin" size={18} /> <span>&nbsp;LOADING SYSTEM CONFIG…</span>
            </div>
        );
    }

    if (!doc) {
        return (
            <div className="query-builder">
                <div className="empty-state">System config unavailable.</div>
                <button className="btn-desktop" onClick={load}>
                    <RefreshCw size={14} /> <span>&nbsp;RETRY</span>
                </button>
            </div>
        );
    }

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <span className="admin-cell-muted">CONFIG FILE</span>
                    <code className="admin-cell-primary">{doc.config_path}</code>
                    <span className="admin-cell-muted">BACKUP ON SAVE → {doc.config_path}.bak</span>
                    <button className="btn-desktop" onClick={load} disabled={loading}>
                        <RefreshCw size={14} className={loading ? "drive-spin" : ""} />
                    </button>
                </div>
                <div className="query-controls-row">
                    <span className="admin-cell-muted">EFFECTIVE NOW</span>
                    <span className="admin-cell-bold">
                        multipart ≥ {String(getFieldValue(doc.live, "custom_config.s3.chunking_threshold_mb") ?? "?")} MB (original size)
                    </span>
                    <span className="admin-cell-muted">
                        max {String(getFieldValue(doc.live, "custom_config.s3.max_file_size_mb") ?? "?")} MB · part{" "}
                        {String(getFieldValue(doc.live, "custom_config.s3.chunk_part_size_mb") ?? "?")} MB
                    </span>
                </div>
            </div>

            {doc.pending_restart.length > 0 && (
                <div className="roster-card">
                    <div className="roster-title">
                        <TriangleAlert size={14} /> PENDING RESTART — {doc.pending_restart.length} SETTING(S) SAVED BUT NOT LIVE
                    </div>
                    <div className="explorer-body">
                        <pre>{doc.pending_restart.join("\n")}</pre>
                    </div>
                </div>
            )}

            {sections.map((t_section) => (
                <div className="roster-card" key={t_section.name}>
                    <div className="roster-title">{t_section.name.toUpperCase()}</div>
                    <div className="datagrid-wrapper">
                        <table className="datagrid-industrial">
                            <tbody>
                                {t_section.fields.map((spec) => {
                                    const original = getFieldValue(doc.values, spec.path);
                                    const current = getFieldValue(draft, spec.path);
                                    const dirty = isDirty(original, current);
                                    return (
                                        <tr key={spec.path} className={dirty ? "admin-row-dirty" : ""}>
                                            <td>
                                                <div className="admin-cell-bold">{spec.label}</div>
                                                <div className="admin-cell-muted">{spec.path}</div>
                                            </td>
                                            <td>
                                                <FieldEditor
                                                    t_spec={spec}
                                                    t_value={current}
                                                    t_on_change={(next) => setDraft((t_d) => setFieldValue(t_d, spec.path, next))}
                                                />
                                            </td>
                                            <td>
                                                {spec.hot ? (
                                                    <span className="badge-status badge-status--active">LIVE</span>
                                                ) : (
                                                    <span className="badge-status">RESTART</span>
                                                )}
                                            </td>
                                        </tr>
                                    );
                                })}
                            </tbody>
                        </table>
                    </div>
                </div>
            ))}

            <div className="query-controls">
                <div className="query-controls-row">
                    <button className="btn-desktop-primary" onClick={handleSave} disabled={saving || dirty_paths.length === 0}>
                        {saving ? <Loader2 className="animate-spin" size={18} /> : <Save size={18} />}
                        <span>&nbsp;SAVE {dirty_paths.length > 0 ? `(${dirty_paths.length} CHANGED)` : ""}</span>
                    </button>
                    {dirty_paths.length > 0 && (
                        <button
                            className="btn-desktop"
                            onClick={() => {
                                if (doc) setDraft(JSON.parse(JSON.stringify(doc.values ?? {})));
                            }}
                        >
                            DISCARD
                        </button>
                    )}
                </div>
            </div>

            {last_result && (
                <div className="json-explorer">
                    <div className="explorer-header">
                        <div className="explorer-header-left">
                            <span className="explorer-label">LAST SAVE RESULT</span>
                        </div>
                    </div>
                    <div className="explorer-body">
                        <pre>{JSON.stringify(last_result, null, 2)}</pre>
                    </div>
                </div>
            )}

            <LiveSessionsSection />
            <WebhooksSection />

            <div className="query-help">
                <strong>LIVE</strong> settings apply on save without a restart. <strong>RESTART</strong> settings are written to{" "}
                {doc.config_path} (previous file kept as .bak, also preserved across --init) and take effect on restart. Secrets (passwords,
                keys, tokens) are never shown or editable here — edit the file directly for those.
            </div>
        </div>
    );
}
