import type { DriveFile } from "@sgrn/types";
import type { DriveSortKey, DriveSortOrder, StorageScope } from "@/pages/drive/api";
import type { DriveListing } from "@/pages/drive/types";

export interface DriveListingState {
    listing: DriveListing | null;
    loading: boolean;
    currentPage: number;
    searchQuery: string;
    debouncedSearch: string;
    sortBy: DriveSortKey;
    sortOrder: DriveSortOrder;
    initialized: boolean;
}

export type DriveListingAction =
    | { type: "init" }
    | { type: "load/start" }
    | { type: "load/done"; listing: DriveListing }
    | { type: "page/set"; page: number }
    | { type: "search/input"; query: string }
    | { type: "search/commit"; query: string }
    | { type: "sort/toggle"; key: DriveSortKey };

export function createInitialDriveListingState(): DriveListingState {
    return {
        listing: null,
        loading: false,
        currentPage: 1,
        searchQuery: "",
        debouncedSearch: "",
        sortBy: "name",
        sortOrder: "asc",
        initialized: false,
    };
}

export function driveListingReducer(state: DriveListingState, action: DriveListingAction): DriveListingState {
    switch (action.type) {
        case "init":
            return state.initialized ? state : { ...state, initialized: true };
        case "load/start":
            return { ...state, loading: true };
        case "load/done":
            return { ...state, loading: false, listing: action.listing };
        case "page/set":
            return state.currentPage === action.page ? state : { ...state, currentPage: action.page };
        case "search/input":
            return { ...state, searchQuery: action.query };
        case "search/commit":
            return { ...state, debouncedSearch: action.query, currentPage: 1 };
        case "sort/toggle":
            if (action.key === state.sortBy) {
                return {
                    ...state,
                    sortOrder: state.sortOrder === "asc" ? "desc" : "asc",
                    currentPage: 1,
                };
            }
            return {
                ...state,
                sortBy: action.key,
                sortOrder: "asc",
                currentPage: 1,
            };
    }
}

export interface DriveUiState {
    scope: StorageScope;
    path: string;
    viewMode: "grid" | "list";
    previewFile: DriveFile | null;
    copyModalOpen: boolean;
}

export type DriveUiAction =
    | { type: "scope/switch"; scope: StorageScope }
    | { type: "path/navigate"; path: string }
    | { type: "view/set"; mode: "grid" | "list" }
    | { type: "preview/set"; file: DriveFile | null }
    | { type: "copyModal/set"; open: boolean };

export function createInitialDriveUiState(): DriveUiState {
    return {
        scope: "personal",
        path: "/",
        viewMode: "grid",
        previewFile: null,
        copyModalOpen: false,
    };
}

export function driveUiReducer(state: DriveUiState, action: DriveUiAction): DriveUiState {
    switch (action.type) {
        case "scope/switch":
            return { ...state, scope: action.scope, path: "/" };
        case "path/navigate":
            return { ...state, path: action.path };
        case "view/set":
            return { ...state, viewMode: action.mode };
        case "preview/set":
            return { ...state, previewFile: action.file };
        case "copyModal/set":
            return { ...state, copyModalOpen: action.open };
    }
}
