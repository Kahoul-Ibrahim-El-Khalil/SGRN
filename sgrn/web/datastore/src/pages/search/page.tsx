import { useCallback, useEffect, useRef, useState } from "react";
import { DatabaseZap, FileText, Loader2, RefreshCw, Search as SearchIcon, X } from "lucide-react";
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
    type IndexedDocumentContent,
    type IndexingStatusCounts,
    type SearchHit,
} from "@/backend/api/indexing";

export default function SearchPage() {
    const { showEvent } = useEvent();
    const { user } = useAuth();
    const adminLevel = user?.is_platform_admin ? 3 : (user?.admin_level ?? 0);
    const legacyAdmin = user?.role === "admin" || (typeof user?.role === "object" && user.role?.name === "admin");
    const canIndex = legacyAdmin || adminLevel >= 2 || (user?.can_read_personal === true && user?.can_write_personal === true);
    const canChooseOrganisation = adminLevel >= 3;
    const searchRequest = useRef(0);

    const [query, setQuery] = useState("");
    const [organisation, setOrganisation] = useState("");
    const [domain, setDomain] = useState("");
    const [pathPrefix, setPathPrefix] = useState("");
    const [extension, setExtension] = useState("");
    const [mode, setMode] = useState<"fts" | "trigram">("fts");
    const [offset, setOffset] = useState(0);

    const [searching, setSearching] = useState(false);
    const [hits, setHits] = useState<SearchHit[]>([]);
    const [totalHits, setTotalHits] = useState(0);
    const [hasSearched, setHasSearched] = useState(false);

    const [counts, setCounts] = useState<IndexingStatusCounts | null>(null);
    const [busyIndex, setBusyIndex] = useState(false);

    const [activeDoc, setActiveDoc] = useState<IndexedDocumentContent | null>(null);
    const [loadingDoc, setLoadingDoc] = useState(false);

    const loadStatus = useCallback(async () => {
        const res = await fetchIndexingStatus();
        if (res.data) {
            setCounts(res.data.counts);
        }
    }, []);

    useEffect(() => {
        void loadStatus();
    }, [loadStatus]);

    const handleSearch = useCallback(
        async (e?: React.FormEvent, requestedOffset = offset) => {
            if (e) e.preventDefault();
            const q = query.trim();
            if (!q) {
                showEvent("warning", "Enter a search query first.");
                return;
            }
            setSearching(true);
            const requestId = ++searchRequest.current;
            try {
                const res = await searchDocuments({
                    query: q,
                    organisation: canChooseOrganisation ? organisation.trim() || undefined : undefined,
                    domain: domain.trim() || undefined,
                    path_prefix: pathPrefix.trim() || undefined,
                    extension: extension.trim() || undefined,
                    mode,
                    limit: 30,
                    offset: requestedOffset,
                });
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
        [query, organisation, domain, pathPrefix, extension, mode, offset, canChooseOrganisation, showEvent],
    );

    const handleBootstrapAndIndex = useCallback(async () => {
        setBusyIndex(true);
        try {
            const boot = await bootstrapIndexing({
                organisation: canChooseOrganisation ? organisation.trim() || undefined : undefined,
                domain: domain.trim() || undefined,
                path_prefix: pathPrefix.trim() || undefined,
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
                `Bootstrapped ${boot.data?.inserted_count ?? 0}, indexed ${idx.data.succeeded}/${idx.data.processed} pending files`,
            );
            await loadStatus();
        } finally {
            setBusyIndex(false);
        }
    }, [organisation, domain, pathPrefix, canChooseOrganisation, loadStatus, showEvent]);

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
                showEvent("success", `Indexed ${res.data.full_path}`);
                await loadStatus();
            } finally {
                setIndexingFile(null);
            }
        },
        [loadStatus, showEvent],
    );

    const handleOpenDocument = useCallback(
        async (fileId: number) => {
            setLoadingDoc(true);
            try {
                const res = await fetchIndexedDocument(fileId);
                if (res.error || !res.data) {
                    showEvent("error", res.error || "Failed to load extracted content");
                    return;
                }
                setActiveDoc(res.data);
            } finally {
                setLoadingDoc(false);
            }
        },
        [showEvent],
    );

    return (
        <PageLayout title="SEARCH">
            <div className="p-6 max-w-6xl mx-auto space-y-6">
                <div className="roster-card">
                    <div className="roster-title flex items-center justify-between flex-wrap gap-3">
                        <span className="flex items-center gap-2">
                            <SearchIcon size={16} /> DOCUMENT SEARCH
                        </span>
                        <div className="flex items-center gap-3 text-xs font-mono text-muted-foreground">
                            {counts && (
                                <span>
                                    INDEXED: <strong>{counts.extracted}</strong> / {counts.total} (PENDING: {counts.pending}, FAILED:{" "}
                                    {counts.failed})
                                </span>
                            )}
                            {canIndex && (
                                <button
                                    type="button"
                                    className="btn-desktop h-7 px-3 flex items-center gap-1.5"
                                    onClick={handleBootstrapAndIndex}
                                    disabled={busyIndex}
                                    title="Discover unindexed files in your permitted scope and extract text with Docling"
                                >
                                    {busyIndex ? <Loader2 className="animate-spin" size={14} /> : <DatabaseZap size={14} />}
                                    <span>INDEX PENDING</span>
                                </button>
                            )}
                            <button
                                type="button"
                                className="btn-desktop h-7 px-2.5"
                                onClick={() => void loadStatus()}
                                title="Refresh index counts"
                            >
                                <RefreshCw size={14} />
                            </button>
                        </div>
                    </div>

                    <form onSubmit={handleSearch} className="query-controls-row mt-4 flex flex-wrap gap-3 items-center">
                        {canChooseOrganisation && (
                            <input
                                type="text"
                                className="input-desktop w-48"
                                placeholder="ORGANISATION (optional)"
                                value={organisation}
                                onChange={(e) => setOrganisation(e.target.value)}
                                aria-label="Filter by organisation"
                            />
                        )}
                        <input
                            type="search"
                            className="input-desktop flex-1 min-w-[240px]"
                            placeholder="Search document contents..."
                            value={query}
                            onChange={(e) => setQuery(e.target.value)}
                            aria-label="Search query"
                        />
                        <input
                            type="text"
                            className="input-desktop w-40"
                            placeholder="DOMAIN (optional)"
                            value={domain}
                            onChange={(e) => setDomain(e.target.value)}
                            aria-label="Filter by domain"
                        />
                        <input
                            type="text"
                            className="input-desktop w-48"
                            placeholder="PATH PREFIX (e.g. /docs)"
                            value={pathPrefix}
                            onChange={(e) => setPathPrefix(e.target.value)}
                            aria-label="Filter by directory path"
                        />
                        <input
                            type="text"
                            className="input-desktop w-28"
                            placeholder="EXT (pdf)"
                            value={extension}
                            onChange={(e) => setExtension(e.target.value)}
                            aria-label="Filter by extension"
                        />
                        <select
                            className="input-desktop w-32"
                            value={mode}
                            onChange={(e) => setMode(e.target.value as "fts" | "trigram")}
                            aria-label="Search mode"
                        >
                            <option value="fts">Full-Text</option>
                            <option value="trigram">Fuzzy</option>
                        </select>
                        <button type="submit" className="btn-desktop-primary flex items-center gap-2" disabled={searching}>
                            {searching ? <Loader2 className="animate-spin" size={16} /> : <SearchIcon size={16} />}
                            <span>SEARCH</span>
                        </button>
                    </form>
                </div>

                {hasSearched && (
                    <div className="roster-card">
                        <div className="roster-title flex items-center justify-between">
                            <span>
                                RESULTS ({hits.length} of {totalHits})
                            </span>
                        </div>

                        {hits.length === 0 ? (
                            <div className="py-10 text-center text-sm text-muted-foreground font-mono">
                                No matching indexed documents found in your permitted scope.
                            </div>
                        ) : (
                            <div className="divide-y divide-border mt-2">
                                {hits.map((hit) => (
                                    <div key={hit.document_id} className="py-3 flex items-start justify-between gap-4">
                                        <div className="min-w-0 flex-1 space-y-1">
                                            <div className="flex items-center gap-2 flex-wrap">
                                                <FileText size={15} className="text-primary shrink-0" />
                                                <span className="font-semibold text-sm truncate">{hit.full_path}</span>
                                                <span className="text-[10px] font-mono px-1.5 py-0.5 rounded bg-muted text-muted-foreground uppercase">
                                                    {hit.domain}
                                                </span>
                                                {hit.extension && (
                                                    <span className="text-[10px] font-mono px-1.5 py-0.5 rounded bg-muted text-muted-foreground uppercase">
                                                        {hit.extension}
                                                    </span>
                                                )}
                                                <span className="text-[10px] font-mono text-muted-foreground">
                                                    score {hit.rank.toFixed(3)}
                                                </span>
                                            </div>
                                            {hit.snippet && (
                                                <p className="text-xs text-muted-foreground font-mono break-words whitespace-pre-wrap">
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
                                        <div className="flex items-center gap-2 shrink-0">
                                            <button
                                                type="button"
                                                className="btn-desktop h-7 px-3"
                                                onClick={() => void handleOpenDocument(hit.file_id)}
                                                disabled={loadingDoc}
                                            >
                                                VIEW TEXT
                                            </button>
                                            {canIndex && (
                                                <button
                                                    type="button"
                                                    className="btn-desktop h-7 px-3"
                                                    onClick={() => void handleIndexFile(hit.file_id)}
                                                    disabled={indexingFile === hit.file_id}
                                                    title="Re-extract and index this file"
                                                >
                                                    {indexingFile === hit.file_id ? (
                                                        <Loader2 className="animate-spin" size={14} />
                                                    ) : (
                                                        <DatabaseZap size={14} />
                                                    )}
                                                </button>
                                            )}
                                        </div>
                                    </div>
                                ))}
                            </div>
                        )}
                        {totalHits > 30 && (
                            <div className="flex justify-end gap-2 mt-4">
                                <button
                                    className="btn-desktop h-7 px-3"
                                    disabled={offset === 0 || searching}
                                    onClick={() => {
                                        const next = Math.max(0, offset - 30);
                                        setOffset(next);
                                        void handleSearch(undefined, next);
                                    }}
                                >
                                    PREVIOUS
                                </button>
                                <button
                                    className="btn-desktop h-7 px-3"
                                    disabled={offset + hits.length >= totalHits || searching}
                                    onClick={() => {
                                        const next = offset + 30;
                                        setOffset(next);
                                        void handleSearch(undefined, next);
                                    }}
                                >
                                    NEXT
                                </button>
                            </div>
                        )}
                    </div>
                )}

                {activeDoc && (
                    <div className="roster-card">
                        <div className="roster-title flex items-center justify-between">
                            <span className="truncate">{activeDoc.full_path}</span>
                            <button
                                type="button"
                                className="btn-desktop h-7 px-2"
                                onClick={() => setActiveDoc(null)}
                                aria-label="Close extracted text"
                            >
                                <X size={14} />
                            </button>
                        </div>
                        <div className="text-xs font-mono text-muted-foreground mb-2">
                            Domain: {activeDoc.domain} · Extractor: {activeDoc.extractor_version || "docling"} · Extracted:{" "}
                            {activeDoc.extracted_at || "-"}
                        </div>
                        <pre className="p-4 rounded bg-muted/40 border border-border text-xs font-mono whitespace-pre-wrap max-h-[420px] overflow-auto">
                            {activeDoc.content_text}
                        </pre>
                    </div>
                )}
            </div>
        </PageLayout>
    );
}
