// @/pages/drive/page.tsx
//
// Architecture overview:
//   Custom Hooks (logic)
//     useDriveScope        – scope/path navigation state
//     useDriveListing      – data fetching, search, pagination
//     useDriveSelection    – multi-select state
//     useDriveUpload       – file & folder upload flows
//     useDriveActions      – create folder, delete, rename, navigate
//     useFileDropZone      – drag-over state + drop handling for uploads
//
//   Local Components (UI)
//     DragOverlay          – full-screen "drop files" overlay
//     LoadingState         – spinner while a listing is loading
//
//   Imported Components (UI)
//     DriveBar             – combined breadcrumb + scope/search/view/actions bar
//     NewFolderPrompt      – inline create-folder input
//     DriveContent         – grid/list + pagination
//     DetailsModal         – centered details dialog (+ version dropdown)

import { useState, useCallback, useEffect, useReducer, useRef, lazy, Suspense } from "react";
import { createInitialDriveListingState, createInitialDriveUiState, driveListingReducer, driveUiReducer } from "./driveState";
import { Loader2, Upload } from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { DriveBar } from "@/pages/drive/components/DriveBar";
import { useDriveUpload } from "@/pages/drive/hooks/useDriveUpload";
import { useDriveActions, getDriveItemKey } from "@/pages/drive/hooks/useDriveActions";
import { DriveContent } from "@/pages/drive/components/DriveContent";
import { NewFolderPrompt } from "@/pages/drive/components/NewFolderPrompt";
import { listDirectory, copyDriveItem, type StorageScope, type DriveSortKey } from "@/pages/drive/api";
import { toDisplayDrivePath } from "@/pages/drive/pathDisplay";
import { RenameModal } from "@/pages/drive/components/RenameModal";
import { CopyToModal } from "@/pages/drive/components/CopyToModal";
import { DetailsModal } from "@/pages/drive/components/DetailsModal";
import { SelectionBar } from "@/pages/drive/components/SelectionBar";
const FilePreviewModal = lazy(() => import("@/pages/drive/components/FilePreviewModal").then((t_m) => ({ default: t_m.FilePreviewModal })));
import { UploadProgressPanel } from "@/pages/drive/components/UploadProgressPanel";
import { useEvent } from "@/contexts/EventContext";
import { useAuth } from "@/contexts/AuthContext";
import type { DriveListing, DriveMoveItem } from "@/pages/drive/types";
import { isError, type DriveFolder, type DriveFile } from "@sgrn/types";
import { indexFile } from "@/backend/api/indexing";

// ─── helpers ────────────────────────────────────────────────────────────────

const PAGE_SIZE = 20;

function isAdminRole(t_role: unknown): boolean {
    if (t_role === "admin") return true;
    return typeof t_role === "object" && t_role !== null && "name" in t_role && t_role.name === "admin";
}

function createEmptyListing(t_path: string): DriveListing {
    return {
        path: t_path,
        folders: [],
        files: [],
        total_items: 0,
        total_folders: 0,
        total_files: 0,
        page: 1,
        page_size: PAGE_SIZE,
        total_pages: 1,
    };
}

// ─── custom hooks ────────────────────────────────────────────────────────────

