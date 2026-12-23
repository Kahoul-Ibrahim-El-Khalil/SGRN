import { useCallback, useEffect, useRef, useState } from "react";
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
    type IndexedDocumentContent,
    type SemanticChunkContent,
    type IndexingStatusCounts,
    type SearchHit,
} from "@/backend/api/indexing";
import {
    BUNDLE_MAX_HITS,
    collectAllHits,
    downloadExtractedText,
    downloadOriginal,
    downloadResultsBundle,
    type BundleOptions,
    type BundleProgress,
    type BundleQuery,
} from "@/pages/search/exportBundle";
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
    const { showEvent } = useEvent();
    const { user } = useAuth();
    const adminLevel = user?.is_platform_admin ? 3 : (user?.admin_level ?? 0);
    const legacyAdmin = user?.role === "admin" || (typeof user?.role === "object" && user.role?.name === "admin");
    const canIndex = legacyAdmin || adminLevel >= 2 || (user?.can_read_personal === true && user?.can_write_personal === true);
    const canChooseOrganisation = adminLevel >= 3;
    const searchRequest = useRef(0);

    interface SearchFilters {
        query: string;
        organisation: string;
        domain: string;
        pathPrefix: string;
        extension: string;
        mode: "fts" | "trigram" | "semantic" | "hybrid";
        offset: number;
    }

    const [filters, setFilters] = useState<SearchFilters>({
        query: "",
        organisation: "",
        domain: "",
        pathPrefix: "",
        extension: "",
        mode: "hybrid",
        offset: 0,
    });
    const patchFilters = useCallback((t_patch: Partial<SearchFilters>) => setFilters((prev) => ({ ...prev, ...t_patch })), []);

    const [searching, setSearching] = useState(false);
    const [hits, setHits] = useState<SearchHit[]>([]);
    const [totalHits, setTotalHits] = useState(0);
    const [hasSearched, setHasSearched] = useState(false);

    const [counts, setCounts] = useState<IndexingStatusCounts | null>(null);
    const [semanticAvailable, setSemanticAvailable] = useState(false);
    const [busyIndex, setBusyIndex] = useState(false);

    const [activeDoc, setActiveDoc] = useState<IndexedDocumentContent | null>(null);
    const [activeChunk, setActiveChunk] = useState<SemanticChunkContent | null>(null);
    const [loadingDoc, setLoadingDoc] = useState(false);
    const [showFilters, setShowFilters] = useState(false);
    const [copiedDoc, setCopiedDoc] = useState(false);
    const [selected, setSelected] = useState<Map<number, SearchHit>>(new Map());
    const [bundleOptions, setBundleOptions] = useState<BundleOptions>({ includeOriginals: true, includeText: true });
    const [exportProgress, setExportProgress] = useState<BundleProgress | null>(null);
    const [busyDownload, setBusyDownload] = useState<string | null>(null);
    const exportAbort = useRef<AbortController | null>(null);

    const hasActiveFilters = Boolean(
        filters.organisation.trim() || filters.domain.trim() || filters.pathPrefix.trim() || filters.extension.trim(),
    );

    useEffect(() => {
        if (!activeDoc && !activeChunk) return;
        const onKeyDown = (e: KeyboardEvent) => {
            if (e.key === "Escape") {
                setActiveDoc(null);
                setActiveChunk(null);
            }
        };
        window.addEventListener("keydown", onKeyDown);
        return () => window.removeEventListener("keydown", onKeyDown);
    }, [activeChunk, activeDoc]);

    const loadStatus = useCallback(async () => {
        const res = await fetchIndexingStatus();
        if (res.data) {
            setCounts(res.data.counts);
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
                setSemanticAvailable(enabled);
                if (!enabled)
                    setFilters((prev) => (prev.mode === "semantic" || prev.mode === "hybrid" ? { ...prev, mode: "fts", offset: 0 } : prev));
            } catch {
                if (active) {
                    setSemanticAvailable(false);
                    setFilters((prev) => (prev.mode === "semantic" || prev.mode === "hybrid" ? { ...prev, mode: "fts", offset: 0 } : prev));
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
        async (e?: React.FormEvent, requestedOffset = filters.offset) => {
            if (e) e.preventDefault();
            const q = filters.query.trim();
            if (!q) {
                showEvent("warning", "Enter a search query first.");
                return;
            }
            if (!semanticAvailable && (filters.mode === "semantic" || filters.mode === "hybrid")) {
                showEvent("warning", "Semantic search is unavailable while the semantic service is stopped.");
                patchFilters({ mode: "fts", offset: 0 });
                return;
            }
            setSearching(true);
            if (requestedOffset === 0) setSelected(new Map());
            const requestId = ++searchRequest.current;
            try {
                const searchParams = {
                    query: q,
                    organisation: canChooseOrganisation ? filters.organisation.trim() || undefined : undefined,
                    domain: filters.domain.trim() || undefined,
                    path_prefix: filters.pathPrefix.trim() || undefined,
                    extension: filters.extension.trim() || undefined,
                    limit: 30,
                    offset: requestedOffset,
                };
                const res =
                    filters.mode === "semantic"
                        ? await searchSemanticDocuments(searchParams)
                        : filters.mode === "hybrid"
                          ? await searchHybridDocuments(searchParams)
                          : await searchDocuments({ ...searchParams, mode: filters.mode });
                if (res.error || !res.data) {
                    if (requestId === searchRequest.current) {
                        showEvent("error", res.error || "Search failed");
                    }
                    return;
                }
                if (requestId === searchRequest.current) {
                    setHits(res.data.hits);
                    setTotalHits(res.data.total_hits);
                    setHasSearched(true);
                }
            } finally {
                if (requestId === searchRequest.current) {
                    setSearching(false);
                }
            }
        },
        [filters, canChooseOrganisation, semanticAvailable, showEvent],
    );

    const handleBootstrapAndIndex = useCallback(async () => {
        setBusyIndex(true);
        try {
            const boot = await bootstrapIndexing({
                organisation: canChooseOrganisation ? filters.organisation.trim() || undefined : undefined,
                domain: filters.domain.trim() || undefined,
                path_prefix: filters.pathPrefix.trim() || undefined,
            });
            if (boot.error) {
                showEvent("error", boot.error);
                return;
            }
            const idx = await indexPending(25);
            if (idx.error || !idx.data) {
                showEvent("error", idx.error || "Indexing failed");
                return;
            }
            showEvent(
                "success",
                `Lexically indexed ${idx.data.succeeded}/${idx.data.processed} files${semanticAvailable ? "; semantic indexing continues in the background" : ""}`,
            );
            await loadStatus();
        } finally {
            setBusyIndex(false);
        }
    }, [filters.organisation, filters.domain, filters.pathPrefix, canChooseOrganisation, loadStatus, showEvent]);

    const [indexingFile, setIndexingFile] = useState<number | null>(null);

    const handleIndexFile = useCallback(
        async (fileId: number) => {
            setIndexingFile(fileId);
            try {
                const res = await indexFile(fileId, true);
                if (res.error || !res.data) {
                    showEvent("error", res.error || "Failed to index file");
                    return;
                }
                showEvent(
                    "success",
                    `${res.data.full_path}: lexical index ready; ${res.data.semantic_status === "indexed" ? "semantic index ready" : "semantic index pending"}`,
                );
                await loadStatus();
            } finally {
                setIndexingFile(null);
            }
        },
        [loadStatus, showEvent],
    );

    const handleOpenDocument = useCallback(
        async (hit: SearchHit) => {
            setLoadingDoc(true);
            try {
                if (filters.mode === "semantic" && hit.chunk_id) {
                    const chunk = await fetchSemanticChunk(hit.chunk_id);
                    if (chunk.error || !chunk.data) {
                        showEvent("error", chunk.error || "Failed to load semantic chunk");
                        return;
                    }
                    setActiveDoc(null);
                    setActiveChunk(chunk.data);
                    return;
                }
                const res = await fetchIndexedDocument(hit.file_id);
                if (res.error || !res.data) {
                    showEvent("error", res.error || "Failed to load extracted content");
                    return;
                }
                setActiveDoc(res.data);
                setActiveChunk(null);
            } finally {
                setLoadingDoc(false);
            }
        },
        [filters.mode, showEvent],
    );

    const handleCopyDoc = useCallback(async () => {
        if (!activeDoc && !activeChunk) return;
        try {
            await navigator.clipboard.writeText(activeChunk?.content_text ?? activeDoc?.content_text ?? "");
            setCopiedDoc(true);
            setTimeout(() => setCopiedDoc(false), 1800);
        } catch {
            showEvent("error", "Clipboard write failed");
        }
    }, [activeChunk, activeDoc, showEvent]);

    const pageAllSelected = hits.length > 0 && hits.every((h) => selected.has(h.file_id));

    const toggleSelected = useCallback((hit: SearchHit) => {
        setSelected((prev) => {
            const next = new Map(prev);
            if (next.has(hit.file_id)) next.delete(hit.file_id);
            else next.set(hit.file_id, hit);
            return next;
        });
    }, []);

    const toggleSelectPage = useCallback(() => {
        setSelected((prev) => {
            const next = new Map(prev);
            const allSelected = hits.length > 0 && hits.every((h) => next.has(h.file_id));
            for (const h of hits) {
                if (allSelected) next.delete(h.file_id);
                else next.set(h.file_id, h);
            }
            return next;
        });
    }, [hits]);

    const handleDownloadOne = useCallback(
        async (hit: SearchHit, kind: "original" | "text") => {
            setBusyDownload(`${kind}:${hit.file_id}`);
            try {
                const res = kind === "original" ? await downloadOriginal(hit) : await downloadExtractedText(hit);
                if (!res.ok) showEvent("error", res.error);
            } finally {
                setBusyDownload(null);
            }
        },
        [showEvent],
    );

    const buildBundleQuery = useCallback(
        (): BundleQuery => ({
            query: filters.query.trim(),
            mode: filters.mode,
            organisation: canChooseOrganisation ? filters.organisation.trim() || undefined : undefined,
            domain: filters.domain.trim() || undefined,
            path_prefix: filters.pathPrefix.trim() || undefined,
            extension: filters.extension.trim() || undefined,
        }),
        [filters, canChooseOrganisation],
    );

    const handleCancelExport = useCallback(() => exportAbort.current?.abort(), []);

    const runBundle = useCallback(
        async (source: "selected" | "page" | "all") => {
            if (!bundleOptions.includeOriginals && !bundleOptions.includeText) {
                showEvent("warning", "Choose originals, extracted text, or both.");
                return;
            }
            const controller = new AbortController();
            exportAbort.current = controller;
            setExportProgress({ done: 0, total: 0 });
            try {
                const bundleQuery = buildBundleQuery();
                let targets: SearchHit[];
                let total = totalHits;

                if (source === "selected") {
                    targets = [...selected.values()];
                } else if (source === "page") {
                    targets = hits;
                } else {
                    const all = await collectAllHits(bundleQuery, BUNDLE_MAX_HITS, controller.signal);
                    if (!all.ok) {
                        showEvent("error", all.error);
                        return;
                    }
                    targets = all.value.hits;
                    total = all.value.total;
                    if (total > targets.length) {
                        showEvent("warning", `Exporting the first ${targets.length} of ${total} matches (limit ${BUNDLE_MAX_HITS}).`);
                    }
                }
                if (targets.length === 0) {
                    showEvent("warning", "Nothing to export.");
                    return;
                }

                setExportProgress({ done: 0, total: targets.length });
                const res = await downloadResultsBundle(
                    targets,
                    { ...bundleQuery, total_hits: total },
                    bundleOptions,
                    (p) => setExportProgress(p),
                    controller.signal,
                );
                if (!res.ok) {
                    showEvent(res.error === "Cancelled" ? "warning" : "error", res.error);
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
                showEvent(note ? "warning" : "success", `Saved ${filename}: ${included} files${note ? ` · ${note}` : ""}`);
            } finally {
                setExportProgress(null);
                exportAbort.current = null;
            }
        },
        [bundleOptions, buildBundleQuery, hits, selected, totalHits, showEvent],
    );

    const pageStart = totalHits === 0 ? 0 : filters.offset + 1;
    const pageEnd = filters.offset + hits.length;

    return (
        <PageLayout title="SEARCH">
            <div className="search-page">
                <div className="search-card">
                    <div className="search-header">
                        <span className="search-header-title">
                            <SearchIcon size={16} /> DOCUMENT SEARCH
                        </span>
                        <div className="search-header-actions">
                            {canIndex && (
                                <button
                                    type="button"
                                    className="btn-desktop"
                                    onClick={handleBootstrapAndIndex}
                                    disabled={busyIndex}
                                    title="Discover unindexed files in your permitted scope and extract text"
                                >
                                    {busyIndex ? <Loader2 className="search-spin" size={14} /> : <DatabaseZap size={14} />}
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
                            {semanticAvailable && (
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

                    <form onSubmit={(e) => void handleSearch(e, 0)} className="search-form">
                        <div className="search-bar-row">
                            <div className="search-input-wrap">
                                <SearchIcon size={15} className="search-input-icon" />
                                <input
                                    type="search"
                                    className="input-desktop search-input-field"
                                    placeholder="Search indexed document contents..."
                                    value={filters.query}
                                    onChange={(e) => patchFilters({ query: e.target.value, offset: 0 })}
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
                                <button
                                    type="button"
                                    aria-pressed={filters.mode === "hybrid"}
                                    className={`search-mode-btn ${filters.mode === "hybrid" ? "search-mode-btn--active" : ""}`}
                                    onClick={() => patchFilters({ mode: "hybrid", offset: 0 })}
                                    title="Combines exact, fuzzy, and semantic retrieval"
                                >
                                    HYBRID
                                </button>
                                <button
                                    type="button"
                                    aria-pressed={filters.mode === "fts"}
                                    className={`search-mode-btn ${filters.mode === "fts" ? "search-mode-btn--active" : ""}`}
                                    onClick={() => patchFilters({ mode: "fts", offset: 0 })}
                                >
                                    FULL-TEXT
                                </button>
                                {semanticAvailable && (
                                    <button
                                        type="button"
                                        aria-pressed={filters.mode === "trigram"}
                                        className={`search-mode-btn ${filters.mode === "trigram" ? "search-mode-btn--active" : ""}`}
                                        onClick={() => patchFilters({ mode: "trigram", offset: 0 })}
                                    >
                                        FUZZY
                                    </button>
                                )}
                                <button
                                    type="button"
                                    aria-pressed={filters.mode === "semantic"}
                                    className={`search-mode-btn ${filters.mode === "semantic" ? "search-mode-btn--active" : ""}`}
                                    onClick={() => patchFilters({ mode: "semantic", offset: 0 })}
                                    title="Uses the configured prompt-service embedding model and datastore vector index"
                                >
                                    SEMANTIC
                                </button>
                            </div>

                            <button
                                type="button"
                                className="btn-desktop"
                                onClick={() => setShowFilters((v) => !v)}
                                aria-expanded={showFilters}
                            >
                                <Filter size={14} />
                                <span>FILTERS</span>
                                {hasActiveFilters && <span className="search-filter-dot" />}
                            </button>

                            <button type="submit" className="btn-desktop-primary" disabled={searching}>
                                {searching ? <Loader2 className="search-spin" size={15} /> : <SearchIcon size={15} />}
                                <span>SEARCH</span>
                            </button>
                        </div>

                        {(showFilters || hasActiveFilters) && (
                            <div className="search-filters-row">
                                {canChooseOrganisation && (
                                    <input
                                        type="text"
                                        className="input-desktop"
                                        placeholder="ORGANISATION"
                                        value={filters.organisation}
                                        onChange={(e) => patchFilters({ organisation: e.target.value, offset: 0 })}
                                        aria-label="Filter by organisation"
                                    />
                                )}
                                <input
                                    type="text"
                                    className="input-desktop"
                                    placeholder="DOMAIN"
                                    value={filters.domain}
                                    onChange={(e) => patchFilters({ domain: e.target.value, offset: 0 })}
                                    aria-label="Filter by domain"
                                />
                                <input
                                    type="text"
                                    className="input-desktop search-filter-path"
                                    placeholder="PATH PREFIX (e.g. /docs)"
                                    value={filters.pathPrefix}
                                    onChange={(e) => patchFilters({ pathPrefix: e.target.value, offset: 0 })}
                                    aria-label="Filter by directory path"
                                />
                                <input
                                    type="text"
                                    className="input-desktop search-filter-ext"
                                    placeholder="EXT (pdf)"
                                    value={filters.extension}
                                    onChange={(e) => patchFilters({ extension: e.target.value, offset: 0 })}
                                    aria-label="Filter by extension"
                                />
                                {hasActiveFilters && (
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

                {!hasSearched && (
                    <div className="search-card">
                        <div className="search-empty">
                            <Sparkles size={22} />
                            <div className="search-empty-title">Search across extracted document contents</div>
                            <div className="search-empty-sub">
                                {semanticAvailable && (
                                    <>
                                        Use <strong>HYBRID</strong> for the default combined search. It merges exact, fuzzy, and semantic
                                        results.{" "}
                                    </>
                                )}
                                Use <strong>FULL-TEXT</strong> for stemmed keyword &amp; phrase matching, or switch to{" "}
                                <strong>FUZZY</strong> for typo-tolerant trigram matching.
                                {semanticAvailable && (
                                    <>
                                        {" "}
                                        Use <strong>SEMANTIC</strong> for RAG retrieval from the configured prompt service.
                                    </>
                                )}
                            </div>
                        </div>
                    </div>
                )}

                {hasSearched && (
                    <div className="search-card">
                        <div className="search-header">
                            <span className="search-header-title">
                                RESULTS {totalHits > 0 ? `${pageStart}–${pageEnd} OF ${totalHits}` : "(0)"}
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
                                    <input type="checkbox" checked={pageAllSelected} onChange={toggleSelectPage} />
                                    <span>PAGE</span>
                                </label>
                                <label className="search-bundle-check">
                                    <input
                                        type="checkbox"
                                        checked={bundleOptions.includeOriginals}
                                        onChange={(e) => setBundleOptions((o) => ({ ...o, includeOriginals: e.target.checked }))}
                                    />
                                    <span>ORIGINALS</span>
                                </label>
                                <label className="search-bundle-check">
                                    <input
                                        type="checkbox"
                                        checked={bundleOptions.includeText}
                                        onChange={(e) => setBundleOptions((o) => ({ ...o, includeText: e.target.checked }))}
                                    />
                                    <span>TEXT</span>
                                </label>

                                {exportProgress ? (
                                    <>
                                        <span className="search-score">
                                            <Loader2 className="search-spin" size={13} /> {exportProgress.done}/
                                            {exportProgress.total || "…"}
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
                                {hits.map((hit) => {
                                    const { dir, name } = splitPath(hit.full_path);
                                    const isActive = activeDoc?.file_id === hit.file_id || activeChunk?.file_id === hit.file_id;
                                    return (
                                        <div
                                            key={hit.chunk_id ?? hit.document_id}
                                            className={`search-result-row ${isActive ? "search-result-row--active" : ""}`}
                                        >
                                            <div className="search-result-main">
                                                <div className="search-result-meta">
                                                    <input
                                                        type="checkbox"
                                                        checked={selected.has(hit.file_id)}
                                                        onChange={() => toggleSelected(hit)}
                                                        aria-label={`Select ${name}`}
                                                    />
                                                    <FileText size={15} />
                                                    <span className="search-result-path">
                                                        <span className="search-result-dir">{dir}</span>
                                                        <span className="search-result-name">{name}</span>
                                                    </span>
                                                    <span className="search-pill">{hit.domain}</span>
                                                    {hit.extension && <span className="search-pill">.{hit.extension}</span>}
                                                    {hit.retrieval_method && (
                                                        <span className="search-pill">{hit.retrieval_method.replace(/_/g, " ")}</span>
                                                    )}
                                                    <span className="search-score">
                                                        {formatBytes(hit.original_size)} · score {hit.rank.toFixed(3)}
                                                    </span>
                                                </div>
                                                {hit.snippet && (
                                                    <p className="search-snippet">
                                                        {hit.snippet
                                                            .split(/(«|»)/)
                                                            .map((part, index, parts) =>
                                                                part === "«" || part === "»" ? null : parts[index - 1] === "«" ? (
                                                                    <mark key={index}>{part}</mark>
                                                                ) : (
                                                                    part
                                                                ),
                                                            )}
                                                    </p>
                                                )}
                                            </div>
                                            <div className="search-result-actions">
                                                <button
                                                    type="button"
                                                    className="btn-desktop"
                                                    onClick={() => void handleOpenDocument(hit)}
                                                    disabled={loadingDoc}
                                                >
                                                    {isActive ? "VIEWING" : "VIEW TEXT"}
                                                </button>
                                                <button
                                                    type="button"
                                                    className="btn-desktop"
                                                    onClick={() => void handleDownloadOne(hit, "text")}
                                                    disabled={busyDownload === `text:${hit.file_id}`}
                                                    title="Download the full extracted text (.txt)"
                                                >
                                                    {busyDownload === `text:${hit.file_id}` ? (
                                                        <Loader2 className="search-spin" size={14} />
                                                    ) : (
                                                        <Download size={14} />
                                                    )}
                                                    <span>.TXT</span>
                                                </button>
                                                <button
                                                    type="button"
                                                    className="btn-desktop"
                                                    onClick={() => void handleDownloadOne(hit, "original")}
                                                    disabled={busyDownload === `original:${hit.file_id}`}
                                                    title="Download the original file"
                                                >
                                                    {busyDownload === `original:${hit.file_id}` ? (
                                                        <Loader2 className="search-spin" size={14} />
                                                    ) : (
                                                        <Download size={14} />
                                                    )}
                                                    <span>ORIGINAL</span>
                                                </button>
                                                {canIndex && (
                                                    <button
                                                        type="button"
                                                        className="btn-desktop"
                                                        onClick={() => void handleIndexFile(hit.file_id)}
                                                        disabled={indexingFile === hit.file_id}
                                                        title="Re-extract and index this file"
                                                    >
                                                        {indexingFile === hit.file_id ? (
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
                                    Showing {pageStart}–{pageEnd} of {totalHits}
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

                {(activeDoc || activeChunk) && (
                    <div className="search-card">
                        <div className="search-header">
                            <span className="search-header-title">
                                <FileText size={15} />
                                <span>{activeChunk?.full_path ?? activeDoc?.full_path}</span>
                            </span>
                            <div className="search-header-actions">
                                <button type="button" className="btn-desktop" onClick={() => void handleCopyDoc()}>
                                    {copiedDoc ? <Check size={13} /> : <Copy size={13} />}
                                    <span>{copiedDoc ? "COPIED" : "COPY"}</span>
                                </button>
                                <button
                                    type="button"
                                    className="btn-desktop"
                                    onClick={() => {
                                        setActiveDoc(null);
                                        setActiveChunk(null);
                                    }}
                                    aria-label="Close extracted text"
                                    title="Close (Esc)"
                                >
                                    <X size={14} />
                                </button>
                            </div>
                        </div>
                        <div className="search-viewer-meta">
                            {activeChunk ? (
                                <span className="search-pill">Semantic chunk {activeChunk.chunk_index + 1}</span>
                            ) : (
                                <>
                                    <span className="search-pill">Domain: {activeDoc?.domain}</span>
                                    <span className="search-pill">Extractor: {activeDoc?.extractor_version || "docling"}</span>
                                    <span className="search-pill">Extracted: {activeDoc?.extracted_at || "-"}</span>
                                </>
                            )}
                        </div>
                        <pre className="search-viewer-pre">{activeChunk?.content_text ?? activeDoc?.content_text}</pre>
                    </div>
                )}
            </div>
        </PageLayout>
    );
}
