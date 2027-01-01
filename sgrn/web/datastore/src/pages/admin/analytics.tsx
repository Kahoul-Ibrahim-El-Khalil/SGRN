import { useState, useCallback, useEffect } from "react";
import { Loader2, Search, RefreshCw, Trash2, ShieldAlert, Activity, ShieldCheck } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import {
    fetchAnalyticsOverview,
    fetchAnalyticsBreakdown,
    formatBytes,
    type AnalyticsOverview,
    type BreakdownKind,
    type BreakdownRow,
} from "@/backend/api/analytics";
import { fetchAuditLogs, purgeAuditLogs, verifyAuditLogs, type AuditLogEntry, type VerifyAuditLogsResult } from "@/backend/api/audit";

function StatCell({ t_label, t_value, t_sub }: { t_label: string; t_value: string; t_sub?: string }) {
    return (
        <div className="stat-tile">
            <div className="stat-tile-label">{t_label}</div>
            <div className="stat-tile-value">{t_value}</div>
            <div className="stat-tile-sub">{t_sub ?? "\u00a0"}</div>
        </div>
    );
}

export default function AnalyticsPanel() {
    const { showEvent: show_event } = useEvent();
    const [overview, setOverview] = useState<AnalyticsOverview | null>(null);
    const [loading, setLoading] = useState(false);
    const [breakdown_kind, setBreakdownKind] = useState<BreakdownKind>("domain");
    const [breakdown_search, setBreakdownSearch] = useState("");
    const [breakdown_rows, setBreakdownRows] = useState<BreakdownRow[]>([]);
    const [loading_breakdown, setLoadingBreakdown] = useState(false);

    // Audit State
    const [auditLogs, setAuditLogs] = useState<AuditLogEntry[]>([]);
    const [loading_audit, setLoadingAudit] = useState(false);
    const [audit_action_filter, setAuditActionFilter] = useState("");
    const [purge_days, setPurgeDays] = useState(30);
    const [purging, setPurging] = useState(false);
    const [verifying, setVerifying] = useState(false);
    const [verify_result, setVerifyResult] = useState<VerifyAuditLogsResult | null>(null);

    const loadOverview = useCallback(async () => {
        setLoading(true);
        try {
            const result = await fetchAnalyticsOverview();
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load analytics");
            }
            setOverview(result.data);
        } catch (error) {
            console.error("Failed to fetch analytics:", error);
            show_event("error", "Unable to load analytics overview");
        } finally {
            setLoading(false);
        }
    }, [show_event]);

    const loadBreakdown = useCallback(async () => {
        setLoadingBreakdown(true);
        try {
            const result = await fetchAnalyticsBreakdown(breakdown_kind, breakdown_search);
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load breakdown");
            }
            setBreakdownRows(result.data.rows);
        } catch (error) {
            console.error("Failed to fetch breakdown:", error);
            show_event("error", "Unable to load breakdown");
        } finally {
            setLoadingBreakdown(false);
        }
    }, [breakdown_kind, breakdown_search, show_event]);

    const loadAudit = useCallback(async () => {
        setLoadingAudit(true);
        try {
            const result = await fetchAuditLogs({ action: audit_action_filter, limit: 50 });
            if (result.error || !result.data) {
                throw new Error(result.error || "Failed to load audit logs");
            }
            setAuditLogs(result.data.audit_logs);
        } catch (error) {
            console.error("Failed to fetch audit logs:", error);
            show_event("error", "Unable to load audit logs");
        } finally {
            setLoadingAudit(false);
        }
    }, [audit_action_filter, show_event]);

    const handlePurgeAudit = useCallback(async () => {
        setPurging(true);
        try {
            const result = await purgeAuditLogs(purge_days);
            if (result.error || !result.data) {
                throw new Error(result.error || "Purge failed");
            }
            show_event(
                "success",
                `Purged ${result.data.records_purged} audit records older than ${result.data.older_than_days} days. Logged 'audit.purged' event.`,
            );
            await loadAudit();
        } catch (error) {
            console.error("Audit purge failed:", error);
            show_event("error", error instanceof Error ? error.message : "Audit purge failed");
        } finally {
            setPurging(false);
        }
    }, [purge_days, loadAudit, show_event]);

    const handleVerifyAudit = useCallback(async () => {
        setVerifying(true);
        try {
            const result = await verifyAuditLogs();
            // The backend returns 409 when the chain is tampered — still a
            // well-formed VerifyAuditLogsResult body, so both outcomes flow
            // through result.data.
            if (!result.data) {
                throw new Error(result.error || "Verification failed");
            }
            setVerifyResult(result.data);
            if (result.data.is_valid) {
                show_event(
                    "success",
                    `Audit chain verified: ${result.data.total_rows} rows, ${result.data.verified_checkpoints} checkpoints intact.`,
                );
            } else {
                show_event(
                    "error",
                    `AUDIT CHAIN TAMPERED — first break at seq ${result.data.first_broken_seq ?? "?"} (row ${result.data.first_broken_id ?? "?"}): ${result.data.message}`,
                );
            }
        } catch (error) {
            console.error("Audit verification failed:", error);
            show_event("error", error instanceof Error ? error.message : "Audit verification failed");
        } finally {
            setVerifying(false);
        }
    }, [show_event]);

    useEffect(() => {
        loadOverview();
        loadBreakdown();
        loadAudit();
    }, [loadOverview, loadBreakdown, loadAudit]);

    const max_day_files = Math.max(1, ...(overview?.timeseries_30d.map((t_p) => t_p.files) ?? [1]));

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <button className="btn-desktop-primary" onClick={loadOverview} disabled={loading}>
                        {loading ? <Loader2 className="animate-spin" size={18} /> : <RefreshCw size={18} />}
                        <span>&nbsp;LOAD ANALYTICS</span>
                    </button>
                </div>
            </div>

            {overview && (
                <>
                    <div className="stat-grid">
                        <StatCell t_label="FILES" t_value={String(overview.counts.files)} t_sub={`${overview.counts.objects} objects`} />
                        <StatCell t_label="VIRTUAL BYTES" t_value={formatBytes(overview.bytes.virtual)} />
                        <StatCell
                            t_label="STORED BYTES"
                            t_value={formatBytes(overview.bytes.stored)}
                            t_sub={`${formatBytes(overview.bytes.saved_by_compression)} saved`}
                        />
                        <StatCell
                            t_label="USERS"
                            t_value={String(overview.counts.users)}
                            t_sub={`${overview.counts.automated_services} services`}
                        />
                        <StatCell
                            t_label="ORGANISATIONS"
                            t_value={String(overview.counts.organisations)}
                            t_sub={`${overview.counts.domains} domains`}
                        />
                        <StatCell
                            t_label="GRANTS"
                            t_value={String(overview.counts.permission_grants)}
                            t_sub={`${overview.counts.formats} formats`}
                        />
                    </div>

                    {overview.timeseries_30d.length > 0 && (
                        <div className="roster-card">
                            <div className="roster-title">UPLOADS — LAST 30 DAYS</div>
                            <div className="bar-chart">
                                {overview.timeseries_30d.map((t_p) => (
                                    <div key={t_p.day} className="bar-row">
                                        <span className="bar-label">{t_p.day}</span>
                                        <div className="bar-track">
                                            <div
                                                className="bar-fill"
                                                style={
                                                    {
                                                        "--progress": `${Math.round((t_p.files / max_day_files) * 100)}%`,
                                                    } as React.CSSProperties
                                                }
                                            />
                                        </div>
                                        <span className="bar-value">
                                            {t_p.files} · {formatBytes(t_p.bytes_virtual)}
                                        </span>
                                    </div>
                                ))}
                            </div>
                        </div>
                    )}

                    <div className="query-controls-row">
                        {overview.top_extensions.length > 0 && (
                            <div className="roster-card flex-1">
                                <div className="roster-title">TOP EXTENSIONS</div>
                                <div className="datagrid-wrapper">
                                    <table className="datagrid-industrial">
                                        <thead>
                                            <tr>
                                                <th>EXT</th>
                                                <th>FILES</th>
                                                <th>BYTES</th>
                                            </tr>
                                        </thead>
                                        <tbody>
                                            {overview.top_extensions.map((t_e) => (
                                                <tr key={t_e.extension}>
                                                    <td className="admin-cell-primary">{t_e.extension}</td>
                                                    <td>{t_e.files}</td>
                                                    <td>{formatBytes(t_e.bytes_virtual)}</td>
                                                </tr>
                                            ))}
                                        </tbody>
                                    </table>
                                </div>
                            </div>
                        )}
                        {overview.top_uploaders.length > 0 && (
                            <div className="roster-card flex-1">
                                <div className="roster-title">TOP UPLOADERS</div>
                                <div className="datagrid-wrapper">
                                    <table className="datagrid-industrial">
                                        <thead>
                                            <tr>
                                                <th>ACTOR</th>
                                                <th>FILES</th>
                                                <th>BYTES</th>
                                            </tr>
                                        </thead>
                                        <tbody>
                                            {overview.top_uploaders.map((t_e) => (
                                                <tr key={t_e.actor}>
                                                    <td className="admin-cell-primary">{t_e.actor}</td>
                                                    <td>{t_e.files}</td>
                                                    <td>{formatBytes(t_e.bytes_virtual)}</td>
                                                </tr>
                                            ))}
                                        </tbody>
                                    </table>
                                </div>
                            </div>
                        )}
                    </div>

                    {overview.recent_files.length > 0 && (
                        <div className="roster-card">
                            <div className="roster-title">MOST RECENT FILES</div>
                            <div className="datagrid-wrapper">
                                <table className="datagrid-industrial">
                                    <thead>
                                        <tr>
                                            <th>NAME</th>
                                            <th>ACTOR</th>
                                            <th>BYTES</th>
                                            <th>AT</th>
                                        </tr>
                                    </thead>
                                    <tbody>
                                        {overview.recent_files.map((t_f, t_i) => (
                                            <tr key={`${t_f.name}-${t_i}`}>
                                                <td className="admin-cell-primary">{t_f.name}</td>
                                                <td>{t_f.actor}</td>
                                                <td>{formatBytes(t_f.bytes_virtual)}</td>
                                                <td className="admin-cell-muted">{t_f.at}</td>
                                            </tr>
                                        ))}
                                    </tbody>
                                </table>
                            </div>
                        </div>
                    )}
                </>
            )}

            <div className="roster-card">
                <div className="roster-title">BREAKDOWN LEDGER</div>
                <div className="query-controls-row">
                    <select
                        className="input-desktop w-64"
                        value={breakdown_kind}
                        onChange={(t_e) => setBreakdownKind(t_e.target.value as BreakdownKind)}
                    >
                        <option value="domain">BY DOMAIN</option>
                        <option value="organisation">BY ORGANISATION</option>
                        <option value="user">BY USER</option>
                        <option value="service">BY SERVICE</option>
                    </select>
                    <input
                        className="input-desktop flex-1"
                        placeholder="SEARCH SLICE"
                        value={breakdown_search}
                        onChange={(t_e) => setBreakdownSearch(t_e.target.value)}
                        onKeyDown={(t_e) => {
                            if (t_e.key === "Enter") loadBreakdown();
                        }}
                    />
                    <button className="btn-desktop-primary w-12" onClick={loadBreakdown} disabled={loading_breakdown}>
                        {loading_breakdown ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                    </button>
                </div>
                {breakdown_rows.length > 0 && (
                    <div className="datagrid-wrapper">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>{breakdown_kind.toUpperCase()}</th>
                                    <th>FILES</th>
                                    <th>BYTES</th>
                                    <th>{breakdown_kind === "domain" || breakdown_kind === "organisation" ? "ACTORS" : "CAPS"}</th>
                                </tr>
                            </thead>
                            <tbody>
                                {breakdown_rows.map((t_r) => (
                                    <tr key={t_r.slice}>
                                        <td className="admin-cell-primary">{t_r.slice}</td>
                                        <td>{t_r.files}</td>
                                        <td>{formatBytes(t_r.bytes_virtual)}</td>
                                        <td>
                                            {t_r.actors !== undefined
                                                ? t_r.actors
                                                : `${t_r.storage_limit_bytes === null ? "∞" : formatBytes(t_r.storage_limit_bytes ?? 0)} / ${t_r.entry_count_limit === null ? "∞" : t_r.entry_count_limit}`}
                                        </td>
                                    </tr>
                                ))}
                            </tbody>
                        </table>
                    </div>
                )}
            </div>

            <div className="roster-card">
                <div className="roster-title flex items-center justify-between">
                    <span className="flex items-center gap-2">
                        <Activity size={16} /> PLATFORM AUDIT TRAIL
                    </span>
                    <button
                        className="btn-desktop-secondary text-xs px-2 py-1 flex items-center gap-1"
                        onClick={loadAudit}
                        disabled={loading_audit}
                    >
                        <RefreshCw size={12} className={loading_audit ? "animate-spin" : ""} /> REFRESH AUDIT
                    </button>
                </div>
                <div className="query-controls-row">
                    <input
                        className="input-desktop flex-1"
                        placeholder="FILTER BY ACTION (e.g. auth.login, user.created, audit.purged)"
                        value={audit_action_filter}
                        onChange={(t_e) => setAuditActionFilter(t_e.target.value)}
                        onKeyDown={(t_e) => {
                            if (t_e.key === "Enter") loadAudit();
                        }}
                    />
                    <button className="btn-desktop-primary" onClick={loadAudit} disabled={loading_audit}>
                        {loading_audit ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                        <span>&nbsp;FILTER</span>
                    </button>
                </div>

                {auditLogs.length > 0 ? (
                    <div className="datagrid-wrapper admin-mt-1">
                        <table className="datagrid-industrial">
                            <thead>
                                <tr>
                                    <th>TIMESTAMP</th>
                                    <th>ACTION</th>
                                    <th>ACTOR</th>
                                    <th>TARGET</th>
                                    <th>IP</th>
                                    <th>STATUS</th>
                                </tr>
                            </thead>
                            <tbody>
                                {auditLogs.map((t_log) => (
                                    <tr key={t_log.id}>
                                        <td className="admin-cell-muted admin-cell-small">{t_log.created_at}</td>
                                        <td>
                                            <span
                                                className={`audit-action ${t_log.action.startsWith("audit.") ? "audit-action--audit" : "audit-action--default"}`}
                                            >
                                                {t_log.action}
                                            </span>
                                        </td>
                                        <td>
                                            <div className="admin-cell-bold">{t_log.actor_name}</div>
                                            <div className="admin-cell-muted admin-cell-smaller">{t_log.actor_type}</div>
                                        </td>
                                        <td>
                                            {t_log.target_type ? (
                                                <code>
                                                    {t_log.target_type}:{t_log.target_id}
                                                </code>
                                            ) : (
                                                "-"
                                            )}
                                        </td>
                                        <td className="admin-cell-muted admin-cell-small">{t_log.ip}</td>
                                        <td>
                                            <span
                                                className={`status-badge ${t_log.status === "success" ? "status-badge--success" : "status-badge--error"}`}
                                            >
                                                {t_log.status.toUpperCase()}
                                            </span>
                                        </td>
                                    </tr>
                                ))}
                            </tbody>
                        </table>
                    </div>
                ) : (
                    <div className="query-help admin-mt-1">No audit records matched the filter criteria.</div>
                )}
            </div>

            <div className="roster-card admin-danger-zone">
                <div className="roster-title flex items-center gap-2 text-rose-400">
                    <ShieldAlert size={18} className="admin-danger-icon" /> AUDITABLE MASTER CLEARANCE (DANGER ZONE)
                </div>
                <div className="query-help admin-mb-1">
                    Purging audit logs removes historical compliance entries older than the selected threshold. Every purge action
                    automatically logs an immutable <strong>audit.purged</strong> event capturing who executed the clearance and how many
                    rows were purged.
                </div>
                <div className="query-controls-row">
                    <span className="admin-cell-muted">PURGE ENTRIES OLDER THAN:</span>
                    <input
                        type="number"
                        className="input-desktop w-28"
                        value={purge_days}
                        onChange={(t_e) => setPurgeDays(Number(t_e.target.value))}
                        min={1}
                    />
                    <span className="admin-cell-muted">DAYS</span>
                    <button
                        className="btn-desktop"
                        onClick={handleVerifyAudit}
                        disabled={verifying}
                        title="Re-verify the tamper-evident hash chain over all audit rows"
                    >
                        {verifying ? <Loader2 className="animate-spin" size={18} /> : <ShieldCheck size={18} />}
                        <span>&nbsp;VERIFY CHAIN</span>
                    </button>
                    <button className="btn-desktop-primary btn-desktop--danger" onClick={handlePurgeAudit} disabled={purging}>
                        {purging ? <Loader2 className="animate-spin" size={18} /> : <Trash2 size={18} />}
                        <span>&nbsp;EXECUTE AUDIT CLEARANCE</span>
                    </button>
                </div>
                {verify_result && (
                    <div
                        className={`query-help admin-verify-result ${verify_result.is_valid ? "admin-verify-result--valid" : "admin-verify-result--invalid"}`}
                    >
                        {verify_result.is_valid ? "✔ " : "✘ "}
                        {verify_result.is_valid
                            ? `Chain VERIFIED — ${verify_result.total_rows} rows, ${verify_result.verified_checkpoints} checkpoints intact.`
                            : `Chain TAMPERED — first break at seq ${verify_result.first_broken_seq ?? "?"} (row ${
                                  verify_result.first_broken_id ?? "?"
                              }). ${verify_result.message}`}
                    </div>
                )}
            </div>
        </div>
    );
}