/** Handles fetching the directory listing with search and pagination. */
function useDriveListing(t_current_path: string, t_current_scope: StorageScope, t_show_event: ReturnType<typeof useEvent>["showEvent"]) {
    const [state, dispatch] = useReducer(driveListingReducer, undefined, createInitialDriveListingState);
    const {
        listing,
        loading,
        currentPage: current_page,
        searchQuery: search_query,
        debouncedSearch: debounced_search,
        sortBy: sort_by,
        sortOrder: sort_order,
        initialized,
    } = state;
    const request_generation = useRef(0);

    // reset page when path / scope change
    useEffect(() => {
        dispatch({ type: "page/set", page: 1 });
    }, [t_current_path, t_current_scope]);

    // debounce search input
    useEffect(() => {
        const t = setTimeout(() => {
            dispatch({ type: "search/commit", query: search_query });
        }, 300);
        return () => clearTimeout(t);
    }, [search_query]);

    const fetchListing = useCallback(
        async (
            t_path = t_current_path,
            t_scope = t_current_scope,
            t_page = current_page,
            t_search = debounced_search,
            t_sort = sort_by,
            t_order = sort_order,
        ) => {
            const generation = ++request_generation.current;
            dispatch({ type: "load/start" });

            try {
                const result = await listDirectory(t_path, t_scope, t_page, PAGE_SIZE, t_search, t_sort, t_order);
                // Navigation/search can start another request before this one finishes.
                // Ignore stale responses so an older directory never replaces the active one.
                if (generation !== request_generation.current) return null;

                if (isError(result)) {
                    t_show_event("error", result.error);
                    dispatch({ type: "load/done", listing: createEmptyListing(t_path) });
                    return null;
                }

                dispatch({ type: "load/done", listing: result.data });
                return result.data;
            } catch (error: unknown) {
                if (generation === request_generation.current) {
                    const message = error instanceof Error ? error.message : String(error);
                    t_show_event("error", `Failed to load directory: ${message}`);
                    dispatch({ type: "load/done", listing: createEmptyListing(t_path) });
                }
                return null;
            }
        },
        [t_current_path, t_current_scope, current_page, debounced_search, sort_by, sort_order, t_show_event],
    );

    // Invalidate outstanding requests when the Drive page unmounts.
    useEffect(
        () => () => {
            request_generation.current += 1;
        },
        [],
    );

    // initial + reactive fetch
    useEffect(() => {
        if (!initialized) return;
        fetchListing(t_current_path, t_current_scope, current_page, debounced_search, sort_by, sort_order);
    }, [initialized, t_current_path, t_current_scope, current_page, debounced_search, sort_by, sort_order, fetchListing]);

    const toggleSort = useCallback((t_key: DriveSortKey) => {
        dispatch({ type: "sort/toggle", key: t_key });
    }, []);
    const setCurrentPage = useCallback((t_page: number) => {
        dispatch({ type: "page/set", page: t_page });
    }, []);
    const setSearchQuery = useCallback((t_query: string) => {
        dispatch({ type: "search/input", query: t_query });
    }, []);
    const setInitialized = useCallback((t_value: boolean) => {
        if (t_value) dispatch({ type: "init" });
    }, []);

    return {
        listing,
        loading,
        currentPage: current_page,
        searchQuery: search_query,
        debouncedSearch: debounced_search,
        sortBy: sort_by,
        sortOrder: sort_order,
        toggleSort,
        setCurrentPage,
        setSearchQuery,
        fetchListing,
        setInitialized,
    };
}

/** Manages multi-item selection. */
function useDriveSelection() {
    const [selected_items, setSelectedItems] = useState<DriveMoveItem[]>([]);

    const clear = useCallback(() => setSelectedItems([]), []);

    const isSelected = useCallback(
        (t_item: DriveMoveItem) => selected_items.some((t_s) => t_s.id === t_item.id && t_s.type === t_item.type),
        [selected_items],
    );

    const toggle = useCallback((t_item: DriveMoveItem) => {
        setSelectedItems((t_prev) => {
            const key = getDriveItemKey(t_item);
            const exists = t_prev.some((t_s) => getDriveItemKey(t_s) === key);
            return exists ? t_prev.filter((t_s) => getDriveItemKey(t_s) !== key) : [...t_prev, t_item];
        });
    }, []);

    return { selectedItems: selected_items, clear, isSelected, toggle };
}

