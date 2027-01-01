import { useCallback, useEffect, useReducer, useRef } from "react";
import {
    Check,
    Copy,
    DatabaseZap,
    Download,
    FileText,
    Filter,
    Loader2,
    Package,
    RefreshCw,
    Search as SearchIcon,
    Sparkles,
    X,
} from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { useEvent } from "@/contexts/EventContext";
import { useAuth } from "@/contexts/AuthContext";
import {
    bootstrapIndexing,
    fetchIndexedDocument,
    fetchIndexingStatus,
    indexFile,
    indexPending,
    searchDocuments,
    searchHybridDocuments,
    searchSemanticDocuments,
    fetchSemanticChunk,
    type SearchHit,
} from "@/backend/api/indexing";
import {
    BUNDLE_MAX_HITS,
    collectAllHits,
    downloadExtractedText,
    downloadOriginal,
    downloadResultsBundle,
    type BundleQuery,
} from "@/pages/search/exportBundle";
import { createInitialSearchState, searchReducer, type SearchFilters } from "./searchState";
import { authenticatedFetch, readBody } from "@/backend/api/fetcher";

function formatBytes(t_bytes: number): string {
    if (!Number.isFinite(t_bytes) || t_bytes <= 0) return "0 B";
    const units = ["B", "KB", "MB", "GB"];
    let val = t_bytes;
    let idx = 0;
    while (val >= 1024 && idx < units.length - 1) {
        val /= 1024;
        idx++;
    }
    return `${val >= 10 || idx === 0 ? val.toFixed(0) : val.toFixed(1)} ${units[idx]}`;
}

function splitPath(t_fullPath: string): { dir: string; name: string } {
    const slash = t_fullPath.lastIndexOf("/");
    if (slash < 0) return { dir: "", name: t_fullPath };
    return {
        dir: t_fullPath.slice(0, slash + 1),
        name: t_fullPath.slice(slash + 1),
    };
}

