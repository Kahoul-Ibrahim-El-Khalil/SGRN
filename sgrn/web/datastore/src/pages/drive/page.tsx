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

import { useState, useCallback, useEffect, useRef, lazy, Suspense } from "react";
import { Loader2, Upload } from "lucide-react";
import { PageLayout } from "@/components/PageLayout";
import { DriveBar } from "@/pages/drive/components/DriveBar";
import { useDriveUpload } from "@/pages/drive/hooks/useDriveUpload";
import { useDriveActions, getDriveItemKey } from "@/pages/drive/hooks/useDriveActions";
import { DriveContent } from "@/pages/drive/components/DriveContent";
import { NewFolderPrompt } from "@/pages/drive/components/NewFolderPrompt";
import { listDirectory, copyDriveItem, type StorageScope, type DriveSortKey, type DriveSortOrder } from "@/pages/drive/api";
import { toDisplayDrivePath } from "@/pages/drive/pathDisplay";
import { RenameModal } from "@/pages/drive/components/RenameModal";
import { CopyToModal } from "@/pages/drive/components/CopyToModal";
import { DetailsModal } from "@/pages/drive/components/DetailsModal";
import { SelectionBar } from "@/pages/drive/components/SelectionBar";
const FilePreviewModal = lazy(() => import("@/pages/drive/components/FilePreviewModal").then((m) => ({ default: m.FilePreviewModal })));
import { UploadProgressPanel } from "@/pages/drive/components/UploadProgressPanel";
import { useEvent } from "@/contexts/EventContext";
import { useAuth } from "@/contexts/AuthContext";
import type { DriveListing, DriveMoveItem } from "@/pages/drive/types";
import { isError, type DriveFolder, type DriveFile } from "@sgrn/types";
import { indexFile } from "@/backend/api/indexing";

// ─── helpers ────────────────────────────────────────────────────────────────

const PAGE_SIZE = 20;

function isAdminRole(role: unknown): boolean {
    if (role === "admin") return true;
    return typeof role === "object" && role !== null && "name" in role && role.name === "admin";
}

