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
    const { showEvent: show_event } = useEvent();
    const [indexing_queue, setIndexingQueue] = useState<IndexingQueueState>(INITIAL_INDEXING_QUEUE);
    const patchIndexingQueue = useCallback(
        (t_patch: Partial<IndexingQueueState>) => setIndexingQueue((t_prev) => ({ ...t_prev, ...t_patch })),
        [],
    );

    const refreshIndexingJobs = useCallback(async () => {
        patchIndexingQueue({ loading: true, error: null });
        const result = await fetchIndexingQueue({ status: indexing_queue.statusFilter, limit: 50 });
        if (result.data) {
            patchIndexingQueue({
                jobs: result.data.jobs,
                nextCursor: result.data.next_cursor ?? 0,
                loading: false,
            });
        } else {
            patchIndexingQueue({ error: result.error ?? null, loading: false });
        }
    }, [indexing_queue.statusFilter, patchIndexingQueue]);

    const loadMoreJobs = useCallback(async () => {
        if (!indexing_queue.nextCursor || indexing_queue.loadingMore) return;
        patchIndexingQueue({ loadingMore: true });
        const result = await fetchIndexingQueue({
            status: indexing_queue.statusFilter,
            limit: 50,
            cursor: indexing_queue.nextCursor,
        });
        if (result.data) {
            setIndexingQueue((t_prev) => ({
                ...t_prev,
                jobs: [...t_prev.jobs, ...result.data!.jobs],
                nextCursor: result.data!.next_cursor ?? 0,
                loadingMore: false,
            }));
        } else {
            patchIndexingQueue({ error: result.error ?? null, loadingMore: false });
        }
    }, [indexing_queue.nextCursor, indexing_queue.loadingMore, indexing_queue.statusFilter, patchIndexingQueue]);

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
                        value={indexing_queue.statusFilter}
                        onChange={(t_e) => patchIndexingQueue({ statusFilter: t_e.target.value })}
                        aria-label="Filter jobs by status"
                    >
                        <option value="all">All statuses</option>
                        <option value="pending">Pending</option>
                        <option value="running">Running</option>
                        <option value="completed">Completed</option>
                        <option value="failed">Failed</option>
                    </select>
                    <span className="text-xs text-muted-foreground">
                        {indexing_queue.jobs.length} job{indexing_queue.jobs.length === 1 ? "" : "s"}
                    </span>
                </div>
                <div className="flex items-center gap-2">
                    <button
                        type="button"
                        className={`btn-desktop ${indexing_queue.armingClear ? "btn-desktop-primary btn-desktop--danger" : ""}`}
                        onClick={async () => {
                            if (!indexing_queue.armingClear) {
                                patchIndexingQueue({ armingClear: true });
                                return;
                            }
                            patchIndexingQueue({ armingClear: false, clearing: true });
                            try {
                                const target_status =
                                    indexing_queue.statusFilter === "completed" || indexing_queue.statusFilter === "failed"
                                        ? indexing_queue.statusFilter
                                        : "all";
                                const res = await clearIndexingQueue({
                                    status: target_status,
                                    include_pending: target_status === "all",
                                });
                                if (res.error || !res.data) {
                                    show_event("error", res.error || "Failed to empty indexing queue");
                                } else {
                                    show_event("success", `Cleared ${res.data.deleted_count} indexing task(s)`);
                                    await refreshIndexingJobs();
                                }
                            } finally {
                                patchIndexingQueue({ clearing: false });
                            }
                        }}
                        onBlur={() => patchIndexingQueue({ armingClear: false })}
                        disabled={indexing_queue.clearing || indexing_queue.jobs.every((t_j) => t_j.status === "running")}
                        title="Delete non-running tasks from indexing.jobs"
                    >
                        <Trash2 size={14} />
                        <span>{indexing_queue.armingClear ? "Confirm Empty" : "Empty Queue"}</span>
                    </button>
                    <button
                        type="button"
                        className="btn-secondary-desktop flex items-center gap-1"
                        onClick={() => void refreshIndexingJobs()}
                        disabled={indexing_queue.loading}
                    >
                        {indexing_queue.loading ? <Loader2 size={14} className="animate-spin" /> : <RefreshCw size={14} />}
                        <span>Refresh</span>
                    </button>
                </div>
            </div>
            {indexing_queue.error && <div className="p-3 text-sm text-destructive">{indexing_queue.error}</div>}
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
                        {indexing_queue.jobs.length === 0 ? (
                            <tr>
                                <td colSpan={8} className="text-center text-muted-foreground">
                                    {indexing_queue.loading ? "Loading jobs..." : "No indexing jobs found."}
                                </td>
                            </tr>
                        ) : (
                            indexing_queue.jobs.map((t_j) => (
                                <tr key={t_j.id}>
                                    <td>{t_j.id}</td>
                                    <td>{t_j.full_path ? `${t_j.full_path} (#${t_j.file_id})` : `#${t_j.file_id}`}</td>
                                    <td>{t_j.domain || "-"}</td>
                                    <td>{t_j.status}</td>
                                    <td>{t_j.attempts}</td>
                                    <td>{t_j.created_at || "-"}</td>
                                    <td>{t_j.completed_at || "-"}</td>
                                    <td>{t_j.last_error || "-"}</td>
                                </tr>
                            ))
                        )}
                    </tbody>
                </table>
            </div>
            {indexing_queue.nextCursor > 0 && (
                <div className="p-3 flex justify-center">
                    <button type="button" className="btn-desktop" onClick={() => void loadMoreJobs()} disabled={indexing_queue.loadingMore}>
                        {indexing_queue.loadingMore ? <Loader2 size={14} className="animate-spin" /> : null}
                        <span>{indexing_queue.loadingMore ? "Loading..." : "Load More"}</span>
                    </button>
                </div>
            )}
        </div>
    );
}
