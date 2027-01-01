import { useCallback, useEffect, useRef, useState } from "react";
import { fetchIndexingQueue, type IndexingJob } from "@/backend/api/indexing";

export function useIndexingQueue(t_status = "all", t_domain = "") {
    const [jobs, setJobs] = useState<IndexingJob[]>([]);
    const [error, setError] = useState<string | null>(null);
    const [loading, setLoading] = useState(true);
    const timer = useRef<number | undefined>(undefined);
    const load = useCallback(async () => {
        if (document.hidden) return;
        const result = await fetchIndexingQueue({ status: t_status, domain: t_domain });
        if (result.error || !result.data || !Array.isArray(result.data.jobs)) {
            setError(result.error ?? "Invalid indexing queue response");
            return;
        }
        setError(null);
        setJobs(result.data.jobs);
    }, [t_status, t_domain]);
    useEffect(() => {
        let active = true;
        let es: EventSource | null = null;

        const schedulePoll = () => {
            if (!active) return;
            timer.current = window.setTimeout(async () => {
                if (!active) return;
                await load();
                schedulePoll();
            }, 3000);
        };

        void load().finally(() => {
            if (active) setLoading(false);
        });

        try {
            es = new EventSource("/api/v1/admin/indexing/events", { withCredentials: true });
            es.addEventListener("refresh", () => {
                if (active) void load();
            });
            es.onerror = () => {
                // Non-admin users or proxies blocking SSE fall back to 3s polling.
                es?.close();
                es = null;
                if (!timer.current) schedulePoll();
            };
        } catch {
            schedulePoll();
        }

        const onVisibility = () => {
            if (!document.hidden) void load();
        };
        document.addEventListener("visibilitychange", onVisibility);
        return () => {
            active = false;
            es?.close();
            if (timer.current) window.clearTimeout(timer.current);
            document.removeEventListener("visibilitychange", onVisibility);
        };
    }, [load]);
    return { jobs, error, loading, reload: load };
}