function createEmptyListing(path: string): DriveListing {
    return {
        path,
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

/** Manages the active storage scope and current path. */
function useDriveScope() {
    const [currentScope, setCurrentScope] = useState<StorageScope>("personal");
    const [currentPath, setCurrentPath] = useState("/");

    // The root of every non-personal scope is a namespace listing (domains,
    // users, services), not a real folder, so nothing can be created there.
    const isNamespaceRoot = currentScope !== "personal" && currentPath === "/";

    const switchScope = useCallback((scope: StorageScope) => {
        setCurrentScope(scope);
        setCurrentPath("/");
    }, []);

    const navigate = useCallback((path: string) => {
        setCurrentPath(path);
    }, []);

    return { currentScope, currentPath, isNamespaceRoot, switchScope, navigate };
}

/** Handles fetching the directory listing with search and pagination. */
function useDriveListing(currentPath: string, currentScope: StorageScope, showEvent: ReturnType<typeof useEvent>["showEvent"]) {
    const [listing, setListing] = useState<DriveListing | null>(null);
    const [loading, setLoading] = useState(false);
    const [currentPage, setCurrentPage] = useState(1);
    const [searchQuery, setSearchQuery] = useState("");
    const [debouncedSearch, setDebouncedSearch] = useState("");
    const [sortBy, setSortBy] = useState<DriveSortKey>("name");
    const [sortOrder, setSortOrder] = useState<DriveSortOrder>("asc");
    const [initialized, setInitialized] = useState(false);
    const requestGeneration = useRef(0);

    // reset page when path / scope / ordering change
    useEffect(() => {
        setCurrentPage(1);
    }, [currentPath, currentScope, sortBy, sortOrder]);

    // debounce search input
    useEffect(() => {
        const t = setTimeout(() => {
            setDebouncedSearch(searchQuery);
            setCurrentPage(1);
        }, 300);
        return () => clearTimeout(t);
    }, [searchQuery]);

    const fetchListing = useCallback(
        async (
            path = currentPath,
            scope = currentScope,
            page = currentPage,
            search = debouncedSearch,
            sort = sortBy,
            order = sortOrder,
        ) => {
            const generation = ++requestGeneration.current;
            setLoading(true);

            try {
                const result = await listDirectory(path, scope, page, PAGE_SIZE, search, sort, order);
                // Navigation/search can start another request before this one finishes.
                // Ignore stale responses so an older directory never replaces the active one.
                if (generation !== requestGeneration.current) return null;

                if (isError(result)) {
                    showEvent("error", result.error);
                    setListing(createEmptyListing(path));
                    return null;
                }

                setListing(result.data);
                return result.data;
            } catch (error: unknown) {
                if (generation === requestGeneration.current) {
                    const message = error instanceof Error ? error.message : String(error);
                    showEvent("error", `Failed to load directory: ${message}`);
                    setListing(createEmptyListing(path));
                }
                return null;
            } finally {
                if (generation === requestGeneration.current) setLoading(false);
            }
        },
        [currentPath, currentScope, currentPage, debouncedSearch, sortBy, sortOrder, showEvent],
    );

    // Invalidate outstanding requests when the Drive page unmounts.
    useEffect(
        () => () => {
            requestGeneration.current += 1;
        },
        [],
    );

    // initial + reactive fetch
    useEffect(() => {
        if (!initialized) return;
        fetchListing(currentPath, currentScope, currentPage, debouncedSearch, sortBy, sortOrder);
    }, [initialized, currentPath, currentScope, currentPage, debouncedSearch, sortBy, sortOrder, fetchListing]);

    /** Clicking an active column flips direction; a new column starts ascending. */
    const toggleSort = useCallback(
        (key: DriveSortKey) => {
            // Keep the updater pure: never call setSortOrder from inside the
            // setSortBy updater (StrictMode double-invokes updaters, which would
            // flip the direction twice and cancel the toggle out).
            if (key === sortBy) {
                setSortOrder((o) => (o === "asc" ? "desc" : "asc"));
            } else {
                setSortBy(key);
                setSortOrder("asc");
            }
        },
        [sortBy],
    );

    return {
        listing,
        loading,
        currentPage,
        searchQuery,
        debouncedSearch,
        sortBy,
        sortOrder,
        toggleSort,
        setCurrentPage,
        setSearchQuery,
        fetchListing,
        setInitialized,
    };
}

/** Manages multi-item selection. */
function useDriveSelection() {
    const [selectedItems, setSelectedItems] = useState<DriveMoveItem[]>([]);

    const clear = useCallback(() => setSelectedItems([]), []);

    const isSelected = useCallback(
        (item: DriveMoveItem) => selectedItems.some((s) => s.id === item.id && s.type === item.type),
        [selectedItems],
    );

    const toggle = useCallback((item: DriveMoveItem) => {
        setSelectedItems((prev) => {
            const key = getDriveItemKey(item);
            const exists = prev.some((s) => getDriveItemKey(s) === key);
            return exists ? prev.filter((s) => getDriveItemKey(s) !== key) : [...prev, item];
        });
    }, []);

    return { selectedItems, clear, isSelected, toggle };
}

/** Handles single-file and folder (batch) uploads. */
function useFileDropZone(onFiles: (files: File[]) => void | Promise<void>) {
    const [isDragging, setIsDragging] = useState(false);

    const handleDragOver = useCallback((e: React.DragEvent) => {
        if (e.dataTransfer.types.includes("Files")) {
            e.preventDefault();
            e.stopPropagation();
            setIsDragging(true);
        }
    }, []);

    const handleDragLeave = useCallback((e: React.DragEvent) => {
        e.preventDefault();
        e.stopPropagation();
        setIsDragging(false);
    }, []);

    const handleDrop = useCallback(
        async (e: React.DragEvent) => {
            if (e.dataTransfer.types.includes("Files")) {
                e.preventDefault();
                e.stopPropagation();
                setIsDragging(false);

                if (e.dataTransfer.files && e.dataTransfer.files.length > 0) {
                    const filesList = Array.from(e.dataTransfer.files);
                    await onFiles(filesList);
                }
            }
        },
        [onFiles],
    );

    return { isDragging, handleDragOver, handleDragLeave, handleDrop };
}

function DragOverlay({
    path,
    onDragOver,
    onDragLeave,
    onDrop,
}: {
    path: string;
    onDragOver: (e: React.DragEvent) => void;
    onDragLeave: (e: React.DragEvent) => void;
    onDrop: (e: React.DragEvent) => void;
}) {
    return (
        <div className="drive-drag-overlay" onDragOver={onDragOver} onDragLeave={onDragLeave} onDrop={onDrop}>
            <div className="drive-drag-overlay-card">
                <Upload size={40} className="drive-drag-overlay-icon" />
                <h3 className="drive-drag-overlay-title">Drop files to upload</h3>
                <p className="drive-drag-overlay-subtitle">
                    Your files will be preserved within <span className="drive-drag-overlay-path">{toDisplayDrivePath(path)}</span>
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
    const { showEvent } = useEvent();
    const { user } = useAuth();

    const [viewMode, setViewMode] = useState<"grid" | "list">("grid");

    const isAdmin = isAdminRole(user?.role);
    const adminLevel = user?.is_platform_admin ? 3 : (user?.admin_level ?? 0);
    const canIndex = isAdmin || adminLevel >= 2 || user?.can_index === true || user?.can_write_personal === true;
    const handleIndexFile = useCallback(
        async (file: DriveFile) => {
            const result = await indexFile(file.id, true);
            if (result.error) {
                showEvent("error", result.error);
                return;
            }
            showEvent("success", `Indexed ${file.name}`);
        },
        [showEvent],
    );
    const [previewFile, setPreviewFile] = useState<DriveFile | null>(null);
    const [copyModalOpen, setCopyModalOpen] = useState(false);

    // hooks
    const scope = useDriveScope();
    const listing = useDriveListing(scope.currentPath, scope.currentScope, showEvent);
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
        showEvent,
    );

    const actions = useDriveActions(
        scope.currentPath,
        scope.currentScope,
        refresh,
        selection.clear,
        showEvent,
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
            actions.setNewFolder((prev) => ({ ...prev, show: false }));
        }
    }, [scope.isNamespaceRoot, actions.newFolder.show]); // eslint-disable-line react-hooks/exhaustive-deps

    const dropZone = useFileDropZone(upload.uploadFilesDirect);

    const handleNavigate = useCallback(
        (path: string) => {
            scope.navigate(path);
            selection.clear();
            actions.setInfoItem(null);
        },
        [scope.navigate, selection.clear, actions.setInfoItem],
    );

    // Stable identities so the memoized DriveContent/FileList can skip
    // re-rendering when only transient state (e.g. upload progress) changes.
    const handleFolderClick = useCallback((folder: DriveFolder) => scope.navigate(folder.path), [scope.navigate]);
    const handlePreview = useCallback((file: DriveFile) => setPreviewFile(file), []);
    const handleCloseDetails = useCallback(() => actions.setInfoItem(null), [actions.setInfoItem]);

    const handleRenameOpen = useCallback(
        (item: DriveFolder | DriveFile, type: "file" | "folder") => {
            if (item.id == null) {
                showEvent("error", "This virtual item cannot be renamed.");
                return;
            }
            actions.setRenamingItem({ id: item.id, type, name: item.name });
        },
        [actions.setRenamingItem, showEvent],
    );

    return (
        <PageLayout>
            <div className="drive-page" onDragOver={dropZone.handleDragOver}>
                {dropZone.isDragging && (
                    <DragOverlay
                        path={scope.currentPath}
                        onDragOver={dropZone.handleDragOver}
                        onDragLeave={dropZone.handleDragLeave}
                        onDrop={dropZone.handleDrop}
                    />
                )}

                <DriveBar
                    currentPath={scope.currentPath}
                    trail={listing.listing?.trail}
                    onNavigate={handleNavigate}
                    currentScope={scope.currentScope}
                    isAdmin={isAdmin}
                    onSwitchScope={scope.switchScope}
                    viewMode={viewMode}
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
                        onChange={(name) => actions.setNewFolder((prev) => ({ ...prev, name }))}
                        onSubmit={actions.submitNewFolder}
                        onCancel={() => actions.setNewFolder((prev) => ({ ...prev, show: false }))}
                    />
                )}

                <div className="drive-content-area">
                    <div className="drive-main-scroll">
                        {listing.loading ? (
                            <LoadingState />
                        ) : listing.listing ? (
                            <DriveContent
                                listing={listing.listing}
                                viewMode={viewMode}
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
                    onMove={() => showEvent("info", "To move items, drag and drop them into a folder.")}
                    onCopy={() => setCopyModalOpen(true)}
                />

                <CopyToModal
                    isOpen={copyModalOpen}
                    itemCount={selection.selectedItems.length}
                    onClose={() => setCopyModalOpen(false)}
                    onConfirm={async ({ targetDomain, newName }) => {
                        let ok = 0;
                        for (const item of selection.selectedItems) {
                            const res = await copyDriveItem({
                                source_id: Number(item.id),
                                type: item.type,
                                recursive: item.type === "folder",
                                target_domain: targetDomain,
                                new_name: newName,
                            });
                            if (!res.error) ok += 1;
                            else showEvent("error", res.error);
                        }
                        if (ok > 0) {
                            showEvent("success", `Copied ${ok} item(s)`);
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

                {previewFile ? (
                    <Suspense fallback={null}>
                        <FilePreviewModal
                            isOpen={!!previewFile}
                            file={previewFile}
                            currentScope={scope.currentScope}
                            onClose={() => setPreviewFile(null)}
                            onDownload={(file) => {
                                actions.handleFileClick(file);
                            }}
                        />
                    </Suspense>
                ) : null}
            </div>
        </PageLayout>
    );
}
