import { useCallback, useMemo, useState } from "react";
import { Loader2, ListTodo, RefreshCw, Trash2 } from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { useEvent } from "@/contexts/EventContext";
import { clearIndexingQueue } from "@/backend/api/indexing";
import { useIndexingQueue } from "./hooks/useIndexingQueue";

function statusClass(t_status: string): string {
    if (t_status === "completed") return "text-emerald-600";
    if (t_status === "failed") return "text-red-600";
    if (t_status === "running") return "text-amber-600";
    return "text-muted-foreground";
}

export default function IndexingPage() {
    const { showEvent: show_event } = useEvent();
    const [status_filter, setStatusFilter] = useState("all");
    const [clearing, setClearing] = useState(false);
    const [arming_clear, setArmingClear] = useState(false);
    const { jobs, loading, error, reload } = useIndexingQueue(status_filter);

    const visible_jobs = useMemo(
        () => (status_filter === "all" ? jobs : jobs.filter((t_job) => t_job.status === status_filter)),
        [jobs, status_filter],
    );
    const queued = jobs.filter((t_job) => t_job.status === "pending" || t_job.status === "running").length;
    const failed = jobs.filter((t_job) => t_job.status === "failed").length;
    const clearable = jobs.filter((t_job) => t_job.status !== "running").length;

    const handleClearQueue = useCallback(async () => {
        if (!arming_clear) {
            setArmingClear(true);
            return;
        }
        setArmingClear(false);
        setClearing(true);
        try {
            const target_status = status_filter === "completed" || status_filter === "failed" ? status_filter : "all";
            const res = await clearIndexingQueue({ status: target_status, include_pending: target_status === "all" });
            if (res.error || !res.data) {
                show_event("error", res.error || "Failed to empty indexing queue");
                return;
            }
            show_event("success", `Cleared ${res.data.deleted_count} indexing task(s)`);
            await reload();
        } finally {
            setClearing(false);
        }
    }, [arming_clear, status_filter, reload, show_event]);

    return (
        <PageLayout title="INDEXING">
            <div className="p-6 max-w-6xl mx-auto space-y-6">
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between flex-wrap gap-3">
                        <span className="flex items-center gap-2">
                            <ListTodo size={16} /> INDEXING TASK QUEUE
                        </span>
                        <div className="flex items-center gap-2">
                            <button
                                type="button"
                                className={`btn-desktop ${arming_clear ? "btn-desktop-primary btn-desktop--danger" : ""}`}
                                onClick={() => void handleClearQueue()}
                                onBlur={() => setArmingClear(false)}
                                disabled={clearing || clearable === 0}
                                title="Delete non-running tasks from indexing.jobs"
                            >
                                {clearing ? <Loader2 size={14} /> : <Trash2 size={14} />}
                                <span>{arming_clear ? "CONFIRM EMPTY" : "EMPTY QUEUE"}</span>
                            </button>
                            <button
                                type="button"
                                className="btn-desktop"
                                onClick={() => void reload()}
                                disabled={loading}
                                title="Refresh indexing queue"
                            >
                                <RefreshCw size={14} />
                                <span>REFRESH</span>
                            </button>
                        </div>
                    </div>
                    <div className="grid grid-cols-1 sm:grid-cols-3 gap-3 mt-4 text-xs font-mono">
                        <div className="p-3 rounded border border-border bg-muted/30">
                            TOTAL <strong>{jobs.length}</strong>
                        </div>
                        <div className="p-3 rounded border border-border bg-muted/30">
                            QUEUED/RUNNING <strong>{queued}</strong>
                        </div>
                        <div className="p-3 rounded border border-border bg-muted/30">
                            FAILED <strong>{failed}</strong>
                        </div>
                    </div>
                    <div className="flex items-center gap-2 mt-4">
                        <label htmlFor="indexing-status-filter" className="text-xs font-mono text-muted-foreground">
                            STATUS
                        </label>
                        <select
                            id="indexing-status-filter"
                            className="input-desktop h-8 w-40"
                            value={status_filter}
                            onChange={(t_event) => setStatusFilter(t_event.target.value)}
                        >
                            <option value="all">All tasks</option>
                            <option value="pending">Pending</option>
                            <option value="running">Running</option>
                            <option value="completed">Completed</option>
                            <option value="failed">Failed</option>
                        </select>
                    </div>
                </div>

                <div className="roster-card overflow-x-auto">
                    {error ? (
                        <div className="py-12 text-center text-sm text-red-600">{error}</div>
                    ) : loading ? (
                        <div className="py-12 flex justify-center">
                            <Loader2 className="animate-spin" />
                        </div>
                    ) : visible_jobs.length === 0 ? (
                        <div className="py-12 text-center text-sm text-muted-foreground font-mono">
                            No indexing tasks match this filter.
                        </div>
                    ) : (
                        <table className="w-full text-left text-xs font-mono">
                            <thead>
                                <tr className="border-b border-border text-muted-foreground">
                                    <th className="p-3">ID</th>
                                    <th className="p-3">PATH</th>
                                    <th className="p-3">DOMAIN</th>
                                    <th className="p-3">STATUS</th>
                                    <th className="p-3">ATTEMPTS</th>
                                    <th className="p-3">ERROR</th>
                                </tr>
                            </thead>
                            <tbody>
                                {visible_jobs.map((t_job) => (
                                    <tr key={t_job.id} className="border-b border-border/60 last:border-0">
                                        <td className="p-3">{t_job.id}</td>
                                        <td className="p-3">{t_job.file_id}</td>
                                        <td className="p-3">{t_job.job_type}</td>
                                        <td className={`p-3 uppercase font-semibold ${statusClass(t_job.status)}`}>{t_job.status}</td>
                                        <td className="p-3">{t_job.attempts}</td>
                                        <td className="p-3 max-w-md whitespace-pre-wrap break-words text-red-600">
                                            {t_job.last_error || "—"}
                                        </td>
                                    </tr>
                                ))}
                            </tbody>
                        </table>
                    )}
                </div>
            </div>
        </PageLayout>
    );
}
