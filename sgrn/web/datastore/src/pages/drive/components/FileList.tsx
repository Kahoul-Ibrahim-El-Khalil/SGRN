import { memo } from "react";
import { File as FileIcon } from "lucide-react";
import type { DriveFile, DriveFolder } from "@sgrn/types";
import type { DriveItem, DriveMoveItem } from "@/pages/drive/types";
import type { DriveSortKey, DriveSortOrder } from "@/pages/drive/api";
import { useFileListDragAndDrop } from "@/pages/drive/hooks/useFileListDragAndDrop";
import { FileListFileRow } from "@/pages/drive/components/file-list/FileListFileRow";
import { FileListFolderRow } from "@/pages/drive/components/file-list/FileListFolderRow";
import { FileListTableHeader } from "@/pages/drive/components/file-list/FileListTableHeader";

interface FileListProps {
    folders: DriveFolder[];
    files: DriveFile[];
    onFolderClick: (folder: DriveFolder) => void;
    onFolderDownload?: (folder: DriveFolder) => void;
    onFileClick: (file: DriveFile) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
    onPreview?: (file: DriveFile) => void;
    onDelete?: (item: DriveItem, type: "file" | "folder") => void;
    onRename?: (item: DriveItem, type: "file" | "folder") => void;
    onInfo?: (item: DriveItem, type: "file" | "folder") => void;
    onIndexFile?: (file: DriveFile) => void;
    isSelected: (item: DriveMoveItem) => boolean;
    onToggleSelection: (item: DriveMoveItem) => void;
    onMoveItems?: (items: DriveMoveItem[], targetId: number) => void;
    searchQuery?: string;
    sortBy?: DriveSortKey;
    sortOrder?: DriveSortOrder;
    onSort?: (key: DriveSortKey) => void;
}

export const FileList = memo(function FileList({
    folders: t_folders,
    files: t_files,
    onFolderClick: t_on_folder_click,
    onFolderDownload: t_on_folder_download,
    onFileClick: t_on_file_click,
    onDownloadDecompressed: t_on_download_decompressed,
    onPreview: t_on_preview,
    onDelete: t_on_delete,
    onRename: t_on_rename,
    onInfo: t_on_info,
    onIndexFile: t_on_index_file,
    isSelected: t_is_selected,
    onToggleSelection: t_on_toggle_selection,
    onMoveItems: t_on_move_items,
    searchQuery: t_search_query = "",
    sortBy: t_sort_by = "name",
    sortOrder: t_sort_order = "asc",
    onSort: t_on_sort,
}: FileListProps) {
    const can_move = Boolean(t_on_move_items);
    const {
        dragOverPath: drag_over_path,
        handleDragStart: handle_drag_start,
        handleDragEnd: handle_drag_end,
        handleFolderDragOver: handle_folder_drag_over,
        handleFolderDragLeave: handle_folder_drag_leave,
        handleFolderDrop: handle_folder_drop,
    } = useFileListDragAndDrop(t_on_move_items);

    const is_empty = t_folders.length === 0 && t_files.length === 0;
    if (is_empty) {
        return (
            <div className="drive-empty">
                <div className="p-8 border-2 border-dashed border-border/20 flex flex-col items-center gap-4">
                    <FileIcon size={48} strokeWidth={1} className="text-muted-foreground/20" />
                    <p className="text-[10px] font-black uppercase tracking-[0.3em]">Directory is empty</p>
                </div>
            </div>
        );
    }

    // Separators only earn their place when there are enough rows to need them.
    const show_separators = t_folders.length + t_files.length > 10;

    return (
        <div className="overflow-x-auto">
            <table className={`drive-list w-full${show_separators ? " drive-list--lined" : ""}`}>
                <FileListTableHeader sortBy={t_sort_by} sortOrder={t_sort_order} onSort={t_on_sort} />
                <tbody>
                    {t_folders.map((t_folder) => (
                        <FileListFolderRow
                            key={`folder-${t_folder.path}`}
                            folder={t_folder}
                            searchQuery={t_search_query}
                            isSelected={t_is_selected}
                            onToggleSelection={t_on_toggle_selection}
                            onFolderClick={t_on_folder_click}
                            onFolderDownload={t_on_folder_download}
                            onDelete={t_on_delete}
                            onRename={t_on_rename}
                            onInfo={t_on_info}
                            canMove={can_move}
                            isDragOver={drag_over_path === t_folder.path}
                            onDragStart={handle_drag_start}
                            onDragEnd={handle_drag_end}
                            onDragOver={handle_folder_drag_over}
                            onDragLeave={handle_folder_drag_leave}
                            onDrop={handle_folder_drop}
                        />
                    ))}
                    {t_files.map((t_file) => (
                        <FileListFileRow
                            key={`file-${t_file.id}`}
                            file={t_file}
                            searchQuery={t_search_query}
                            isSelected={t_is_selected}
                            onToggleSelection={t_on_toggle_selection}
                            onFileClick={t_on_file_click}
                            onDownloadDecompressed={t_on_download_decompressed}
                            onPreview={t_on_preview}
                            onDelete={t_on_delete}
                            onRename={t_on_rename}
                            onInfo={t_on_info}
                            onIndexFile={t_on_index_file}
                            canMove={can_move}
                            onDragStart={handle_drag_start}
                            onDragEnd={handle_drag_end}
                        />
                    ))}
                </tbody>
            </table>
        </div>
    );
});
