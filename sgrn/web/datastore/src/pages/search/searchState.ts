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

function fallbackModeIfNeeded(filters: SearchFilters, semanticEnabled: boolean): SearchFilters {
    if (!semanticEnabled && (filters.mode === "semantic" || filters.mode === "hybrid")) {
        return { ...filters, mode: "fts", offset: 0 };
    }
    return filters;
}

export function searchReducer(state: SearchState, action: SearchAction): SearchState {
    switch (action.type) {
        case "filters/patch":
            return { ...state, filters: { ...state.filters, ...action.patch } };
        case "filters/togglePanel":
            return { ...state, showFilters: !state.showFilters };

        case "search/start":
            return {
                ...state,
                results: { ...state.results, searching: true },
                exportState: action.clearSelection ? { ...state.exportState, selected: new Map() } : state.exportState,
            };
        case "search/success":
            return {
                ...state,
                results: {
                    ...state.results,
                    hits: action.hits,
                    totalHits: action.totalHits,
                    hasSearched: true,
                },
            };
        case "search/finish":
            return { ...state, results: { ...state.results, searching: false } };

        case "indexing/counts":
            return { ...state, indexing: { ...state.indexing, counts: action.counts } };
        case "indexing/semanticAvailable":
            return {
                ...state,
                indexing: { ...state.indexing, semanticAvailable: action.enabled },
                filters: fallbackModeIfNeeded(state.filters, action.enabled),
            };
        case "indexing/busy":
            return { ...state, indexing: { ...state.indexing, busyIndex: action.busy } };
        case "indexing/file":
            return { ...state, indexing: { ...state.indexing, indexingFile: action.fileId } };

        case "preview/loading":
            return { ...state, preview: { ...state.preview, loadingDoc: action.loading } };
        case "preview/doc":
            return { ...state, preview: { ...state.preview, activeDoc: action.doc, activeChunk: null } };
        case "preview/chunk":
            return { ...state, preview: { ...state.preview, activeDoc: null, activeChunk: action.chunk } };
        case "preview/close":
            return { ...state, preview: { ...state.preview, activeDoc: null, activeChunk: null } };
        case "preview/copied":
            return { ...state, preview: { ...state.preview, copiedDoc: action.copied } };

        case "export/toggleOne": {
            const next = new Map(state.exportState.selected);
            if (next.has(action.hit.file_id)) next.delete(action.hit.file_id);
            else next.set(action.hit.file_id, action.hit);
            return { ...state, exportState: { ...state.exportState, selected: next } };
        }
        case "export/togglePage": {
            const next = new Map(state.exportState.selected);
            const allSelected = action.hits.length > 0 && action.hits.every((h) => next.has(h.file_id));
            for (const h of action.hits) {
                if (allSelected) next.delete(h.file_id);
                else next.set(h.file_id, h);
            }
            return { ...state, exportState: { ...state.exportState, selected: next } };
        }
        case "export/options":
            return {
                ...state,
                exportState: {
                    ...state.exportState,
                    bundleOptions: { ...state.exportState.bundleOptions, ...action.patch },
                },
            };
        case "export/progress":
            return { ...state, exportState: { ...state.exportState, progress: action.progress } };
        case "export/busyDownload":
            return { ...state, exportState: { ...state.exportState, busyDownload: action.key } };
    }
}
