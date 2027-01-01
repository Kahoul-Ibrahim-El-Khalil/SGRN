import { useState, useCallback } from "react";
import { Database, Loader2, RefreshCw, Search, Terminal } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { authenticatedFetch, jsonBody, readBody } from "@/backend/api/fetcher";
import type { PurgeOrphansRequest } from "@sgrn/datastore/requests";
import type { OverviewResponse, OrphansResponse, OverviewBucket } from "@sgrn/types";
import { FormatsPanel, QuotasPanel, EncryptionPoliciesPanel } from "@/pages/admin/storage_governance";
import { useQueryTab } from "@/pages/admin/hooks/useQueryTab";

interface OrphanState {
    bucket: string;
    prefix: string;
    report: OrphansResponse | null;
    scanning: boolean;
    purgeResult: unknown;
    purging: boolean;
}

const INITIAL_ORPHAN_STATE: OrphanState = {
    bucket: "",
    prefix: "",
    report: null,
    scanning: false,
    purgeResult: null,
    purging: false,
};

interface StorageSearchState {
    input: string;
    result: unknown;
    searching: boolean;
}

const INITIAL_STORAGE_SEARCH: StorageSearchState = {
    input: "",
    result: null,
    searching: false,
};

const STORAGE_VIEWS = ["census", "formats", "quotas", "encryption"] as const;

