import { FolderPlus } from "lucide-react";
import type { DriveFolder } from "@sgrn/types";
import type { DriveItem, DriveMoveItem } from "@/pages/drive/types";
import { Highlight } from "../Highlight";
import type { DragEvent } from "react";
import { formatDate, formatFileSize, getFolderLabel, toFolderMoveItem } from "./format";
import { FileListFolderActions } from "./FileListFolderActions";

interface FileListFolderRowProps {
    folder: DriveFolder;
    searchQuery: string;
    isSelected: (item: DriveMoveItem) => boolean;
    onToggleSelection: (item: DriveMoveItem) => void;
    onFolderClick: (folder: DriveFolder) => void;
    onFolderDownload?: (folder: DriveFolder) => void;
    onDelete?: (item: DriveItem, type: "file" | "folder") => void;
    onRename?: (item: DriveItem, type: "file" | "folder") => void;
    onInfo?: (item: DriveItem, type: "file" | "folder") => void;
    canMove: boolean;
    isDragOver: boolean;
    onDragStart: (event: DragEvent<HTMLTableRowElement>, item: DriveMoveItem) => void;
    onDragEnd: () => void;
    onDragOver: (event: DragEvent<HTMLTableRowElement>, folder: DriveFolder) => void;
    onDragLeave: (event: DragEvent<HTMLTableRowElement>, path: string) => void;
    onDrop: (event: DragEvent<HTMLTableRowElement>, folder: DriveFolder) => void;
}

export function FileListFolderRow({
    folder: t_folder,
    searchQuery: t_search_query,
    isSelected: t_is_selected,
    onToggleSelection: t_on_toggle_selection,
    onFolderClick: t_on_folder_click,
    onFolderDownload: t_on_folder_download,
    onDelete: t_on_delete,
    onRename: t_on_rename,
    onInfo: t_on_info,
    canMove: t_can_move,
    isDragOver: t_is_drag_over,
    onDragStart: t_on_drag_start,
    onDragEnd: t_on_drag_end,
    onDragOver: t_on_drag_over,
    onDragLeave: t_on_drag_leave,
    onDrop: t_on_drop,
}: FileListFolderRowProps) {
    const move_item = toFolderMoveItem(t_folder);
    const selected = move_item !== null && t_is_selected(move_item);
    const label = getFolderLabel(t_folder);
    const can_select = move_item !== null;

    return (
        <tr
            draggable={can_select && t_can_move}
            onDragStart={move_item ? (t_event) => t_on_drag_start(t_event, move_item) : undefined}
            onDragEnd={t_on_drag_end}
            onDragOver={(t_event) => t_on_drag_over(t_event, t_folder)}
            onDragLeave={(t_event) => t_on_drag_leave(t_event, t_folder.path)}
            onDrop={(t_event) => t_on_drop(t_event, t_folder)}
            className={`group cursor-pointer transition-colors ${selected ? "active" : ""} ${t_is_drag_over ? "drop-target" : ""}`}
            onClick={() => t_on_folder_click(t_folder)}
            tabIndex={0}
            aria-selected={selected}
            onKeyDown={(t_event) => {
                // Only react when the row itself is focused, not a nested button.
                if (t_event.target !== t_event.currentTarget) return;
                if (t_event.key === "Enter" || t_event.key === " ") {
                    t_event.preventDefault();
                    t_on_folder_click(t_folder);
                }
            }}
        >
            <td className="text-center" onClick={(t_event) => t_event.stopPropagation()}>
                {move_item !== null && (
                    <input
                        type="checkbox"
                        checked={selected}
                        className="checkbox-industrial"
                        aria-label={`Select folder ${label}`}
                        onChange={() => t_on_toggle_selection(move_item)}
                        onClick={(t_event) => t_event.stopPropagation()}
                    />
                )}
            </td>
            <td>
                <FolderPlus size={16} className={t_folder.token ? "text-amber-500" : "text-primary"} />
            </td>
            <td className="font-bold whitespace-nowrap">
                <Highlight text={label} query={t_search_query} />
            </td>
            <td className="text-[10px] font-mono text-muted-foreground uppercase tracking-wider">
                {t_folder.token ? "SERVICE" : "FOLDER"}
            </td>
            <td className="font-mono text-[10px] text-muted-foreground">
                {typeof t_folder.virtual_size === "number" ? formatFileSize(t_folder.virtual_size) : "--"}
            </td>
            <td className="text-[10px] font-mono text-muted-foreground uppercase tracking-tighter">
                {t_folder.token
                    ? "INFRASTRUCTURE"
                    : formatDate("created_at" in t_folder && typeof t_folder.created_at === "string" ? t_folder.created_at : "")}
            </td>
            <td>
                {can_select && (
                    <FileListFolderActions
                        folder={t_folder}
                        onFolderDownload={t_on_folder_download}
                        onInfo={t_on_info}
                        onRename={t_on_rename}
                        onDelete={t_on_delete}
                    />
                )}
            </td>
        </tr>
    );
}