export default function SearchPage() {
    const { showEvent: show_event } = useEvent();
    const { user } = useAuth();
    const adminLevel = user?.is_platform_admin ? 3 : (user?.admin_level ?? 0);
    const legacy_admin = user?.role === "admin" || (typeof user?.role === "object" && user.role?.name === "admin");
    const can_index = legacy_admin || adminLevel >= 2 || (user?.can_read_personal === true && user?.can_write_personal === true);
    const can_choose_organisation = adminLevel >= 3;
    const search_request = useRef(0);

    const [state, dispatch] = useReducer(searchReducer, undefined, createInitialSearchState);
    const { filters, showFilters: show_filters, results, indexing, preview, exportState: export_state } = state;
    const { searching, hits, totalHits, hasSearched: has_searched } = results;
    const { counts, semanticAvailable: semantic_available, busyIndex: busy_index, indexingFile: indexing_file } = indexing;
    const { activeDoc: active_doc, activeChunk: active_chunk, loadingDoc: loading_doc, copiedDoc: copied_doc } = preview;
    const { selected, bundleOptions: bundle_options, progress: export_progress, busyDownload: busy_download } = export_state;
    const patchFilters = useCallback((t_patch: Partial<SearchFilters>) => dispatch({ type: "filters/patch", patch: t_patch }), []);
    const export_abort = useRef<AbortController | null>(null);

    const has_active_filters = Boolean(
        filters.organisation.trim() || filters.domain.trim() || filters.pathPrefix.trim() || filters.extension.trim(),
    );

    useEffect(() => {
        if (!active_doc && !active_chunk) return;
        const onKeyDown = (t_e: KeyboardEvent) => {
            if (t_e.key === "Escape") {
                dispatch({ type: "preview/close" });
            }
        };
        window.addEventListener("keydown", onKeyDown);
        return () => window.removeEventListener("keydown", onKeyDown);
    }, [active_chunk, active_doc]);

    const loadStatus = useCallback(async () => {
        const res = await fetchIndexingStatus();
        if (res.data) {
            dispatch({ type: "indexing/counts", counts: res.data.counts });
        }
    }, []);

    useEffect(() => {
        void loadStatus();
    }, [loadStatus]);

    useEffect(() => {
        let active = true;
        const checkCapabilities = async () => {
            try {
                const response = await authenticatedFetch("/sgrn/api/v1/capabilities");
                const body = await readBody<{ semantic?: { enabled?: boolean } }>(response);
                const enabled = response.ok && body.semantic?.enabled === true;
                if (!active) return;
                dispatch({ type: "indexing/semanticAvailable", enabled });
            } catch {
                if (active) {
                    dispatch({ type: "indexing/semanticAvailable", enabled: false });
                }
            }
        };
        void checkCapabilities();
        const interval = window.setInterval(() => void checkCapabilities(), 15000);
        return () => {
            active = false;
            window.clearInterval(interval);
        };
    }, []);

    const handleSearch = useCallback(
        async (t_e?: React.FormEvent, t_requested_offset = filters.offset) => {
            if (t_e) t_e.preventDefault();
            const q = filters.query.trim();
            if (!q) {
                show_event("warning", "Enter a search query first.");
                return;
            }
            if (!semantic_available && (filters.mode === "semantic" || filters.mode === "hybrid")) {
                show_event("warning", "Semantic search is unavailable while the semantic service is stopped.");
                patchFilters({ mode: "fts", offset: 0 });
                return;
            }
            dispatch({ type: "search/start", clearSelection: t_requested_offset === 0 });
            const request_id = ++search_request.current;
            try {
                const search_params = {
                    query: q,
                    organisation: can_choose_organisation ? filters.organisation.trim() || undefined : undefined,
                    domain: filters.domain.trim() || undefined,
                    path_prefix: filters.pathPrefix.trim() || undefined,
                    extension: filters.extension.trim() || undefined,
                    limit: 30,
                    offset: t_requested_offset,
                };
                const res =
                    filters.mode === "semantic"
                        ? await searchSemanticDocuments(search_params)
                        : filters.mode === "hybrid"
                          ? await searchHybridDocuments(search_params)
                          : await searchDocuments({ ...search_params, mode: filters.mode });
                if (res.error || !res.data) {
                    if (request_id === search_request.current) {
                        show_event("error", res.error || "Search failed");
                    }
                    return;
                }
                if (request_id === search_request.current) {
                    dispatch({ type: "search/success", hits: res.data.hits, totalHits: res.data.total_hits });
                }
            } finally {
                if (request_id === search_request.current) {
                    dispatch({ type: "search/finish" });
                }
            }
        },
        [filters, can_choose_organisation, patchFilters, semantic_available, show_event],
    );

    const handleBootstrapAndIndex = useCallback(async () => {
        dispatch({ type: "indexing/busy", busy: true });
        try {
            const boot = await bootstrapIndexing({
                organisation: can_choose_organisation ? filters.organisation.trim() || undefined : undefined,
                domain: filters.domain.trim() || undefined,
                path_prefix: filters.pathPrefix.trim() || undefined,
            });
            if (boot.error) {
                show_event("error", boot.error);
                return;
            }
            const idx = await indexPending(25);
            if (idx.error || !idx.data) {
                show_event("error", idx.error || "Indexing failed");
                return;
            }
            show_event(
                "success",
                `Lexically indexed ${idx.data.succeeded}/${idx.data.processed} files${semantic_available ? "; semantic indexing continues in the background" : ""}`,
            );
            await loadStatus();
        } finally {
            dispatch({ type: "indexing/busy", busy: false });
        }
    }, [filters.organisation, filters.domain, filters.pathPrefix, can_choose_organisation, semantic_available, loadStatus, show_event]);

    const handleIndexFile = useCallback(
        async (t_file_id: number) => {
            dispatch({ type: "indexing/file", fileId: t_file_id });
            try {
                const res = await indexFile(t_file_id, true);
                if (res.error || !res.data) {
                    show_event("error", res.error || "Failed to index file");
                    return;
                }
                show_event(
                    "success",
                    `${res.data.full_path}: lexical index ready; ${res.data.semantic_status === "indexed" ? "semantic index ready" : "semantic index pending"}`,
                );
                await loadStatus();
            } finally {
                dispatch({ type: "indexing/file", fileId: null });
            }
        },
        [loadStatus, show_event],
    );

    const handleOpenDocument = useCallback(
        async (t_hit: SearchHit) => {
            dispatch({ type: "preview/loading", loading: true });
            try {
                if (filters.mode === "semantic" && t_hit.chunk_id) {
                    const chunk = await fetchSemanticChunk(t_hit.chunk_id);
                    if (chunk.error || !chunk.data) {
                        show_event("error", chunk.error || "Failed to load semantic chunk");
                        return;
                    }
                    dispatch({ type: "preview/chunk", chunk: chunk.data });
                    return;
                }
                const res = await fetchIndexedDocument(t_hit.file_id);
                if (res.error || !res.data) {
                    show_event("error", res.error || "Failed to load extracted content");
                    return;
                }
                dispatch({ type: "preview/doc", doc: res.data });
            } finally {
                dispatch({ type: "preview/loading", loading: false });
            }
        },
        [filters.mode, show_event],
    );

    const handleCopyDoc = useCallback(async () => {
        if (!active_doc && !active_chunk) return;
        try {
            await navigator.clipboard.writeText(active_chunk?.content_text ?? active_doc?.content_text ?? "");
            dispatch({ type: "preview/copied", copied: true });
            setTimeout(() => dispatch({ type: "preview/copied", copied: false }), 1800);
        } catch {
            show_event("error", "Clipboard write failed");
        }
    }, [active_chunk, active_doc, show_event]);

    const page_all_selected = hits.length > 0 && hits.every((t_h) => selected.has(t_h.file_id));

    const toggleSelected = useCallback((t_hit: SearchHit) => {
        dispatch({ type: "export/toggleOne", hit: t_hit });
    }, []);

    const toggleSelectPage = useCallback(() => {
        dispatch({ type: "export/togglePage", hits });
    }, [hits]);

    const handleDownloadOne = useCallback(
        async (t_hit: SearchHit, t_kind: "original" | "text") => {
            dispatch({ type: "export/busyDownload", key: `${t_kind}:${t_hit.file_id}` });
            try {
                const res = t_kind === "original" ? await downloadOriginal(t_hit) : await downloadExtractedText(t_hit);
                if (!res.ok) show_event("error", res.error);
            } finally {
                dispatch({ type: "export/busyDownload", key: null });
            }
        },
        [show_event],
    );

    const buildBundleQuery = useCallback(
        (): BundleQuery => ({
            query: filters.query.trim(),
            mode: filters.mode,
            organisation: can_choose_organisation ? filters.organisation.trim() || undefined : undefined,
            domain: filters.domain.trim() || undefined,
            path_prefix: filters.pathPrefix.trim() || undefined,
            extension: filters.extension.trim() || undefined,
        }),
        [filters, can_choose_organisation],
    );

    const handleCancelExport = useCallback(() => export_abort.current?.abort(), []);

    const runBundle = useCallback(
        async (t_source: "selected" | "page" | "all") => {
            if (!bundle_options.includeOriginals && !bundle_options.includeText) {
                show_event("warning", "Choose originals, extracted text, or both.");
                return;
            }
            const controller = new AbortController();
            export_abort.current = controller;
            dispatch({ type: "export/progress", progress: { done: 0, total: 0 } });
            try {
                const bundle_query = buildBundleQuery();
                let targets: SearchHit[];
                let total = totalHits;

                if (t_source === "selected") {
                    targets = [...selected.values()];
                } else if (t_source === "page") {
                    targets = hits;
                } else {
                    const all = await collectAllHits(bundle_query, BUNDLE_MAX_HITS, controller.signal);
                    if (!all.ok) {
                        show_event("error", all.error);
                        return;
                    }
                    targets = all.value.hits;
                    total = all.value.total;
                    if (total > targets.length) {
                        show_event("warning", `Exporting the first ${targets.length} of ${total} matches (limit ${BUNDLE_MAX_HITS}).`);
                    }
                }
                if (targets.length === 0) {
                    show_event("warning", "Nothing to export.");
                    return;
                }

                dispatch({ type: "export/progress", progress: { done: 0, total: targets.length } });
                const res = await downloadResultsBundle(
                    targets,
                    { ...bundle_query, total_hits: total },
                    bundle_options,
                    (t_p) => dispatch({ type: "export/progress", progress: t_p }),
                    controller.signal,
                );
                if (!res.ok) {
                    show_event(res.error === "Cancelled" ? "warning" : "error", res.error);
                    return;
                }
                const { included, failed, truncated, filename, audited, reconciled } = res.value;
                const note = [
                    failed > 0 ? `${failed} failed (see manifest)` : "",
                    truncated ? "size limit reached" : "",
                    !audited ? "audit summary not recorded" : "",
                    reconciled === false ? "audit totals differ from the server" : "",
                ]
                    .filter(Boolean)
                    .join(", ");
                show_event(note ? "warning" : "success", `Saved ${filename}: ${included} files${note ? ` · ${note}` : ""}`);
            } finally {
                dispatch({ type: "export/progress", progress: null });
                export_abort.current = null;
            }
        },
        [bundle_options, buildBundleQuery, hits, selected, totalHits, show_event],
    );

    const page_start = totalHits === 0 ? 0 : filters.offset + 1;
    const page_end = filters.offset + hits.length;

    return (
        <PageLayout title="SEARCH">
            <div className="search-page">
                <div className="search-card">
                    <div className="search-header">
                        <span className="search-header-title">
                            <SearchIcon size={16} /> DOCUMENT SEARCH
                        </span>
                        <div className="search-header-actions">
                            {can_index && (
                                <button
                                    type="button"
                                    className="btn-desktop"
                                    onClick={handleBootstrapAndIndex}
                                    disabled={busy_index}
                                    title="Discover unindexed files in your permitted scope and extract text"
                                >
                                    {busy_index ? <Loader2 className="search-spin" size={14} /> : <DatabaseZap size={14} />}
                                    <span>INDEX DOCUMENTS</span>
                                </button>
                            )}
                            <button type="button" className="btn-desktop" onClick={() => void loadStatus()} title="Refresh index counts">
                                <RefreshCw size={14} />
                            </button>
                        </div>
                    </div>

                    {counts && (
                        <div className="search-kpis">
                            <div className="search-kpi">
                                <span className="search-kpi-label">EXTRACTED</span>
                                <span className="search-kpi-val search-kpi-val--ok">{counts.extracted}</span>
                            </div>
                            <div className="search-kpi">
                                <span className="search-kpi-label">TOTAL</span>
                                <span className="search-kpi-val">{counts.total}</span>
                            </div>
                            <div className="search-kpi">
                                <span className="search-kpi-label">PENDING</span>
                                <span className="search-kpi-val search-kpi-val--warn">{counts.pending}</span>
                            </div>
                            <div className="search-kpi">
                                <span className="search-kpi-label">FAILED</span>
                                <span className={`search-kpi-val ${counts.failed > 0 ? "search-kpi-val--err" : ""}`}>{counts.failed}</span>
                            </div>
                            {semantic_available && (
                                <>
                                    <div className="search-kpi">
                                        <span className="search-kpi-label">SEMANTIC READY</span>
                                        <span className="search-kpi-val">{counts.semantic_indexed ?? "—"}</span>
                                    </div>
                                    <div className="search-kpi">
                                        <span className="search-kpi-label">SEMANTIC WAITING</span>
                                        <span
                                            className={`search-kpi-val ${(counts.semantic_pending ?? 0) > 0 ? "search-kpi-val--warn" : ""}`}
                                        >
                                            {counts.semantic_pending ?? "—"}
                                        </span>
                                    </div>
                                    <div className="search-kpi">
                                        <span className="search-kpi-label">SEMANTIC FAILED</span>
                                        <span
                                            className={`search-kpi-val ${(counts.semantic_failed ?? 0) > 0 ? "search-kpi-val--err" : ""}`}
                                        >
                                            {counts.semantic_failed ?? "—"}
                                        </span>
                                    </div>
                                </>
                            )}
                        </div>
                    )}

                    <form onSubmit={(t_e) => void handleSearch(t_e, 0)} className="search-form">
                        <div className="search-bar-row">
                            <div className="search-input-wrap">
                                <SearchIcon size={15} className="search-input-icon" />
                                <input
                                    type="search"
                                    className="input-desktop search-input-field"
                                    placeholder="Search indexed document contents..."
                                    value={filters.query}
                                    onChange={(t_e) => patchFilters({ query: t_e.target.value, offset: 0 })}
                                    aria-label="Search query"
                                />
                                {filters.query && (
                                    <button
                                        type="button"
                                        className="search-input-clear"
                                        onClick={() => patchFilters({ query: "", offset: 0 })}
                                        aria-label="Clear query"
                                    >
                                        <X size={14} />
                                    </button>
                                )}
                            </div>

                            <div className="search-mode-group" role="group" aria-label="Search mode">
                                {semantic_available && (
                                    <button
                                        type="button"
                                        aria-pressed={filters.mode === "hybrid"}
                                        className={`search-mode-btn ${filters.mode === "hybrid" ? "search-mode-btn--active" : ""}`}
                                        onClick={() => patchFilters({ mode: "hybrid", offset: 0 })}
                                        title="Combines exact, fuzzy, and semantic retrieval"
                                    >
                                        HYBRID
                                    </button>
                                )}
                                <button
                                    type="button"
                                    aria-pressed={filters.mode === "fts"}
                                    className={`search-mode-btn ${filters.mode === "fts" ? "search-mode-btn--active" : ""}`}
                                    onClick={() => patchFilters({ mode: "fts", offset: 0 })}
                                >
                                    FULL-TEXT
                                </button>
                                <button
                                    type="button"
                                    aria-pressed={filters.mode === "trigram"}
                                    className={`search-mode-btn ${filters.mode === "trigram" ? "search-mode-btn--active" : ""}`}
                                    onClick={() => patchFilters({ mode: "trigram", offset: 0 })}
                                >
                                    FUZZY
                                </button>
                                {semantic_available && (
                                    <button
                                        type="button"
                                        aria-pressed={filters.mode === "semantic"}
                                        className={`search-mode-btn ${filters.mode === "semantic" ? "search-mode-btn--active" : ""}`}
                                        onClick={() => patchFilters({ mode: "semantic", offset: 0 })}
                                        title="Uses the configured prompt-service embedding model and datastore vector index"
                                    >
                                        SEMANTIC
                                    </button>
                                )}
                            </div>

                            <button
                                type="button"
                                className="btn-desktop"
                                onClick={() => dispatch({ type: "filters/togglePanel" })}
                                aria-expanded={show_filters}
                            >
                                <Filter size={14} />
                                <span>FILTERS</span>
                                {has_active_filters && <span className="search-filter-dot" />}
                            </button>

                            <button type="submit" className="btn-desktop-primary" disabled={searching}>
                                {searching ? <Loader2 className="search-spin" size={15} /> : <SearchIcon size={15} />}
                                <span>SEARCH</span>
                            </button>
                        </div>

                        {(show_filters || has_active_filters) && (
                            <div className="search-filters-row">
                                {can_choose_organisation && (
                                    <input
                                        type="text"
                                        className="input-desktop"
                                        placeholder="ORGANISATION"
                                        value={filters.organisation}
                                        onChange={(t_e) => patchFilters({ organisation: t_e.target.value, offset: 0 })}
                                        aria-label="Filter by organisation"
                                    />
                                )}
                                <input
                                    type="text"
                                    className="input-desktop"
                                    placeholder="DOMAIN"
                                    value={filters.domain}
                                    onChange={(t_e) => patchFilters({ domain: t_e.target.value, offset: 0 })}
                                    aria-label="Filter by domain"
                                />
                                <input
                                    type="text"
                                    className="input-desktop search-filter-path"
                                    placeholder="PATH PREFIX (e.g. /docs)"
                                    value={filters.pathPrefix}
                                    onChange={(t_e) => patchFilters({ pathPrefix: t_e.target.value, offset: 0 })}
                                    aria-label="Filter by directory path"
                                />
                                <input
                                    type="text"
                                    className="input-desktop search-filter-ext"
                                    placeholder="EXT (pdf)"
                                    value={filters.extension}
                                    onChange={(t_e) => patchFilters({ extension: t_e.target.value, offset: 0 })}
                                    aria-label="Filter by extension"
                                />
                                {has_active_filters && (
                                    <button
                                        type="button"
                                        className="btn-desktop"
                                        onClick={() =>
                                            patchFilters({
                                                organisation: "",
                                                domain: "",
                                                pathPrefix: "",
                                                extension: "",
                                                offset: 0,
                                            })
                                        }
                                    >
                                        CLEAR
                                    </button>
                                )}
                            </div>
                        )}
                    </form>
                </div>

                {!has_searched && (
                    <div className="search-card">
                        <div className="search-empty">
                            <Sparkles size={22} />
                            <div className="search-empty-title">Search across extracted document contents</div>
                            <div className="search-empty-sub">
                                {semantic_available && (
                                    <>
                                        Use <strong>HYBRID</strong> for the default combined search. It merges exact, fuzzy, and semantic
                                        results.{" "}
                                    </>
                                )}
                                Use <strong>FULL-TEXT</strong> for stemmed keyword &amp; phrase matching, or switch to{" "}
                                <strong>FUZZY</strong> for typo-tolerant trigram matching.
                                {semantic_available && (
                                    <>
                                        {" "}
                                        Use <strong>SEMANTIC</strong> for RAG retrieval from the configured prompt service.
                                    </>
                                )}
                            </div>
                        </div>
                    </div>
                )}

                {has_searched && (
                    <div className="search-card">
                        <div className="search-header">
                            <span className="search-header-title">
                                RESULTS {totalHits > 0 ? `${page_start}–${page_end} OF ${totalHits}` : "(0)"}
                            </span>
                            <span className="search-score">
                                MODE:{" "}
                                {filters.mode === "hybrid"
                                    ? "HYBRID"
                                    : filters.mode === "fts"
                                      ? "FULL-TEXT"
                                      : filters.mode === "trigram"
                                        ? "FUZZY TRIGRAM"
                                        : "SEMANTIC RAG"}
                            </span>
                        </div>

                        {hits.length > 0 && (
                            <div className="search-bundle-bar">
                                <label className="search-bundle-check">
                                    <input type="checkbox" checked={page_all_selected} onChange={toggleSelectPage} />
                                    <span>PAGE</span>
                                </label>
                                <label className="search-bundle-check">
                                    <input
                                        type="checkbox"
                                        checked={bundle_options.includeOriginals}
                                        onChange={(t_e) =>
                                            dispatch({ type: "export/options", patch: { includeOriginals: t_e.target.checked } })
                                        }
                                    />
                                    <span>ORIGINALS</span>
                                </label>
                                <label className="search-bundle-check">
                                    <input
                                        type="checkbox"
                                        checked={bundle_options.includeText}
                                        onChange={(t_e) => dispatch({ type: "export/options", patch: { includeText: t_e.target.checked } })}
                                    />
                                    <span>TEXT</span>
                                </label>

                                {export_progress ? (
                                    <>
                                        <span className="search-score">
                                            <Loader2 className="search-spin" size={13} /> {export_progress.done}/
                                            {export_progress.total || "…"}
                                        </span>
                                        <button type="button" className="btn-desktop" onClick={handleCancelExport}>
                                            CANCEL
                                        </button>
                                    </>
                                ) : (
                                    <>
                                        <button
                                            type="button"
                                            className="btn-desktop"
                                            disabled={selected.size === 0}
                                            onClick={() => void runBundle("selected")}
                                        >
                                            <Package size={14} />
                                            <span>SELECTED ({selected.size})</span>
                                        </button>
                                        <button type="button" className="btn-desktop" onClick={() => void runBundle("page")}>
                                            <Package size={14} />
                                            <span>THIS PAGE</span>
                                        </button>
                                        <button
                                            type="button"
                                            className="btn-desktop"
                                            onClick={() => void runBundle("all")}
                                            title={`All matches, up to ${BUNDLE_MAX_HITS}`}
                                        >
                                            <Package size={14} />
                                            <span>ALL MATCHES</span>
                                        </button>
                                    </>
                                )}
                            </div>
                        )}

                        {hits.length === 0 ? (
                            <div className="search-empty">
                                <div className="search-empty-title">No matching documents found</div>
                                <div className="search-empty-sub">
                                    Try broadening your query, switching to FUZZY mode, or clearing active filters.
                                </div>
                            </div>
                        ) : (
                            <div className="search-results-list">
                                {hits.map((t_hit) => {
                                    const { dir, name } = splitPath(t_hit.full_path);
                                    const is_active = active_doc?.file_id === t_hit.file_id || active_chunk?.file_id === t_hit.file_id;
                                    return (
                                        <div
                                            key={t_hit.chunk_id ?? t_hit.document_id}
                                            className={`search-result-row ${is_active ? "search-result-row--active" : ""}`}
                                        >
                                            <div className="search-result-main">
                                                <div className="search-result-meta">
                                                    <input
                                                        type="checkbox"
                                                        checked={selected.has(t_hit.file_id)}
                                                        onChange={() => toggleSelected(t_hit)}
                                                        aria-label={`Select ${name}`}
                                                    />
                                                    <FileText size={15} />
                                                    <span className="search-result-path">
                                                        <span className="search-result-dir">{dir}</span>
                                                        <span className="search-result-name">{name}</span>
                                                    </span>
                                                    <span className="search-pill">{t_hit.domain}</span>
                                                    {t_hit.extension && <span className="search-pill">.{t_hit.extension}</span>}
                                                    {t_hit.retrieval_method && (
                                                        <span className="search-pill">{t_hit.retrieval_method.replace(/_/g, " ")}</span>
                                                    )}
                                                    <span className="search-score">
                                                        {formatBytes(t_hit.original_size)} · score {t_hit.rank.toFixed(3)}
                                                    </span>
                                                </div>
                                                {t_hit.snippet && (
                                                    <p className="search-snippet">
                                                        {t_hit.snippet
                                                            .split(/(«|»)/)
                                                            .map((t_part, t_index, t_parts) =>
                                                                t_part === "«" || t_part === "»" ? null : t_parts[t_index - 1] === "«" ? (
                                                                    <mark key={t_index}>{t_part}</mark>
                                                                ) : (
                                                                    t_part
                                                                ),
                                                            )}
                                                    </p>
                                                )}
                                            </div>
                                            <div className="search-result-actions">
                                                <button
                                                    type="button"
                                                    className="btn-desktop"
                                                    onClick={() => void handleOpenDocument(t_hit)}
                                                    disabled={loading_doc}
                                                >
                                                    {is_active ? "VIEWING" : "VIEW TEXT"}
                                                </button>
                                                <button
                                                    type="button"
                                                    className="btn-desktop"
                                                    onClick={() => void handleDownloadOne(t_hit, "text")}
                                                    disabled={busy_download === `text:${t_hit.file_id}`}
                                                    title="Download the full extracted text (.txt)"
                                                >
                                                    {busy_download === `text:${t_hit.file_id}` ? (
                                                        <Loader2 className="search-spin" size={14} />
                                                    ) : (
                                                        <Download size={14} />
                                                    )}
                                                    <span>.TXT</span>
                                                </button>
                                                <button
                                                    type="button"
                                                    className="btn-desktop"
                                                    onClick={() => void handleDownloadOne(t_hit, "original")}
                                                    disabled={busy_download === `original:${t_hit.file_id}`}
                                                    title="Download the original file"
                                                >
                                                    {busy_download === `original:${t_hit.file_id}` ? (
                                                        <Loader2 className="search-spin" size={14} />
                                                    ) : (
                                                        <Download size={14} />
                                                    )}
                                                    <span>ORIGINAL</span>
                                                </button>
                                                {can_index && (
                                                    <button
                                                        type="button"
                                                        className="btn-desktop"
                                                        onClick={() => void handleIndexFile(t_hit.file_id)}
                                                        disabled={indexing_file === t_hit.file_id}
                                                        title="Re-extract and index this file"
                                                    >
                                                        {indexing_file === t_hit.file_id ? (
                                                            <Loader2 className="search-spin" size={14} />
                                                        ) : (
                                                            <DatabaseZap size={14} />
                                                        )}
                                                    </button>
                                                )}
                                            </div>
                                        </div>
                                    );
                                })}
                            </div>
                        )}
                        {totalHits > 30 && (
                            <div className="search-pagination">
                                <span>
                                    Showing {page_start}–{page_end} of {totalHits}
                                </span>
                                <div className="search-header-actions">
                                    <button
                                        className="btn-desktop"
                                        disabled={filters.offset === 0 || searching}
                                        onClick={() => {
                                            const next = Math.max(0, filters.offset - 30);
                                            patchFilters({ offset: next });
                                            void handleSearch(undefined, next);
                                        }}
                                    >
                                        PREVIOUS
                                    </button>
                                    <button
                                        className="btn-desktop"
                                        disabled={filters.offset + hits.length >= totalHits || searching}
                                        onClick={() => {
                                            const next = filters.offset + 30;
                                            patchFilters({ offset: next });
                                            void handleSearch(undefined, next);
                                        }}
                                    >
                                        NEXT
                                    </button>
                                </div>
                            </div>
                        )}
                    </div>
                )}

                {(active_doc || active_chunk) && (
                    <div className="search-card">
                        <div className="search-header">
                            <span className="search-header-title">
                                <FileText size={15} />
                                <span>{active_chunk?.full_path ?? active_doc?.full_path}</span>
                            </span>
                            <div className="search-header-actions">
                                <button type="button" className="btn-desktop" onClick={() => void handleCopyDoc()}>
                                    {copied_doc ? <Check size={13} /> : <Copy size={13} />}
                                    <span>{copied_doc ? "COPIED" : "COPY"}</span>
                                </button>
                                <button
                                    type="button"
                                    className="btn-desktop"
                                    onClick={() => {
                                        dispatch({ type: "preview/close" });
                                    }}
                                    aria-label="Close extracted text"
                                    title="Close (Esc)"
                                >
                                    <X size={14} />
                                </button>
                            </div>
                        </div>
                        <div className="search-viewer-meta">
                            {active_chunk ? (
                                <span className="search-pill">Semantic chunk {active_chunk.chunk_index + 1}</span>
                            ) : (
                                <>
                                    <span className="search-pill">Domain: {active_doc?.domain}</span>
                                    <span className="search-pill">Extractor: {active_doc?.extractor_version || "docling"}</span>
                                    <span className="search-pill">Extracted: {active_doc?.extracted_at || "-"}</span>
                                </>
                            )}
                        </div>
                        <pre className="search-viewer-pre">{active_chunk?.content_text ?? active_doc?.content_text}</pre>
                    </div>
                )}
            </div>
        </PageLayout>
    );
}
