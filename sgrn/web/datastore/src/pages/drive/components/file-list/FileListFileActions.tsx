import { DatabaseZap, Download, Edit3, Eye, Info, Trash2 } from "lucide-react";
import type { DriveFile } from "@sgrn/types";
import type { DriveItem } from "@/pages/drive/types";
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuTrigger } from "@/components/ui/dropdown-menu";
import { FileListRowActionButton } from "./FileListRowActionButton";

interface FileListFileActionsProps {
    file: DriveFile;
    onFileClick: (file: DriveFile) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
    onPreview?: (file: DriveFile) => void;
    onDelete?: (item: DriveItem, type: "file" | "folder") => void;
    onRename?: (item: DriveItem, type: "file" | "folder") => void;
    onInfo?: (item: DriveItem, type: "file" | "folder") => void;
    onIndexFile?: (file: DriveFile) => void;
}

export function FileListFileActions({
    file: t_file,
    onFileClick: t_on_file_click,
    onDownloadDecompressed: t_on_download_decompressed,
    onPreview: t_on_preview,
    onDelete: t_on_delete,
    onRename: t_on_rename,
    onInfo: t_on_info,
    onIndexFile: t_on_index_file,
}: FileListFileActionsProps) {
    const has_decompressed_download = t_file.name.endsWith(".zst") && t_on_download_decompressed !== undefined;

    return (
        <div className="drive-row-actions opacity-0 group-hover:opacity-100 transition-opacity">
            {t_on_preview && <FileListRowActionButton icon={Eye} label="Preview" onClick={() => t_on_preview(t_file)} />}
            {t_on_info && (
                <FileListRowActionButton
                    icon={Info}
                    label={`File information for ${t_file.name}`}
                    onClick={() => t_on_info(t_file, "file")}
                />
            )}
            {t_on_rename && (
                <FileListRowActionButton icon={Edit3} label={`Rename ${t_file.name}`} onClick={() => t_on_rename(t_file, "file")} />
            )}
            {t_on_index_file && (
                <FileListRowActionButton icon={DatabaseZap} label={`Index ${t_file.name}`} onClick={() => t_on_index_file(t_file)} />
            )}

            {has_decompressed_download ? (
                <div onClick={(t_event) => t_event.stopPropagation()}>
                    <DropdownMenu>
                        <DropdownMenuTrigger asChild>
                            <button
                                type="button"
                                className="drive-row-btn"
                                title="Download options"
                                aria-label={`Download options for ${t_file.name}`}
                            >
                                <Download size={12} />
                            </button>
                        </DropdownMenuTrigger>
                        <DropdownMenuContent align="end" className="w-48 bg-popover border-border text-popover-foreground shadow-xl">
                            <DropdownMenuItem
                                className="cursor-pointer hover:bg-white/10 focus:bg-white/10 py-2"
                                onClick={() => t_on_download_decompressed?.(t_file)}
                            >
                                Download Decompressed
                            </DropdownMenuItem>
                            <DropdownMenuItem
                                className="cursor-pointer hover:bg-white/10 focus:bg-white/10 py-2"
                                onClick={() => t_on_file_click(t_file)}
                            >
                                Download Original (.zst)
                            </DropdownMenuItem>
                        </DropdownMenuContent>
                    </DropdownMenu>
                </div>
            ) : (
                <FileListRowActionButton icon={Download} label={`Download ${t_file.name}`} onClick={() => t_on_file_click(t_file)} />
            )}
            {t_on_delete && (
                <FileListRowActionButton icon={Trash2} label={`Delete ${t_file.name}`} danger onClick={() => t_on_delete(t_file, "file")} />
            )}
        </div>
    );
}
