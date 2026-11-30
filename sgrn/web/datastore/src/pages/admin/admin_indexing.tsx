import { useState, useCallback, useEffect } from "react";
import { Loader2, RefreshCw, Trash2 } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { AdminBackendApiEndpoints } from "@/backend/endpoints";
import { clearIndexingQueue, fetchIndexingQueue, type IndexingJob } from "@/backend/api/indexing";

interface IndexingQueueState {
    jobs: IndexingJob[];
    statusFilter: string;
    nextCursor: number;
    loading: boolean;
    loadingMore: boolean;
    error: string | null;
    clearing: boolean;
    armingClear: boolean;
}

const INITIAL_INDEXING_QUEUE: IndexingQueueState = {
    jobs: [],
    statusFilter: "all",
    nextCursor: 0,
    loading: false,
    loadingMore: false,
    error: null,
    clearing: false,
    armingClear: false,
};

export function IndexingQueuePanel() {
    const { showEvent } = useEvent();
    const [indexingQueue, setIndexingQueue] = useState<IndexingQueueState>(INITIAL_INDEXING_QUEUE);
    const patchIndexingQueue = useCallback(
        (t_patch: Partial<IndexingQueueState>) => setIndexingQueue((prev) => ({ ...prev, ...t_patch })),
        [],
    );

    const refreshIndexingJobs = useCallback(async () => {
        patchIndexingQueue({ loading: true, error: null });
        const result = await fetchIndexingQueue({ status: indexingQueue.statusFilter, limit: 50 });
        if (result.data) {
            patchIndexingQueue({
                jobs: result.data.jobs,
                nextCursor: result.data.next_cursor ?? 0,
                loading: false,
            });
        } else {
            patchIndexingQueue({ error: result.error ?? null, loading: false });
        }
    }, [indexingQueue.statusFilter, patchIndexingQueue]);

    const loadMoreJobs = useCallback(async () => {
        if (!indexingQueue.nextCursor || indexingQueue.loadingMore) return;
        patchIndexingQueue({ loadingMore: true });
        const result = await fetchIndexingQueue({
            status: indexingQueue.statusFilter,
            limit: 50,
            cursor: indexingQueue.nextCursor,
        });
        if (result.data) {
            setIndexingQueue((prev) => ({
                ...prev,
                jobs: [...prev.jobs, ...result.data!.jobs],
                nextCursor: result.data!.next_cursor ?? 0,
                loadingMore: false,
            }));
        } else {
            patchIndexingQueue({ error: result.error ?? null, loadingMore: false });
        }
    }, [indexingQueue.nextCursor, indexingQueue.loadingMore, indexingQueue.statusFilter, patchIndexingQueue]);

    useEffect(() => {
        let active = true;
        const refresh = () => {
            if (!active) return;
            void refreshIndexingJobs();
        };
        refresh();
        const events = new EventSource(AdminBackendApiEndpoints.INDEXING_EVENTS, { withCredentials: true });
        events.addEventListener("indexing", refresh);
        return () => {
            active = false;
            events.close();
        };
    }, [refreshIndexingJobs]);

    return (
        <div className="roster-container">
            <div className="roster-toolbar flex items-center justify-between gap-2 flex-wrap">
                <div className="flex items-center gap-2">
                    <select
                        className="input-desktop"
                        value={indexingQueue.statusFilter}
                        onChange={(e) => patchIndexingQueue({ statusFilter: e.target.value })}
                        aria-label="Filter jobs by status"
                    >
                        <option value="all">All statuses</option>
                        <option value="pending">Pending</option>
                        <option value="running">Running</option>
                        <option value="completed">Completed</option>
                        <option value="failed">Failed</option>
                    </select>
                    <span className="text-xs text-muted-foreground">
                        {indexingQueue.jobs.length} job{indexingQueue.jobs.length === 1 ? "" : "s"}
                    </span>
                </div>
                <div className="flex items-center gap-2">
                    <button
                        type="button"
                        className={`btn-desktop ${indexingQueue.armingClear ? "btn-desktop-primary btn-desktop--danger" : ""}`}
                        onClick={async () => {
                            if (!indexingQueue.armingClear) {
                                patchIndexingQueue({ armingClear: true });
                                return;
                            }
                            patchIndexingQueue({ armingClear: false, clearing: true });
                            try {
                                const targetStatus =
                                    indexingQueue.statusFilter === "completed" || indexingQueue.statusFilter === "failed"
                                        ? indexingQueue.statusFilter
                                        : "all";
                                const res = await clearIndexingQueue({
                                    status: targetStatus,
                                    include_pending: targetStatus === "all",
                                });
                                if (res.error || !res.data) {
                                    showEvent("error", res.error || "Failed to empty indexing queue");
                                } else {
                                    showEvent("success", `Cleared ${res.data.deleted_count} indexing task(s)`);
                                    await refreshIndexingJobs();
                                }
                            } finally {
                                patchIndexingQueue({ clearing: false });
                            }
                        }}
                        onBlur={() => patchIndexingQueue({ armingClear: false })}
                        disabled={indexingQueue.clearing || indexingQueue.jobs.every((j) => j.status === "running")}
                        title="Delete non-running tasks from indexing.jobs"
                    >
                        <Trash2 size={14} />
                        <span>{indexingQueue.armingClear ? "Confirm Empty" : "Empty Queue"}</span>
                    </button>
                    <button
                        type="button"
                        className="btn-secondary-desktop flex items-center gap-1"
                        onClick={() => void refreshIndexingJobs()}
                        disabled={indexingQueue.loading}
                    >
                        {indexingQueue.loading ? <Loader2 size={14} className="animate-spin" /> : <RefreshCw size={14} />}
                        <span>Refresh</span>
                    </button>
                </div>
            </div>
            {indexingQueue.error && <div className="p-3 text-sm text-destructive">{indexingQueue.error}</div>}
            <div className="panel overflow-x-auto">
                <table className="datagrid-industrial w-full">
                    <thead>
                        <tr>
                            <th>ID</th>
                            <th>File</th>
                            <th>Domain</th>
                            <th>Status</th>
                            <th>Attempts</th>
                            <th>Created</th>
                            <th>Completed</th>
                            <th>Error</th>
                        </tr>
                    </thead>
                    <tbody>
                        {indexingQueue.jobs.length === 0 ? (
                            <tr>
                                <td colSpan={8} className="text-center text-muted-foreground">
                                    {indexingQueue.loading ? "Loading jobs..." : "No indexing jobs found."}
                                </td>
                            </tr>
                        ) : (
                            indexingQueue.jobs.map((j) => (
                                <tr key={j.id}>
                                    <td>{j.id}</td>
                                    <td>{j.full_path ? `${j.full_path} (#${j.file_id})` : `#${j.file_id}`}</td>
                                    <td>{j.domain || "-"}</td>
                                    <td>{j.status}</td>
                                    <td>{j.attempts}</td>
                                    <td>{j.created_at || "-"}</td>
                                    <td>{j.completed_at || "-"}</td>
                                    <td>{j.last_error || "-"}</td>
                                </tr>
                            ))
                        )}
                    </tbody>
                </table>
            </div>
            {indexingQueue.nextCursor > 0 && (
                <div className="p-3 flex justify-center">
                    <button type="button" className="btn-desktop" onClick={() => void loadMoreJobs()} disabled={indexingQueue.loadingMore}>
                        {indexingQueue.loadingMore ? <Loader2 size={14} className="animate-spin" /> : null}
                        <span>{indexingQueue.loadingMore ? "Loading..." : "Load More"}</span>
                    </button>
                </div>
            )}
        </div>
    );
}