export function StorageCensusPanel({ isPlatformAdmin: t_is_platform_admin }: { isPlatformAdmin: boolean }) {
    const { showEvent: show_event } = useEvent();
    const [storage_view, setStorageView] = useQueryTab<"census" | "formats" | "quotas" | "encryption">("view", "census", STORAGE_VIEWS);
    const [storage_buckets, setStorageBuckets] = useState<OverviewBucket[]>([]);
    const [loading_storage_overview, setLoadingStorageOverview] = useState(false);
    const [storage_search, setStorageSearch] = useState<StorageSearchState>(INITIAL_STORAGE_SEARCH);
    const patchStorageSearch = useCallback(
        (t_patch: Partial<StorageSearchState>) => setStorageSearch((t_prev) => ({ ...t_prev, ...t_patch })),
        [],
    );
    const [orphan, setOrphan] = useState<OrphanState>(INITIAL_ORPHAN_STATE);
    const patchOrphan = useCallback((t_patch: Partial<OrphanState>) => setOrphan((t_prev) => ({ ...t_prev, ...t_patch })), []);

    const fetchStorageOverview = useCallback(async () => {
        setLoadingStorageOverview(true);
        try {
            const response = await authenticatedFetch(AdminBackendApiEndpoints.STORAGE_OVERVIEW);
            const payload = await readBody<OverviewResponse & { error?: string }>(response);
            if (!response.ok) {
                throw new Error(payload.error || "Failed to load storage census");
            }
            setStorageBuckets(Array.isArray(payload.buckets) ? payload.buckets : []);
        } catch (error) {
            console.error("Failed to fetch storage overview:", error);
            show_event("error", "Unable to load storage census");
        } finally {
            setLoadingStorageOverview(false);
        }
    }, [show_event]);

    const searchStorageByHash = useCallback(async () => {
        const hash = storage_search.input.trim();
        if (!hash) {
            show_event("error", "Enter an object hash (content key) first");
            return;
        }
        patchStorageSearch({ searching: true });
        try {
            const response = await authenticatedFetch(`${AdminBackendApiEndpoints.STORAGE_SEARCH}?key=${encodeURIComponent(hash)}`);
            const payload = await readBody<Record<string, unknown> & { error?: string }>(response);
            if (!response.ok) {
                throw new Error(payload.error || "Storage search failed");
            }
            patchStorageSearch({ result: payload });
        } catch (error) {
            console.error("Storage search failed:", error);
            show_event("error", "Storage search failed");
        } finally {
            patchStorageSearch({ searching: false });
        }
    }, [storage_search.input, patchStorageSearch, show_event]);

    const scanStorageOrphans = useCallback(async () => {
        patchOrphan({ scanning: true, purgeResult: null });
        try {
            const params = new URLSearchParams();
            if (orphan.bucket.trim()) params.set("bucket", orphan.bucket.trim());
            if (orphan.prefix.trim()) params.set("prefix", orphan.prefix.trim());
            const query = params.toString() ? `?${params.toString()}` : "";
            const response = await authenticatedFetch(`${AdminBackendApiEndpoints.STORAGE_ORPHANS}${query}`);
            const payload = await readBody<OrphansResponse & { error?: string }>(response);
            if (!response.ok) {
                throw new Error(payload.error || "Orphan scan failed");
            }
            patchOrphan({ report: payload });
        } catch (error) {
            console.error("Orphan scan failed:", error);
            show_event("error", "Orphan scan failed");
        } finally {
            patchOrphan({ scanning: false });
        }
    }, [orphan.bucket, orphan.prefix, patchOrphan, show_event]);

    const purgeStorageOrphans = useCallback(
        async (t_dry_run: boolean) => {
            if (!orphan.report) return;
            // Send exactly the keys shown in the report; an empty prefix is refused server-side.
            const keys = orphan.report.garage_only.map((t_k) => t_k.key);
            if (keys.length === 0) {
                show_event("info", "No garage-only keys to purge.");
                return;
            }
            patchOrphan({ purging: true });
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.STORAGE_PURGE_ORPHANS, {
                    method: "POST",
                    ...jsonBody<PurgeOrphansRequest>({
                        bucket: orphan.report.bucket,
                        keys,
                        limit: keys.length,
                        dry_run: t_dry_run,
                    }),
                });
                const payload = await readBody<{ error?: string; deleted?: unknown[]; errors?: unknown[]; skipped?: unknown[] }>(response);
                if (!response.ok) {
                    throw new Error(payload.error || "Purge failed");
                }
                patchOrphan({ purgeResult: payload });
                if (!t_dry_run) {
                    const deleted = payload.deleted?.length ?? 0;
                    const failed = payload.errors?.length ?? 0;
                    const skipped = payload.skipped?.length ?? 0;
                    show_event(failed > 0 ? "error" : "success", `Purged ${deleted} key(s), ${skipped} skipped, ${failed} failed`);
                    scanStorageOrphans();
                }
            } catch (error) {
                console.error("Purge failed:", error);
                show_event("error", error instanceof Error ? error.message : "Orphan purge failed");
            } finally {
                patchOrphan({ purging: false });
            }
        },
        [orphan.report, patchOrphan, scanStorageOrphans, show_event],
    );

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <button
                        className={`admin-mode-btn ${storage_view === "census" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("census")}
                    >
                        <Database size={16} /> <span>Census & Garbage</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${storage_view === "formats" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("formats")}
                    >
                        <span>Formats</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${storage_view === "quotas" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("quotas")}
                    >
                        <span>Quotas</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${storage_view === "encryption" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("encryption")}
                    >
                        <span>Encryption</span>
                    </button>
                    {t_is_platform_admin && (
                        <a
                            href="/api/v1/admin/garage/ui/"
                            target="_blank"
                            rel="noopener noreferrer"
                            className="btn-desktop"
                            title="Open Garage embedded admin console (Platform Admin only)"
                        >
                            <span>Garage Admin UI ↗</span>
                        </a>
                    )}
                </div>
            </div>
            {storage_view === "census" && (
                <>
                    <div className="query-controls">
                        <div className="query-controls-row">
                            <button className="btn-desktop-primary" onClick={fetchStorageOverview} disabled={loading_storage_overview}>
                                {loading_storage_overview ? <Loader2 className="animate-spin" size={18} /> : <RefreshCw size={18} />}
                                <span>&nbsp;Load Census</span>
                            </button>
                        </div>
                    </div>

                    {storage_buckets.length > 0 && (
                        <div className="roster-card">
                            <div className="roster-title">Bucket Census — Garage vs Database</div>
                            <div className="datagrid-wrapper">
                                <table className="datagrid-industrial">
                                    <thead>
                                        <tr>
                                            <th>Bucket</th>
                                            <th>Garage Objs</th>
                                            <th>Garage Bytes</th>
                                            <th>DB Objs</th>
                                            <th>DB Bytes</th>
                                            <th>Files</th>
                                        </tr>
                                    </thead>
                                    <tbody>
                                        {storage_buckets.map((t_b) => (
                                            <tr key={t_b.name}>
                                                <td className="admin-cell-primary">{t_b.name}</td>
                                                <td>
                                                    {t_b.garage?.objects}
                                                    {t_b.garage?.truncated ? "+" : ""}
                                                </td>
                                                <td>{t_b.garage?.bytes}</td>
                                                <td>{t_b.db?.objects}</td>
                                                <td>{t_b.db?.bytes}</td>
                                                <td>{t_b.db?.files}</td>
                                            </tr>
                                        ))}
                                    </tbody>
                                </table>
                            </div>
                        </div>
                    )}

                    <div className="query-controls">
                        <div className="query-controls-row">
                            <input
                                className="input-desktop flex-1"
                                placeholder="Object hash (content key, base64url sha512)"
                                value={storage_search.input}
                                onChange={(t_e) => patchStorageSearch({ input: t_e.target.value })}
                                onKeyDown={(t_e) => {
                                    if (t_e.key === "Enter") searchStorageByHash();
                                }}
                            />
                            <button className="btn-desktop-primary w-12" onClick={searchStorageByHash} disabled={storage_search.searching}>
                                {storage_search.searching ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                            </button>
                        </div>
                    </div>

                    {storage_search.result != null && (
                        <div className="json-explorer">
                            <div className="explorer-header">
                                <div className="explorer-header-left">
                                    <Terminal size={14} className="admin-cell-primary" />
                                    <span className="explorer-label">Hash Lookup Result</span>
                                </div>
                            </div>
                            <div className="explorer-body">
                                <pre>{JSON.stringify(storage_search.result, null, 2)}</pre>
                            </div>
                        </div>
                    )}

                    <div className="query-controls">
                        <div className="query-controls-row">
                            <input
                                className="input-desktop w-64"
                                placeholder="Bucket (default)"
                                value={orphan.bucket}
                                onChange={(t_e) => patchOrphan({ bucket: t_e.target.value })}
                            />
                            <input
                                className="input-desktop flex-1"
                                placeholder="Key prefix filter (optional)"
                                value={orphan.prefix}
                                onChange={(t_e) => patchOrphan({ prefix: t_e.target.value })}
                            />
                            <button className="btn-desktop-primary" onClick={scanStorageOrphans} disabled={orphan.scanning}>
                                {orphan.scanning ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                                <span>&nbsp;Scan Garbage</span>
                            </button>
                        </div>
                    </div>

                    {orphan.report && (
                        <div className="roster-card">
                            <div className="roster-title">
                                ORPHAN SCAN — {orphan.report.bucket} — {orphan.report.garage_scanned} KEYS SCANNED
                                {orphan.report.garage_truncated ? " (TRUNCATED)" : ""} — GARAGE-ONLY {orphan.report.garage_only_count} (
                                {orphan.report.garage_only_bytes} BYTES) — DB ROWS MISSING OBJECTS {orphan.report.db_missing?.length ?? 0}
                            </div>
                            {orphan.report.garage_only?.length > 0 && (
                                <div className="datagrid-wrapper">
                                    <table className="datagrid-industrial">
                                        <thead>
                                            <tr>
                                                <th>Garage-only Key (Purge Candidate)</th>
                                                <th>Size</th>
                                                <th>ETag</th>
                                            </tr>
                                        </thead>
                                        <tbody>
                                            {orphan.report.garage_only.map((t_k) => (
                                                <tr key={t_k.key}>
                                                    <td className="admin-cell-primary">{t_k.key}</td>
                                                    <td>{t_k.size}</td>
                                                    <td>{t_k.etag}</td>
                                                </tr>
                                            ))}
                                        </tbody>
                                    </table>
                                </div>
                            )}
                            {orphan.report.db_missing?.length > 0 && (
                                <div className="datagrid-wrapper">
                                    <table className="datagrid-industrial">
                                        <thead>
                                            <tr>
                                                <th>DB Row Without Garage Object (Broken Ref)</th>
                                                <th>Size</th>
                                            </tr>
                                        </thead>
                                        <tbody>
                                            {orphan.report.db_missing.map((t_k) => (
                                                <tr key={t_k.key}>
                                                    <td className="admin-cell-primary">{t_k.key}</td>
                                                    <td>{t_k.size}</td>
                                                </tr>
                                            ))}
                                        </tbody>
                                    </table>
                                </div>
                            )}
                            {t_is_platform_admin ? (
                                <div className="query-controls-row">
                                    <button className="btn-desktop" onClick={() => purgeStorageOrphans(true)} disabled={orphan.purging}>
                                        Dry-Run Purge
                                    </button>
                                    <button
                                        className="btn-desktop-primary"
                                        onClick={() => purgeStorageOrphans(false)}
                                        disabled={orphan.purging}
                                    >
                                        {orphan.purging ? <Loader2 className="animate-spin" size={18} /> : <span>Confirm Purge</span>}
                                    </button>
                                </div>
                            ) : (
                                <div className="query-help">
                                    <em>
                                        Orphan physical purge requires Platform Administrator privileges. Inspection is read-only for tenant
                                        administrators.
                                    </em>
                                </div>
                            )}
                            {orphan.purgeResult != null && (
                                <div className="explorer-body">
                                    <pre>{JSON.stringify(orphan.purgeResult, null, 2)}</pre>
                                </div>
                            )}
                        </div>
                    )}

                    <div className="query-help">
                        <strong>Garbage collection:</strong> scan first, dry-run purge second, confirm purge last. Purge only deletes Garage
                        keys with no database row — re-verified at delete time. DB rows missing their Garage object are reported, never
                        deleted.
                    </div>
                </>
            )}
            {storage_view === "formats" && <FormatsPanel />}
            {storage_view === "quotas" && <QuotasPanel />}
            {storage_view === "encryption" && <EncryptionPoliciesPanel />}
        </div>
    );
}
