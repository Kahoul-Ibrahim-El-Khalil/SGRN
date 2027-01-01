import type { IndexedDocumentContent, IndexingStatusCounts, SearchHit, SemanticChunkContent } from "@/backend/api/indexing";
import type { BundleOptions, BundleProgress } from "@/pages/search/exportBundle";

export interface SearchFilters {
    query: string;
    organisation: string;
    domain: string;
    pathPrefix: string;
    extension: string;
    mode: "fts" | "trigram" | "semantic" | "hybrid";
    offset: number;
}

export interface SearchResultsState {
    searching: boolean;
    hits: SearchHit[];
    totalHits: number;
    hasSearched: boolean;
}

export interface SearchIndexingState {
    counts: IndexingStatusCounts | null;
    semanticAvailable: boolean;
    busyIndex: boolean;
    indexingFile: number | null;
}

export interface SearchPreviewState {
    activeDoc: IndexedDocumentContent | null;
    activeChunk: SemanticChunkContent | null;
    loadingDoc: boolean;
    copiedDoc: boolean;
}

export interface SearchExportState {
    selected: Map<number, SearchHit>;
    bundleOptions: BundleOptions;
    progress: BundleProgress | null;
    busyDownload: string | null;
}

export interface SearchState {
    filters: SearchFilters;
    showFilters: boolean;
    results: SearchResultsState;
    indexing: SearchIndexingState;
    preview: SearchPreviewState;
    exportState: SearchExportState;
}

export type SearchAction =
    | { type: "filters/patch"; patch: Partial<SearchFilters> }
    | { type: "filters/togglePanel" }
    | { type: "search/start"; clearSelection: boolean }
    | { type: "search/success"; hits: SearchHit[]; totalHits: number }
    | { type: "search/finish" }
    | { type: "indexing/counts"; counts: IndexingStatusCounts }
    | { type: "indexing/semanticAvailable"; enabled: boolean }
    | { type: "indexing/busy"; busy: boolean }
    | { type: "indexing/file"; fileId: number | null }
    | { type: "preview/loading"; loading: boolean }
    | { type: "preview/doc"; doc: IndexedDocumentContent }
    | { type: "preview/chunk"; chunk: SemanticChunkContent }
    | { type: "preview/close" }
    | { type: "preview/copied"; copied: boolean }
    | { type: "export/toggleOne"; hit: SearchHit }
    | { type: "export/togglePage"; hits: SearchHit[] }
    | { type: "export/options"; patch: Partial<BundleOptions> }
    | { type: "export/progress"; progress: BundleProgress | null }
    | { type: "export/busyDownload"; key: string | null };

export function createInitialSearchState(): SearchState {
    return {
        filters: {
            query: "",
            organisation: "",
            domain: "",
            pathPrefix: "",
            extension: "",
            mode: "hybrid",
            offset: 0,
        },
        showFilters: false,
        results: {
            searching: false,
            hits: [],
            totalHits: 0,
            hasSearched: false,
        },
        indexing: {
            counts: null,
            semanticAvailable: false,
            busyIndex: false,
            indexingFile: null,
        },
        preview: {
            activeDoc: null,
            activeChunk: null,
            loadingDoc: false,
            copiedDoc: false,
        },
        exportState: {
            selected: new Map(),
            bundleOptions: { includeOriginals: true, includeText: true },
            progress: null,
            busyDownload: null,
        },
    };
}

function fallbackModeIfNeeded(t_filters: SearchFilters, t_semantic_enabled: boolean): SearchFilters {
    if (!t_semantic_enabled && (t_filters.mode === "semantic" || t_filters.mode === "hybrid")) {
        return { ...t_filters, mode: "fts", offset: 0 };
    }
    return t_filters;
}

export function searchReducer(t_state: SearchState, t_action: SearchAction): SearchState {
    switch (t_action.type) {
        case "filters/patch":
            return { ...t_state, filters: { ...t_state.filters, ...t_action.patch } };
        case "filters/togglePanel":
            return { ...t_state, showFilters: !t_state.showFilters };

        case "search/start":
            return {
                ...t_state,
                results: { ...t_state.results, searching: true },
                exportState: t_action.clearSelection ? { ...t_state.exportState, selected: new Map() } : t_state.exportState,
            };
        case "search/success":
            return {
                ...t_state,
                results: {
                    ...t_state.results,
                    hits: t_action.hits,
                    totalHits: t_action.totalHits,
                    hasSearched: true,
                },
            };
        case "search/finish":
            return { ...t_state, results: { ...t_state.results, searching: false } };

        case "indexing/counts":
            return { ...t_state, indexing: { ...t_state.indexing, counts: t_action.counts } };
        case "indexing/semanticAvailable":
            return {
                ...t_state,
                indexing: { ...t_state.indexing, semanticAvailable: t_action.enabled },
                filters: fallbackModeIfNeeded(t_state.filters, t_action.enabled),
            };
        case "indexing/busy":
            return { ...t_state, indexing: { ...t_state.indexing, busyIndex: t_action.busy } };
        case "indexing/file":
            return { ...t_state, indexing: { ...t_state.indexing, indexingFile: t_action.fileId } };

        case "preview/loading":
            return { ...t_state, preview: { ...t_state.preview, loadingDoc: t_action.loading } };
        case "preview/doc":
            return { ...t_state, preview: { ...t_state.preview, activeDoc: t_action.doc, activeChunk: null } };
        case "preview/chunk":
            return { ...t_state, preview: { ...t_state.preview, activeDoc: null, activeChunk: t_action.chunk } };
        case "preview/close":
            return { ...t_state, preview: { ...t_state.preview, activeDoc: null, activeChunk: null } };
        case "preview/copied":
            return { ...t_state, preview: { ...t_state.preview, copiedDoc: t_action.copied } };

        case "export/toggleOne": {
            const next = new Map(t_state.exportState.selected);
            if (next.has(t_action.hit.file_id)) next.delete(t_action.hit.file_id);
            else next.set(t_action.hit.file_id, t_action.hit);
            return { ...t_state, exportState: { ...t_state.exportState, selected: next } };
        }
        case "export/togglePage": {
            const next = new Map(t_state.exportState.selected);
            const all_selected = t_action.hits.length > 0 && t_action.hits.every((t_h) => next.has(t_h.file_id));
            for (const h of t_action.hits) {
                if (all_selected) next.delete(h.file_id);
                else next.set(h.file_id, h);
            }
            return { ...t_state, exportState: { ...t_state.exportState, selected: next } };
        }
        case "export/options":
            return {
                ...t_state,
                exportState: {
                    ...t_state.exportState,
                    bundleOptions: { ...t_state.exportState.bundleOptions, ...t_action.patch },
                },
            };
        case "export/progress":
            return { ...t_state, exportState: { ...t_state.exportState, progress: t_action.progress } };
        case "export/busyDownload":
            return { ...t_state, exportState: { ...t_state.exportState, busyDownload: t_action.key } };
    }
}
