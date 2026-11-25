import { useCallback, useEffect, useRef, useState } from "react";
import { fetchIndexingQueue, type IndexingJob } from "@/backend/api/indexing";

export function useIndexingQueue(status = "all", domain = "") {
    const [jobs, setJobs] = useState<IndexingJob[]>([]);
    const [error, setError] = useState<string | null>(null);
    const [loading, setLoading] = useState(true);
    const timer = useRef<number | undefined>(undefined);
    const load = useCallback(async () => {
        if (document.hidden) return;
        const result = await fetchIndexingQueue({ status, domain });
        if (result.error || !result.data || !Array.isArray(result.data.jobs)) {
            setError(result.error ?? "Invalid indexing queue response");
            return;
        }
        setError(null);
        setJobs(result.data.jobs);
    }, [status, domain]);
    useEffect(() => {
        let active = true;
        const tick = async () => {
            if (active) {
                await load();
                setLoading(false);
                timer.current = window.setTimeout(tick, 3000);
            }
        };
        void tick();
        const onVisibility = () => {
            if (!document.hidden) void load();
        };
        document.addEventListener("visibilitychange", onVisibility);
        return () => {
            active = false;
            if (timer.current) window.clearTimeout(timer.current);
            document.removeEventListener("visibilitychange", onVisibility);
        };
    }, [load]);
    return { jobs, error, loading, reload: load };
}
