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

export function StorageCensusPanel({ isPlatformAdmin }: { isPlatformAdmin: boolean }) {
    const { showEvent } = useEvent();
    const [storageView, setStorageView] = useQueryTab<"census" | "formats" | "quotas" | "encryption">("view", "census", STORAGE_VIEWS);
    const [storageBuckets, setStorageBuckets] = useState<OverviewBucket[]>([]);
    const [loadingStorageOverview, setLoadingStorageOverview] = useState(false);
    const [storageSearch, setStorageSearch] = useState<StorageSearchState>(INITIAL_STORAGE_SEARCH);
    const patchStorageSearch = useCallback(
        (t_patch: Partial<StorageSearchState>) => setStorageSearch((prev) => ({ ...prev, ...t_patch })),
        [],
    );
    const [orphan, setOrphan] = useState<OrphanState>(INITIAL_ORPHAN_STATE);
    const patchOrphan = useCallback((t_patch: Partial<OrphanState>) => setOrphan((prev) => ({ ...prev, ...t_patch })), []);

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
            showEvent("error", "Unable to load storage census");
        } finally {
            setLoadingStorageOverview(false);
        }
    }, [showEvent]);

    const searchStorageByHash = useCallback(async () => {
        const hash = storageSearch.input.trim();
        if (!hash) {
            showEvent("error", "Enter an object hash (content key) first");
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
            showEvent("error", "Storage search failed");
        } finally {
            patchStorageSearch({ searching: false });
        }
    }, [storageSearch.input, patchStorageSearch, showEvent]);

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
            showEvent("error", "Orphan scan failed");
        } finally {
            patchOrphan({ scanning: false });
        }
    }, [orphan.bucket, orphan.prefix, patchOrphan, showEvent]);

    const purgeStorageOrphans = useCallback(
        async (dryRun: boolean) => {
            if (!orphan.report) return;
            // Send exactly the keys shown in the report; an empty prefix is refused server-side.
            const keys = orphan.report.garage_only.map((k) => k.key);
            if (keys.length === 0) {
                showEvent("info", "No garage-only keys to purge.");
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
                        dry_run: dryRun,
                    }),
                });
                const payload = await readBody<{ error?: string; deleted?: unknown[]; errors?: unknown[]; skipped?: unknown[] }>(response);
                if (!response.ok) {
                    throw new Error(payload.error || "Purge failed");
                }
                patchOrphan({ purgeResult: payload });
                if (!dryRun) {
                    const deleted = payload.deleted?.length ?? 0;
                    const failed = payload.errors?.length ?? 0;
                    const skipped = payload.skipped?.length ?? 0;
                    showEvent(failed > 0 ? "error" : "success", `Purged ${deleted} key(s), ${skipped} skipped, ${failed} failed`);
                    scanStorageOrphans();
                }
            } catch (error) {
                console.error("Purge failed:", error);
                showEvent("error", error instanceof Error ? error.message : "Orphan purge failed");
            } finally {
                patchOrphan({ purging: false });
            }
        },
        [orphan.report, patchOrphan, scanStorageOrphans, showEvent],
    );

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <button
                        className={`admin-mode-btn ${storageView === "census" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("census")}
                    >
                        <Database size={16} /> <span>Census & Garbage</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${storageView === "formats" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("formats")}
                    >
                        <span>Formats</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${storageView === "quotas" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("quotas")}
                    >
                        <span>Quotas</span>
                    </button>
                    <button
                        className={`admin-mode-btn ${storageView === "encryption" ? "admin-mode-btn-active" : ""}`}
                        onClick={() => setStorageView("encryption")}
                    >
                        <span>Encryption</span>
                    </button>
                    {isPlatformAdmin && (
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
            {storageView === "census" && (
                <>
                    <div className="query-controls">
                        <div className="query-controls-row">
                            <button className="btn-desktop-primary" onClick={fetchStorageOverview} disabled={loadingStorageOverview}>
                                {loadingStorageOverview ? <Loader2 className="animate-spin" size={18} /> : <RefreshCw size={18} />}
                                <span>&nbsp;Load Census</span>
                            </button>
                        </div>
                    </div>

                    {storageBuckets.length > 0 && (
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
                                        {storageBuckets.map((b) => (
                                            <tr key={b.name}>
                                                <td className="admin-cell-primary">{b.name}</td>
                                                <td>
                                                    {b.garage?.objects}
                                                    {b.garage?.truncated ? "+" : ""}
                                                </td>
                                                <td>{b.garage?.bytes}</td>
                                                <td>{b.db?.objects}</td>
                                                <td>{b.db?.bytes}</td>
                                                <td>{b.db?.files}</td>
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
                                value={storageSearch.input}
                                onChange={(e) => patchStorageSearch({ input: e.target.value })}
                                onKeyDown={(e) => {
                                    if (e.key === "Enter") searchStorageByHash();
                                }}
                            />
                            <button className="btn-desktop-primary w-12" onClick={searchStorageByHash} disabled={storageSearch.searching}>
                                {storageSearch.searching ? <Loader2 className="animate-spin" size={18} /> : <Search size={18} />}
                            </button>
                        </div>
                    </div>

                    {storageSearch.result != null && (
                        <div className="json-explorer">
                            <div className="explorer-header">
                                <div className="explorer-header-left">
                                    <Terminal size={14} className="admin-cell-primary" />
                                    <span className="explorer-label">Hash Lookup Result</span>
                                </div>
                            </div>
                            <div className="explorer-body">
                                <pre>{JSON.stringify(storageSearch.result, null, 2)}</pre>
                            </div>
                        </div>
                    )}

                    <div className="query-controls">
                        <div className="query-controls-row">
                            <input
                                className="input-desktop w-64"
                                placeholder="Bucket (default)"
                                value={orphan.bucket}
                                onChange={(e) => patchOrphan({ bucket: e.target.value })}
                            />
                            <input
                                className="input-desktop flex-1"
                                placeholder="Key prefix filter (optional)"
                                value={orphan.prefix}
                                onChange={(e) => patchOrphan({ prefix: e.target.value })}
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
                                            {orphan.report.garage_only.map((k) => (
                                                <tr key={k.key}>
                                                    <td className="admin-cell-primary">{k.key}</td>
                                                    <td>{k.size}</td>
                                                    <td>{k.etag}</td>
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
                                            {orphan.report.db_missing.map((k) => (
                                                <tr key={k.key}>
                                                    <td className="admin-cell-primary">{k.key}</td>
                                                    <td>{k.size}</td>
                                                </tr>
                                            ))}
                                        </tbody>
                                    </table>
                                </div>
                            )}
                            {isPlatformAdmin ? (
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
            {storageView === "formats" && <FormatsPanel />}
            {storageView === "quotas" && <QuotasPanel />}
            {storageView === "encryption" && <EncryptionPoliciesPanel />}
        </div>
    );
}