/** Handles single-file and folder (batch) uploads. */
function useFileDropZone(t_on_files: (files: File[]) => void | Promise<void>) {
    const [is_dragging, setIsDragging] = useState(false);

    const handleDragOver = useCallback((t_e: React.DragEvent) => {
        if (t_e.dataTransfer.types.includes("Files")) {
            t_e.preventDefault();
            t_e.stopPropagation();
            setIsDragging(true);
        }
    }, []);

    const handleDragLeave = useCallback((t_e: React.DragEvent) => {
        t_e.preventDefault();
        t_e.stopPropagation();
        setIsDragging(false);
    }, []);

    const handleDrop = useCallback(
        async (t_e: React.DragEvent) => {
            if (t_e.dataTransfer.types.includes("Files")) {
                t_e.preventDefault();
                t_e.stopPropagation();
                setIsDragging(false);

                if (t_e.dataTransfer.files && t_e.dataTransfer.files.length > 0) {
                    const files_list = Array.from(t_e.dataTransfer.files);
                    await t_on_files(files_list);
                }
            }
        },
        [t_on_files],
    );

    return { isDragging: is_dragging, handleDragOver, handleDragLeave, handleDrop };
}

function DragOverlay({
    path: t_path,
    onDragOver: t_on_drag_over,
    onDragLeave: t_on_drag_leave,
    onDrop: t_on_drop,
}: {
    path: string;
    onDragOver: (e: React.DragEvent) => void;
    onDragLeave: (e: React.DragEvent) => void;
    onDrop: (e: React.DragEvent) => void;
}) {
    return (
        <div className="drive-drag-overlay" onDragOver={t_on_drag_over} onDragLeave={t_on_drag_leave} onDrop={t_on_drop}>
            <div className="drive-drag-overlay-card">
                <Upload size={40} className="drive-drag-overlay-icon" />
                <h3 className="drive-drag-overlay-title">Drop files to upload</h3>
                <p className="drive-drag-overlay-subtitle">
                    Your files will be preserved within <span className="drive-drag-overlay-path">{toDisplayDrivePath(t_path)}</span>
                </p>
            </div>
        </div>
    );
}

function LoadingState() {
    return (
        <div className="drive-loading">
            <Loader2 size={32} className="drive-spin" />
            <span>Loading...</span>
        </div>
    );
}

// ─── page ────────────────────────────────────────────────────────────────────

