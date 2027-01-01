import { Lock } from "lucide-react";
import type { DriveFile } from "@sgrn/types";
import type { DriveItem, DriveMoveItem } from "@/pages/drive/types";
import type { DragEvent } from "react";
import { Highlight } from "../Highlight";
import { DriveFileIcon } from "../DriveFileIcon";
import { formatDate, formatFileSize, toFileMoveItem } from "./format";
import { FileListFileActions } from "./FileListFileActions";

interface FileListFileRowProps {
    file: DriveFile;
    searchQuery: string;
    isSelected: (item: DriveMoveItem) => boolean;
    onToggleSelection: (item: DriveMoveItem) => void;
    onFileClick: (file: DriveFile) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
    onPreview?: (file: DriveFile) => void;
    onDelete?: (item: DriveItem, type: "file" | "folder") => void;
    onRename?: (item: DriveItem, type: "file" | "folder") => void;
    onInfo?: (item: DriveItem, type: "file" | "folder") => void;
    onIndexFile?: (file: DriveFile) => void;
    canMove: boolean;
    onDragStart: (event: DragEvent<HTMLTableRowElement>, item: DriveMoveItem) => void;
    onDragEnd: () => void;
}

export function FileListFileRow({
    file: t_file,
    searchQuery: t_search_query,
    isSelected: t_is_selected,
    onToggleSelection: t_on_toggle_selection,
    onFileClick: t_on_file_click,
    onDownloadDecompressed: t_on_download_decompressed,
    onPreview: t_on_preview,
    onDelete: t_on_delete,
    onRename: t_on_rename,
    onInfo: t_on_info,
    onIndexFile: t_on_index_file,
    canMove: t_can_move,
    onDragStart: t_on_drag_start,
    onDragEnd: t_on_drag_end,
}: FileListFileRowProps) {
    const move_item = toFileMoveItem(t_file);
    // Keep the same stable selection key used by the original list implementation.
    const selected = t_is_selected({ id: t_file.id, type: "file" });

    return (
        <tr
            draggable={t_can_move}
            onDragStart={(t_event) => t_on_drag_start(t_event, move_item)}
            onDragEnd={t_on_drag_end}
            className={`group cursor-pointer transition-colors ${selected ? "active" : ""}`}
            onClick={() => t_on_file_click(t_file)}
            tabIndex={0}
            aria-selected={selected}
            onKeyDown={(t_event) => {
                // Only react when the row itself is focused, not a nested button.
                if (t_event.target !== t_event.currentTarget) return;
                if (t_event.key === "Enter" || t_event.key === " ") {
                    t_event.preventDefault();
                    t_on_file_click(t_file);
                }
            }}
        >
            <td className="text-center" onClick={(t_event) => t_event.stopPropagation()}>
                <input
                    type="checkbox"
                    checked={selected}
                    className="checkbox-industrial"
                    aria-label={`Select file ${t_file.name}`}
                    onChange={() => t_on_toggle_selection(move_item)}
                    onClick={(t_event) => t_event.stopPropagation()}
                />
            </td>
            <td>
                <DriveFileIcon extension={t_file.extension} variant="list" />
            </td>
            <td className="font-bold whitespace-nowrap">
                <div className="flex items-center gap-2">
                    <Highlight text={t_file.name} query={t_search_query} />
                    {t_file.is_encrypted && (
                        <span
                            className="inline-flex items-center gap-1 px-1.5 py-0.5 rounded text-[9px] font-mono font-semibold bg-amber-500/10 text-amber-500 border border-amber-500/20"
                            title={`Encrypted at rest (Key: ${t_file.key_id || "AES-256-GCM"})`}
                        >
                            <Lock size={10} className="stroke-[2.5]" />
                            <span>ENC</span>
                        </span>
                    )}
                </div>
            </td>
            <td className="text-[10px] font-mono text-muted-foreground uppercase tracking-wider">{t_file.extension || "DATA"}</td>
            <td className="font-mono text-[10px] text-muted-foreground">{formatFileSize(t_file.size)}</td>
            <td className="text-[10px] font-mono text-muted-foreground uppercase tracking-tighter">{formatDate(t_file.created_at)}</td>
            <td>
                <FileListFileActions
                    file={t_file}
                    onFileClick={t_on_file_click}
                    onDownloadDecompressed={t_on_download_decompressed}
                    onPreview={t_on_preview}
                    onDelete={t_on_delete}
                    onRename={t_on_rename}
                    onInfo={t_on_info}
                    onIndexFile={t_on_index_file}
                />
            </td>
        </tr>
    );
}
