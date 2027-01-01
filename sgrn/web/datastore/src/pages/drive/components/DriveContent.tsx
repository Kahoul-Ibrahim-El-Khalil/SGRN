import type { DriveFile, DriveFolder } from "@sgrn/types";
import { FileGrid, type UploadNewVersionHandler } from "@/pages/drive/components/FileGrid";
import { FileList } from "@/pages/drive/components/FileList";
import type { DriveItem, DriveListing, DriveMoveItem, DriveItemType } from "@/pages/drive/types";
import type { DriveSortKey, DriveSortOrder } from "@/pages/drive/api";
import { PaginationControls } from "@/pages/drive/components/PaginationControls";

interface DriveContentProps {
    listing: DriveListing;
    viewMode: "grid" | "list";
    currentPage: number;
    debouncedSearch: string;
    sortBy: DriveSortKey;
    sortOrder: DriveSortOrder;
    onSort: (key: DriveSortKey) => void;
    isSelected: (item: DriveMoveItem) => boolean;
    onToggleSelect: (item: DriveMoveItem) => void;
    onFolderClick: (folder: DriveFolder) => void;
    onFolderDownload?: (folder: DriveFolder) => void;
    onFileClick: (file: DriveFile) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
    onPreview?: (file: DriveFile) => void;
    onDelete: (item: DriveItem, type: DriveItemType) => void;
    onRename: (item: DriveItem, type: DriveItemType) => void;
    onInfo: (item: DriveItem) => void;
    onPageChange: (page: number) => void;
    onMoveItems: (items: DriveMoveItem[], targetId: number) => void;
    onUploadNewVersion?: UploadNewVersionHandler;
    onIndexFile?: (file: DriveFile) => void;
}

export function DriveContent({
    listing: t_listing,
    viewMode: t_view_mode,
    currentPage: t_current_page,
    debouncedSearch: t_debounced_search,
    sortBy: t_sort_by,
    sortOrder: t_sort_order,
    onSort: t_on_sort,
    isSelected: t_is_selected,
    onToggleSelect: t_on_toggle_select,
    onFolderClick: t_on_folder_click,
    onFolderDownload: t_on_folder_download,
    onFileClick: t_on_file_click,
    onDownloadDecompressed: t_on_download_decompressed,
    onPreview: t_on_preview,
    onDelete: t_on_delete,
    onRename: t_on_rename,
    onInfo: t_on_info,
    onPageChange: t_on_page_change,
    onMoveItems: t_on_move_items,
    onUploadNewVersion: t_on_upload_new_version,
    onIndexFile: t_on_index_file,
}: DriveContentProps) {
    const canWrite = t_listing.capabilities?.can_write !== false;
    const canDelete = t_listing.capabilities?.can_delete !== false;
    const shared_props = {
        folders: t_listing.folders,
        files: t_listing.files,
        onFolderClick: t_on_folder_click,
        onFolderDownload: t_on_folder_download,
        onFileClick: t_on_file_click,
        onDownloadDecompressed: t_on_download_decompressed,
        onPreview: t_on_preview,
        onDelete: canDelete ? t_on_delete : undefined,
        onRename: canWrite ? t_on_rename : undefined,
        onInfo: t_on_info,
        isSelected: t_is_selected,
        onToggleSelection: t_on_toggle_select,
        onMoveItems: canWrite ? t_on_move_items : undefined,
        searchQuery: t_debounced_search,
        sortBy: t_sort_by,
        sortOrder: t_sort_order,
        onSort: t_on_sort,
    };

    return (
        <>
            {t_view_mode === "grid" ? (
                <FileGrid
                    {...shared_props}
                    onUploadNewVersion={canWrite ? t_on_upload_new_version : undefined}
                    onIndexFile={t_on_index_file}
                />
            ) : (
                <FileList {...shared_props} onIndexFile={t_on_index_file} />
            )}

            {t_listing.total_pages > 1 && (
                <PaginationControls
                    currentPage={t_current_page}
                    totalPages={t_listing.total_pages}
                    onPrev={() => t_on_page_change(Math.max(1, t_current_page - 1))}
                    onNext={() => t_on_page_change(Math.min(t_listing.total_pages, t_current_page + 1))}
                />
            )}
        </>
    );
}