export default function DrivePage() {
    const { showEvent: show_event } = useEvent();
    const { user } = useAuth();

    const [ui, dispatch_ui] = useReducer(driveUiReducer, undefined, createInitialDriveUiState);
    const { scope: current_scope, path: current_path, viewMode: view_mode, previewFile: preview_file, copyModalOpen: copy_modal_open } = ui;
    const setViewMode = useCallback((t_mode: "grid" | "list") => dispatch_ui({ type: "view/set", mode: t_mode }), []);
    const setPreviewFile = useCallback((t_file: DriveFile | null) => dispatch_ui({ type: "preview/set", file: t_file }), []);
    const setCopyModalOpen = useCallback((t_open: boolean) => dispatch_ui({ type: "copyModal/set", open: t_open }), []);

    const is_admin = isAdminRole(user?.role);
    const adminLevel = user?.is_platform_admin ? 3 : (user?.admin_level ?? 0);
    const canIndex = is_admin || adminLevel >= 2 || user?.can_index === true || user?.can_write_personal === true;
    const handleIndexFile = useCallback(
        async (t_file: DriveFile) => {
            const result = await indexFile(t_file.id, true);
            if (result.error) {
                show_event("error", result.error);
                return;
            }
            show_event("success", `Indexed ${t_file.name}`);
        },
        [show_event],
    );

    // hooks
    const scope = {
        currentScope: current_scope,
        currentPath: current_path,
        isNamespaceRoot: current_scope !== "personal" && current_path === "/",
        switchScope: useCallback((t_next: StorageScope) => dispatch_ui({ type: "scope/switch", scope: t_next }), []),
        navigate: useCallback((t_path: string) => dispatch_ui({ type: "path/navigate", path: t_path }), []),
    };
    const listing = useDriveListing(scope.currentPath, scope.currentScope, show_event);
    const selection = useDriveSelection();

    const refresh = useCallback(() => {
        void listing.fetchListing(scope.currentPath, scope.currentScope, listing.currentPage, listing.debouncedSearch);
    }, [listing.fetchListing, listing.currentPage, listing.debouncedSearch, scope.currentPath, scope.currentScope]);

    const upload = useDriveUpload(
        scope.currentPath,
        scope.currentScope,
        () => {
            refresh();
            selection.clear();
        },
        show_event,
    );

    const actions = useDriveActions(
        scope.currentPath,
        scope.currentScope,
        refresh,
        selection.clear,
        show_event,
        listing.listing,
        upload.registerDownload,
        upload.encryptUploads,
    );

    // initialize on first mount
    useEffect(() => {
        if (!user) return;
        listing.setInitialized(true);
    }, [user]); // eslint-disable-line react-hooks/exhaustive-deps

    // clear selection on navigation
    useEffect(() => {
        selection.clear();
        actions.setInfoItem(null);
    }, [scope.currentPath, scope.currentScope]); // eslint-disable-line react-hooks/exhaustive-deps

    // hide new-folder prompt when at namespace root
    useEffect(() => {
        if (scope.isNamespaceRoot && actions.newFolder.show) {
            actions.setNewFolder((t_prev) => ({ ...t_prev, show: false }));
        }
    }, [scope.isNamespaceRoot, actions.newFolder.show]); // eslint-disable-line react-hooks/exhaustive-deps

    const drop_zone = useFileDropZone(upload.uploadFilesDirect);

    const handleNavigate = useCallback(
        (t_path: string) => {
            scope.navigate(t_path);
            selection.clear();
            actions.setInfoItem(null);
        },
        [scope.navigate, selection.clear, actions.setInfoItem],
    );

    // Stable identities so the memoized DriveContent/FileList can skip
    // re-rendering when only transient state (e.g. upload progress) changes.
    const handleFolderClick = useCallback((t_folder: DriveFolder) => scope.navigate(t_folder.path), [scope.navigate]);
    const handlePreview = useCallback((t_file: DriveFile) => setPreviewFile(t_file), []);
    const handleCloseDetails = useCallback(() => actions.setInfoItem(null), [actions.setInfoItem]);

    const handleRenameOpen = useCallback(
        (t_item: DriveFolder | DriveFile, t_type: "file" | "folder") => {
            if (t_item.id == null) {
                show_event("error", "This virtual item cannot be renamed.");
                return;
            }
            actions.setRenamingItem({ id: t_item.id, type: t_type, name: t_item.name });
        },
        [actions.setRenamingItem, show_event],
    );

    return (
        <PageLayout>
            <div className="drive-page" onDragOver={drop_zone.handleDragOver}>
                {drop_zone.isDragging && (
                    <DragOverlay
                        path={scope.currentPath}
                        onDragOver={drop_zone.handleDragOver}
                        onDragLeave={drop_zone.handleDragLeave}
                        onDrop={drop_zone.handleDrop}
                    />
                )}

                <DriveBar
                    currentPath={scope.currentPath}
                    trail={listing.listing?.trail}
                    onNavigate={handleNavigate}
                    currentScope={scope.currentScope}
                    isAdmin={is_admin}
                    onSwitchScope={scope.switchScope}
                    viewMode={view_mode}
                    uploading={upload.uploading}
                    loading={listing.loading}
                    searchQuery={listing.searchQuery}
                    fileInputRef={upload.fileInputRef}
                    folderInputRef={upload.folderInputRef}
                    onSetViewMode={setViewMode}
                    onNewFolder={actions.openNewFolder}
                    onFileChange={upload.handleFileSelect}
                    onFolderChange={upload.handleFolderSelect}
                    onSearch={listing.setSearchQuery}
                    onRefresh={refresh}
                    sortBy={listing.sortBy}
                    sortOrder={listing.sortOrder}
                    onSort={listing.toggleSort}
                    capabilities={listing.listing?.capabilities}
                    encryptUploads={upload.encryptUploads}
                    onToggleEncrypt={upload.toggleEncrypt}
                />

                {actions.newFolder.show && (
                    <NewFolderPrompt
                        inputRef={actions.newFolderInputRef}
                        name={actions.newFolder.name}
                        creating={actions.newFolder.creating}
                        onChange={(t_name) => actions.setNewFolder((t_prev) => ({ ...t_prev, name: t_name }))}
                        onSubmit={actions.submitNewFolder}
                        onCancel={() => actions.setNewFolder((t_prev) => ({ ...t_prev, show: false }))}
                    />
                )}

                <div className="drive-content-area">
                    <div className="drive-main-scroll">
                        {listing.loading ? (
                            <LoadingState />
                        ) : listing.listing ? (
                            <DriveContent
                                listing={listing.listing}
                                viewMode={view_mode}
                                currentPage={listing.currentPage}
                                debouncedSearch={listing.debouncedSearch}
                                sortBy={listing.sortBy}
                                sortOrder={listing.sortOrder}
                                onSort={listing.toggleSort}
                                isSelected={selection.isSelected}
                                onToggleSelect={selection.toggle}
                                onFolderClick={handleFolderClick}
                                onFolderDownload={actions.handleFolderDownload}
                                onFileClick={actions.handleFileClick}
                                onDownloadDecompressed={actions.handleFileDownloadDecompressed}
                                onPreview={handlePreview}
                                onDelete={actions.handleDelete}
                                onRename={handleRenameOpen}
                                onInfo={actions.setInfoItem}
                                onPageChange={listing.setCurrentPage}
                                onMoveItems={actions.handleMoveItems}
                                onUploadNewVersion={actions.handleUploadNewVersion}
                                onIndexFile={canIndex ? handleIndexFile : undefined}
                            />
                        ) : null}
                    </div>
                </div>

                <SelectionBar
                    selectedCount={selection.selectedItems.length}
                    onClear={selection.clear}
                    onDelete={() => actions.handleBulkDelete(selection.selectedItems)}
                    onMove={() => show_event("info", "To move items, drag and drop them into a folder.")}
                    onCopy={() => setCopyModalOpen(true)}
                />

                <CopyToModal
                    isOpen={copy_modal_open}
                    itemCount={selection.selectedItems.length}
                    onClose={() => setCopyModalOpen(false)}
                    onConfirm={async ({ targetDomain: t_target_domain, newName: t_new_name }) => {
                        let ok = 0;
                        for (const item of selection.selectedItems) {
                            const res = await copyDriveItem({
                                source_id: Number(item.id),
                                type: item.type,
                                recursive: item.type === "folder",
                                target_domain: t_target_domain,
                                new_name: t_new_name,
                            });
                            if (!res.error) ok += 1;
                            else show_event("error", res.error);
                        }
                        if (ok > 0) {
                            show_event("success", `Copied ${ok} item(s)`);
                            selection.clear();
                            refresh();
                        }
                    }}
                />

                <RenameModal
                    isOpen={!!actions.renamingItem}
                    initialName={actions.renamingItem?.name ?? ""}
                    onClose={() => actions.setRenamingItem(null)}
                    onConfirm={actions.handleRenameConfirm}
                />

                <DetailsModal
                    item={actions.infoItem}
                    scope={scope.currentScope}
                    canWrite={listing.listing?.capabilities?.can_write !== false}
                    canDelete={listing.listing?.capabilities?.can_delete !== false}
                    onClose={handleCloseDetails}
                    onChanged={() => listing.fetchListing()}
                />

                <UploadProgressPanel items={upload.uploadItems} onClearCompleted={upload.clearCompletedUploads} />

                {preview_file ? (
                    <Suspense fallback={null}>
                        <FilePreviewModal
                            isOpen={!!preview_file}
                            file={preview_file}
                            currentScope={scope.currentScope}
                            onClose={() => setPreviewFile(null)}
                            onDownload={(t_file) => {
                                actions.handleFileClick(t_file);
                            }}
                        />
                    </Suspense>
                ) : null}
            </div>
        </PageLayout>
    );
}
