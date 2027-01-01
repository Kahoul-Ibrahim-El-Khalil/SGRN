import { useState, useCallback } from "react";
import { Play, Terminal, Loader2 } from "lucide-react";
import { useEvent } from "@/contexts/EventContext";
import { authenticatedFetch, readBody } from "@/backend/api/fetcher";

interface QueryBuilderState {
    table: string;
    params: string;
    result: unknown;
    loading: boolean;
}

const INITIAL_QUERY_BUILDER: QueryBuilderState = {
    table: "automated-services",
    params: "",
    result: null,
    loading: false,
};

export function QueryBuilderPanel() {
    const { showEvent: show_event } = useEvent();
    const [query_builder, setQueryBuilder] = useState<QueryBuilderState>(INITIAL_QUERY_BUILDER);
    const patchQueryBuilder = useCallback(
        (t_patch: Partial<QueryBuilderState>) => setQueryBuilder((t_prev) => ({ ...t_prev, ...t_patch })),
        [],
    );

    const executeQuery = async () => {
        patchQueryBuilder({ loading: true, result: null });
        try {
            // In-process CRUD routes (generated at compile time) plus the
            // hand-written read endpoints. Same `column=op.value` grammar
            // everywhere; `organisations` is served by the query API and
            // `files` by the storage metadata endpoint.
            const endpoint =
                query_builder.table === "organisations"
                    ? `/api/v1/query/organisations`
                    : query_builder.table === "files"
                      ? `/api/v1/storage/files/metadata`
                      : `/api/v1/${query_builder.table}`;
            const raw_params = query_builder.params;
            const url = raw_params ? `${endpoint}?${raw_params.startsWith("?") ? raw_params.slice(1) : raw_params}` : endpoint;

            const response = await authenticatedFetch(url);
            const data = await readBody<{ message?: string }>(response);
            patchQueryBuilder({ result: data });
            if (!response.ok) {
                show_event("error", `Query failed: ${data.message || response.statusText}`);
            } else {
                show_event("success", "Query executed successfully");
            }
        } catch (error) {
            console.error("Query failed:", error);
            show_event("error", "Failed to execute query.");
        } finally {
            patchQueryBuilder({ loading: false });
        }
    };

    const copyToClipboard = (t_text: string) => {
        navigator.clipboard.writeText(t_text);
        show_event("success", "Copied to clipboard");
    };

    return (
        <div className="query-builder">
            <div className="query-controls">
                <div className="query-controls-row">
                    <select
                        className="input-desktop w-64"
                        value={query_builder.table}
                        onChange={(t_e) => patchQueryBuilder({ table: t_e.target.value })}
                    >
                        <option value="automated-services">AUTOMATED SERVICES</option>
                        <option value="users">USER ROSTER</option>
                        <option value="organisations">ORGANISATIONS</option>
                        <option value="domains">DOMAINS</option>
                        <option value="user-domain-permissions">DOMAIN PERMISSIONS</option>
                        <option value="files">STORAGE FILES</option>
                    </select>
                    <input
                        className="input-desktop flex-1"
                        placeholder="DATA FILTER (e.g. id=eq.1)"
                        value={query_builder.params}
                        onChange={(t_e) => patchQueryBuilder({ params: t_e.target.value })}
                    />
                    <button className="btn-desktop-primary w-12" onClick={executeQuery} disabled={query_builder.loading}>
                        {query_builder.loading ? <Loader2 className="animate-spin" size={18} /> : <Play size={18} />}
                    </button>
                </div>
            </div>

            <div className="json-explorer">
                <div className="explorer-header">
                    <div className="explorer-header-left">
                        <Terminal size={14} className="admin-cell-primary" />
                        <span className="explorer-label">DATA PLANE SNAPSHOT</span>
                    </div>
                    {query_builder.result != null && (
                        <button
                            className="btn-desktop h-7 px-3"
                            onClick={() => copyToClipboard(JSON.stringify(query_builder.result, null, 2))}
                        >
                            EXPORT JSON
                        </button>
                    )}
                </div>
                <div className="explorer-body">
                    {query_builder.result ? (
                        <pre>{JSON.stringify(query_builder.result, null, 2)}</pre>
                    ) : (
                        <div className="empty-state">Execute a query to inspect industrial data planes.</div>
                    )}
                </div>
            </div>

            <div className="query-help">
                <strong>Syntax:</strong> column=op.value, op in eq,neq,gt,gte,lt,lte,like,in | order=created_at.desc | limit=10 | offset=0
            </div>
        </div>
    );
}
