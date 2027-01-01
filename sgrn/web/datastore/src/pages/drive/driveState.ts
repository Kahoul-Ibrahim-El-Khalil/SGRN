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

export function driveListingReducer(t_state: DriveListingState, t_action: DriveListingAction): DriveListingState {
    switch (t_action.type) {
        case "init":
            return t_state.initialized ? t_state : { ...t_state, initialized: true };
        case "load/start":
            return { ...t_state, loading: true };
        case "load/done":
            return { ...t_state, loading: false, listing: t_action.listing };
        case "page/set":
            return t_state.currentPage === t_action.page ? t_state : { ...t_state, currentPage: t_action.page };
        case "search/input":
            return { ...t_state, searchQuery: t_action.query };
        case "search/commit":
            return { ...t_state, debouncedSearch: t_action.query, currentPage: 1 };
        case "sort/toggle":
            if (t_action.key === t_state.sortBy) {
                return {
                    ...t_state,
                    sortOrder: t_state.sortOrder === "asc" ? "desc" : "asc",
                    currentPage: 1,
                };
            }
            return {
                ...t_state,
                sortBy: t_action.key,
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

export function driveUiReducer(t_state: DriveUiState, t_action: DriveUiAction): DriveUiState {
    switch (t_action.type) {
        case "scope/switch":
            return { ...t_state, scope: t_action.scope, path: "/" };
        case "path/navigate":
            return { ...t_state, path: t_action.path };
        case "view/set":
            return { ...t_state, viewMode: t_action.mode };
        case "preview/set":
            return { ...t_state, previewFile: t_action.file };
        case "copyModal/set":
            return { ...t_state, copyModalOpen: t_action.open };
    }
}
