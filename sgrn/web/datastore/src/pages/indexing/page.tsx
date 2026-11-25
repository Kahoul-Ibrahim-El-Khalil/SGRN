import { useMemo, useState } from "react";
import { Loader2, ListTodo, RefreshCw } from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { useIndexingQueue } from "./hooks/useIndexingQueue";

function statusClass(status: string): string {
    if (status === "completed") return "text-emerald-600";
    if (status === "failed") return "text-red-600";
    if (status === "running") return "text-amber-600";
    return "text-muted-foreground";
}

export default function IndexingPage() {
    const [statusFilter, setStatusFilter] = useState("all");
    const { jobs, loading, error, reload } = useIndexingQueue(statusFilter);

    const visibleJobs = useMemo(
        () => (statusFilter === "all" ? jobs : jobs.filter((job) => job.status === statusFilter)),
        [jobs, statusFilter],
    );
    const queued = jobs.filter((job) => job.status === "pending" || job.status === "running").length;
    const failed = jobs.filter((job) => job.status === "failed").length;

    return (
        <PageLayout title="INDEXING">
            <div className="p-6 max-w-6xl mx-auto space-y-6">
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between flex-wrap gap-3">
                        <span className="flex items-center gap-2">
                            <ListTodo size={16} /> INDEXING TASK QUEUE
                        </span>
                        <button
                            type="button"
                            className="btn-desktop h-7 px-2.5 flex items-center gap-1.5"
                            onClick={() => void reload()}
                            disabled={loading}
                            title="Refresh indexing queue"
                        >
                            {loading ? <Loader2 className="animate-spin" size={14} /> : <RefreshCw size={14} />}
                            REFRESH
                        </button>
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
                            value={statusFilter}
                            onChange={(event) => setStatusFilter(event.target.value)}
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
                    ) : visibleJobs.length === 0 ? (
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
                                {visibleJobs.map((job) => (
                                    <tr key={job.id} className="border-b border-border/60 last:border-0">
                                        <td className="p-3">{job.id}</td>
                                        <td className="p-3">{job.file_id}</td>
                                        <td className="p-3">{job.job_type}</td>
                                        <td className={`p-3 uppercase font-semibold ${statusClass(job.status)}`}>{job.status}</td>
                                        <td className="p-3">{job.attempts}</td>
                                        <td className="p-3 max-w-md whitespace-pre-wrap break-words text-red-600">
                                            {job.last_error || "—"}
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
