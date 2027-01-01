// State and actions of the admin storage tools: bucket census, search by
// content key, and the orphan scan / purge workflow.
import { useState } from "react";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { authenticatedFetch, expectOk, jsonBody } from "@/backend/api/fetcher";
import { useEvent } from "@/contexts/EventContext";
import { useAsyncResource } from "@/hooks/useAsyncResource";
import { useFormState } from "@/hooks/useFormState";
import { usePending } from "@/hooks/usePending";
import { errorMessage } from "@/lib/errors";
import type { JsonObject, PurgeOrphansRequest } from "@sgrn/datastore/requests";
import type { OrphansResponse, OverviewResponse } from "@sgrn/types";

type BucketStats = OverviewResponse["buckets"][number];

/** GET /admin/storage/search — where one content key lives. */
export interface KeySearchResult {
    bucket: string;
    key: string;
    db?: JsonObject | null;
    files?: JsonObject[] | null;
    /** S3 stat document for the object; null when absent or unreachable. */
    garage: JsonObject | null;
    garage_error?: string | null;
}

/** POST /admin/storage/purge-orphans — dry run or real deletion. */
export interface PurgeResult {
    bucket: string;
    dry_run: boolean;
    deleted?: string[];
    would_delete?: unknown[];
    would_delete_count?: number;
    /** Per-key delete errors reported by the S3 backend. */
    errors?: JsonObject[];
    skipped?: unknown[];
}

async function listBuckets(t_signal: AbortSignal): Promise<BucketStats[]> {
    const response = await authenticatedFetch(AdminBackendApiEndpoints.STORAGE_OVERVIEW, {
        signal: t_signal,
    });
    const payload = await expectOk<OverviewResponse>(response, "Failed to load storage census");
    return Array.isArray(payload.buckets) ? payload.buckets : [];
}

export function useStorageAdmin() {
    const { showEvent: show_event } = useEvent();

    // ── Census ──────────────────────────────────────────────────────────────
    const census = useAsyncResource<BucketStats[]>(listBuckets, [], {
        auto: false,
        onError: () => show_event("error", "Unable to load storage census"),
    });

    // ── Search by content key ───────────────────────────────────────────────
    const search_form = useFormState({ hash: "" });
    const [storage_search_result, setStorageSearchResult] = useState<KeySearchResult | null>(null);
    const searching = usePending();

    const searchStorageByHash = () => {
        const hash = search_form.values.hash.trim();
        if (!hash) {
            show_event("error", "Enter an object hash (content key) first");
            return;
        }
        return searching.run(async () => {
            try {
                const response = await authenticatedFetch(`${AdminBackendApiEndpoints.STORAGE_SEARCH}?key=${encodeURIComponent(hash)}`);
                setStorageSearchResult(await expectOk<KeySearchResult>(response, "Storage search failed"));
            } catch (error) {
                console.error("Storage search failed:", error);
                show_event("error", "Storage search failed");
            }
        });
    };

    // ── Orphan scan / purge ─────────────────────────────────────────────────
    const orphan_form = useFormState({ bucket: "", prefix: "" });
    const [orphan_report, setOrphanReport] = useState<OrphansResponse | null>(null);
    const [purge_result, setPurgeResult] = useState<PurgeResult | null>(null);
    const scanning = usePending();
    const purging = usePending();

    const scanStorageOrphans = () =>
        scanning.run(async () => {
            setPurgeResult(null);
            try {
                const params = new URLSearchParams();
                if (orphan_form.values.bucket.trim()) params.set("bucket", orphan_form.values.bucket.trim());
                if (orphan_form.values.prefix.trim()) params.set("prefix", orphan_form.values.prefix.trim());
                const query = params.toString() ? `?${params.toString()}` : "";
                const response = await authenticatedFetch(`${AdminBackendApiEndpoints.STORAGE_ORPHANS}${query}`, {});
                setOrphanReport(await expectOk<OrphansResponse>(response, "Orphan scan failed"));
            } catch (error) {
                console.error("Orphan scan failed:", error);
                show_event("error", "Orphan scan failed");
            }
        });

    const purgeStorageOrphans = (t_dryRun: boolean) => {
        if (!orphan_report) return;
        // Send exactly the keys shown in the report; an empty prefix is refused server-side.
        const keys = orphan_report.garage_only.map((t_k) => t_k.key);
        if (keys.length === 0) {
            show_event("info", "No garage-only keys to purge.");
            return;
        }
        return purging.run(async () => {
            try {
                const response = await authenticatedFetch(AdminBackendApiEndpoints.STORAGE_PURGE_ORPHANS, {
                    method: "POST",
                    ...jsonBody<PurgeOrphansRequest>({
                        bucket: orphan_report.bucket,
                        keys,
                        limit: keys.length,
                        dry_run: t_dryRun,
                    }),
                });
                const payload = await expectOk<PurgeResult>(response, "Purge failed");
                setPurgeResult(payload);
                if (!t_dryRun) {
                    const deleted = payload.deleted?.length ?? 0;
                    const failed = payload.errors?.length ?? 0;
                    const skipped = payload.skipped?.length ?? 0;
                    show_event(failed > 0 ? "error" : "success", `Purged ${deleted} key(s), ${skipped} skipped, ${failed} failed`);
                    void scanStorageOrphans();
                }
            } catch (error) {
                console.error("Purge failed:", error);
                show_event("error", errorMessage(error, "Orphan purge failed"));
            }
        });
    };

    return {
        storageBuckets: census.data,
        loadingStorageOverview: census.loading,
        fetchStorageOverview: census.reload,

        storageSearchInput: search_form.values.hash,
        setStorageSearchInput: (t_hash: string) => search_form.setField("hash", t_hash),
        storageSearchResult: storage_search_result,
        searchingStorage: searching.pending,
        searchStorageByHash,

        orphanBucket: orphan_form.values.bucket,
        setOrphanBucket: (t_bucket: string) => orphan_form.setField("bucket", t_bucket),
        orphanPrefix: orphan_form.values.prefix,
        setOrphanPrefix: (t_prefix: string) => orphan_form.setField("prefix", t_prefix),
        orphanReport: orphan_report,
        purgeResult: purge_result,
        scanningOrphans: scanning.pending,
        purgingOrphans: purging.pending,
        scanStorageOrphans,
        purgeStorageOrphans,
    };
}
