// @/pages/drive/components/FileGrid.tsx

import React, { useRef, useState } from "react";
import {
    Archive,
    DatabaseZap,
    Download,
    Edit3,
    Eye,
    File as FileIcon,
    FileCode,
    FileImage,
    FileSpreadsheet,
    FileText,
    Folder,
    History,
    Info,
    Loader2,
    Lock,
    Music,
    Trash2,
    Video,
} from "lucide-react";
import type { LucideIcon } from "lucide-react";
import type { DriveFile, DriveFolder } from "@sgrn/types";
import type { DriveMoveItem } from "@/pages/drive/types";
import type { DriveSortKey, DriveSortOrder } from "@/pages/drive/api";
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuTrigger } from "@/components/ui/dropdown-menu";
import { Highlight } from "./Highlight";

export type DriveGridItem = DriveFile | DriveFolder;
export type DriveGridItemType = "file" | "folder";

/**
 * The grid delegates the actual upload to its owner. This keeps API concerns
 * (scope, progress reporting, cache invalidation, and refresh) out of a visual
 * component while still allowing a file card to offer "Upload new version".
 */
export type UploadNewVersionHandler = (
    existingFile: DriveFile,
    replacementFile: File,
    onProgress?: (percent: number) => void,
) => void | Promise<void>;

export interface FileGridProps {
    folders: DriveFolder[];
    files: DriveFile[];
    onFolderClick: (folder: DriveFolder) => void;
    onFolderDownload?: (folder: DriveFolder) => void;
    onFileClick: (file: DriveFile) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
    onPreview?: (file: DriveFile) => void;
    onDelete?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onRename?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onInfo?: (item: DriveGridItem, type: DriveGridItemType) => void;
    isSelected: (item: DriveMoveItem) => boolean;
    onToggleSelection: (item: DriveMoveItem) => void;
    onMoveItems?: (items: DriveMoveItem[], targetId: number) => void;
    onUploadNewVersion?: UploadNewVersionHandler;
    onIndexFile?: (file: DriveFile) => void;
    searchQuery?: string;
    /** Grid tiles have no column headers; sorting is driven from the DriveBar dropdown. */
    sortBy?: DriveSortKey;
    sortOrder?: DriveSortOrder;
    onSort?: (key: DriveSortKey) => void;
}

type FileIconConfig = {
    Icon: LucideIcon;
    className: string;
};

const FILE_ICON_BY_EXTENSION: Readonly<Record<string, FileIconConfig>> = {
    jpg: { Icon: FileImage, className: "file-grid-icon--image" },
    jpeg: { Icon: FileImage, className: "file-grid-icon--image" },
    png: { Icon: FileImage, className: "file-grid-icon--image" },
    gif: { Icon: FileImage, className: "file-grid-icon--image" },
    webp: { Icon: FileImage, className: "file-grid-icon--image" },
    svg: { Icon: FileImage, className: "file-grid-icon--image" },
    bmp: { Icon: FileImage, className: "file-grid-icon--image" },
    ico: { Icon: FileImage, className: "file-grid-icon--image" },

    js: { Icon: FileCode, className: "file-grid-icon--code" },
    ts: { Icon: FileCode, className: "file-grid-icon--code" },
    tsx: { Icon: FileCode, className: "file-grid-icon--code" },
    jsx: { Icon: FileCode, className: "file-grid-icon--code" },
    py: { Icon: FileCode, className: "file-grid-icon--code" },
    cpp: { Icon: FileCode, className: "file-grid-icon--code" },
    c: { Icon: FileCode, className: "file-grid-icon--code" },
    h: { Icon: FileCode, className: "file-grid-icon--code" },
    hpp: { Icon: FileCode, className: "file-grid-icon--code" },
    css: { Icon: FileCode, className: "file-grid-icon--code" },
    html: { Icon: FileCode, className: "file-grid-icon--code" },
    json: { Icon: FileCode, className: "file-grid-icon--code" },
    xml: { Icon: FileCode, className: "file-grid-icon--code" },
    yaml: { Icon: FileCode, className: "file-grid-icon--code" },
    yml: { Icon: FileCode, className: "file-grid-icon--code" },

    csv: { Icon: FileSpreadsheet, className: "file-grid-icon--sheet" },
    xls: { Icon: FileSpreadsheet, className: "file-grid-icon--sheet" },
    xlsx: { Icon: FileSpreadsheet, className: "file-grid-icon--sheet" },
    ods: { Icon: FileSpreadsheet, className: "file-grid-icon--sheet" },

    mp3: { Icon: Music, className: "file-grid-icon--audio" },
    wav: { Icon: Music, className: "file-grid-icon--audio" },
    ogg: { Icon: Music, className: "file-grid-icon--audio" },
    flac: { Icon: Music, className: "file-grid-icon--audio" },
    aac: { Icon: Music, className: "file-grid-icon--audio" },
    m4a: { Icon: Music, className: "file-grid-icon--audio" },

    mp4: { Icon: Video, className: "file-grid-icon--video" },
    avi: { Icon: Video, className: "file-grid-icon--video" },
    mkv: { Icon: Video, className: "file-grid-icon--video" },
    mov: { Icon: Video, className: "file-grid-icon--video" },
    wmv: { Icon: Video, className: "file-grid-icon--video" },
    webm: { Icon: Video, className: "file-grid-icon--video" },

    zip: { Icon: Archive, className: "file-grid-icon--archive" },
    rar: { Icon: Archive, className: "file-grid-icon--archive" },
    "7z": { Icon: Archive, className: "file-grid-icon--archive" },
    tar: { Icon: Archive, className: "file-grid-icon--archive" },
    gz: { Icon: Archive, className: "file-grid-icon--archive" },
    bz2: { Icon: Archive, className: "file-grid-icon--archive" },
    xz: { Icon: Archive, className: "file-grid-icon--archive" },
    zst: { Icon: Archive, className: "file-grid-icon--archive" },
    pdf: { Icon: FileText, className: "file-grid-icon--pdf" },
};

const DEFAULT_FILE_ICON: FileIconConfig = {
    Icon: FileIcon,
    className: "file-grid-icon--generic",
};

function formatFileSize(t_bytes: number): string {
    if (!Number.isFinite(t_bytes) || t_bytes <= 0) return "0 B";

    const units = ["B", "KB", "MB", "GB", "TB"] as const;
    const unit_index = Math.min(Math.floor(Math.log(t_bytes) / Math.log(1024)), units.length - 1);
    const value = t_bytes / 1024 ** unit_index;

    return `${value.toFixed(unit_index === 0 ? 0 : 1)} ${units[unit_index]}`;
}

function getFileIcon(t_extension: string): React.ReactElement {
    const normalized_extension = t_extension.toLowerCase().replace(/^\./, "");
    const { Icon, className: class_name } = FILE_ICON_BY_EXTENSION[normalized_extension] ?? DEFAULT_FILE_ICON;

    return <Icon size={20} className={`file-grid-icon ${class_name}`} />;
}

function getFolderLabel(t_folder: DriveFolder): string {
    return t_folder.display_name || t_folder.name;
}

function toFolderMoveItem(t_folder: DriveFolder): DriveMoveItem | null {
    if (t_folder.id == null) return null;

    return {
        id: t_folder.id,
        type: "folder",
        source_path: t_folder.path,
        name: getFolderLabel(t_folder),
    };
}

function toFileMoveItem(t_file: DriveFile): DriveMoveItem {
    return {
        id: t_file.id,
        type: "file",
        source_path: t_file.path,
        name: t_file.name,
    };
}

/** Validate data read from DataTransfer before treating it as an internal item. */
function isDriveMoveItem(t_value: unknown): t_value is DriveMoveItem {
    if (typeof t_value !== "object" || t_value === null) return false;

    const candidate = t_value as Record<string, unknown>;
    return (
        (candidate.type === "file" || candidate.type === "folder") &&
        typeof candidate.id === "number" &&
        Number.isFinite(candidate.id) &&
        typeof candidate.source_path === "string" &&
        typeof candidate.name === "string"
    );
}

function handleDragStart(t_event: React.DragEvent<HTMLElement>, t_item: DriveMoveItem): void {
    t_event.dataTransfer.setData("application/json", JSON.stringify(t_item));
    t_event.dataTransfer.effectAllowed = "move";
}

function FileGridEmptyState(): React.ReactElement {
    return (
        <div className="drive-empty">
            <FileIcon size={48} strokeWidth={1} className="drive-empty-icon" />
            <p className="drive-empty-label">Directory is empty</p>
        </div>
    );
}

interface CardActionButtonProps {
    icon: LucideIcon;
    label: string;
    onClick: () => void;
    danger?: boolean;
}

function CardActionButton({
    icon: Icon,
    label: t_label,
    onClick: t_on_click,
    danger: t_danger = false,
}: CardActionButtonProps): React.ReactElement {
    return (
        <button
            type="button"
            className={`file-card-action-btn${t_danger ? " file-card-action-btn--danger" : ""}`}
            title={t_label}
            aria-label={t_label}
            onClick={(t_event) => {
                t_event.stopPropagation();
                t_on_click();
            }}
        >
            <Icon size={11} />
        </button>
    );
}

interface FolderCardProps {
    folder: DriveFolder;
    selected: boolean;
    dragOver: boolean;
    searchQuery: string;
    onFolderClick: (folder: DriveFolder) => void;
    onFolderDownload?: (folder: DriveFolder) => void;
    onInfo?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onRename?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onDelete?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onToggleSelection: (item: DriveMoveItem) => void;
    onMoveItems?: (items: DriveMoveItem[], targetId: number) => void;
    onDrop: (event: React.DragEvent<HTMLDivElement>, folder: DriveFolder) => void;
    setDragOverPath: React.Dispatch<React.SetStateAction<DriveFolder["path"] | null>>;
}

function FolderCard({
    folder: t_folder,
    selected: t_selected,
    dragOver: t_drag_over,
    searchQuery: t_search_query,
    onFolderClick: t_on_folder_click,
    onFolderDownload: t_on_folder_download,
    onInfo: t_on_info,
    onRename: t_on_rename,
    onDelete: t_on_delete,
    onToggleSelection: t_on_toggle_selection,
    onMoveItems: t_on_move_items,
    onDrop: t_on_drop,
    setDragOverPath: t_set_drag_over_path,
}: FolderCardProps): React.ReactElement {
    const move_item = toFolderMoveItem(t_folder);
    const can_move = move_item !== null && t_on_move_items !== undefined;

    return (
        <div
            className={`file-card group${t_selected ? " file-card--selected" : ""}${t_drag_over ? " file-card--drag-over" : ""}`}
            draggable={can_move}
            onClick={() => t_on_folder_click(t_folder)}
            onDragStart={(t_event) => {
                if (move_item && can_move) handleDragStart(t_event, move_item);
            }}
            onDragOver={(t_event) => {
                if (!t_on_move_items || t_folder.id == null) return;
                t_event.preventDefault();
                t_event.dataTransfer.dropEffect = "move";
                t_set_drag_over_path(t_folder.path);
            }}
            onDragLeave={(t_event) => {
                const next_target = t_event.relatedTarget;
                if (next_target instanceof Node && t_event.currentTarget.contains(next_target)) {
                    return;
                }
                t_set_drag_over_path((t_current_path) => (t_current_path === t_folder.path ? null : t_current_path));
            }}
            onDragEnd={() => t_set_drag_over_path(null)}
            onDrop={(t_event) => t_on_drop(t_event, t_folder)}
        >
            <div className="file-card-top">
                <div className="file-card-icon-wrap">
                    <Folder
                        className={t_folder.token ? "file-grid-icon file-grid-icon--service" : "file-grid-icon file-grid-icon--folder"}
                        size={20}
                    />
                </div>
                {move_item && (
                    <div className="file-card-check">
                        <input
                            type="checkbox"
                            checked={t_selected}
                            aria-label={`Select folder ${getFolderLabel(t_folder)}`}
                            className="checkbox-industrial"
                            onChange={() => t_on_toggle_selection(move_item)}
                            onClick={(t_event) => t_event.stopPropagation()}
                        />
                    </div>
                )}
            </div>

            <div className="file-card-body">
                <div className="file-card-name">
                    <Highlight text={getFolderLabel(t_folder)} query={t_search_query} />
                </div>
                <div className="file-card-type">{t_folder.token ? "INFRASTRUCTURE" : "DIRECTORY"}</div>
            </div>

            <div className="file-card-actions" onClick={(t_event) => t_event.stopPropagation()}>
                {t_folder.id != null && t_on_folder_download && (
                    <CardActionButton icon={Download} label="Download folder" onClick={() => t_on_folder_download(t_folder)} />
                )}
                {t_folder.id != null && t_on_info && (
                    <CardActionButton icon={Info} label="Folder information" onClick={() => t_on_info(t_folder, "folder")} />
                )}
                {t_folder.id != null && t_on_rename && (
                    <CardActionButton icon={Edit3} label="Rename folder" onClick={() => t_on_rename(t_folder, "folder")} />
                )}
                {t_folder.id != null && t_on_delete && (
                    <CardActionButton icon={Trash2} label="Delete folder" danger onClick={() => t_on_delete(t_folder, "folder")} />
                )}
            </div>
        </div>
    );
}

interface UploadVersionButtonProps {
    file: DriveFile;
    onUploadNewVersion: UploadNewVersionHandler;
}

type UploadStatus = "idle" | "uploading" | "success" | "error";

function UploadVersionButton({ file: t_file, onUploadNewVersion: t_on_upload_new_version }: UploadVersionButtonProps): React.ReactElement {
    const input_ref = useRef<HTMLInputElement>(null);
    const [status, setStatus] = useState<UploadStatus>("idle");
    const [error_message, setErrorMessage] = useState<string | null>(null);

    const handleFileChange = async (t_event: React.ChangeEvent<HTMLInputElement>): Promise<void> => {
        const replacement_file = t_event.currentTarget.files?.[0];
        // Reset so selecting the same local file again triggers onChange.
        t_event.currentTarget.value = "";
        if (!replacement_file) return;

        setStatus("uploading");
        setErrorMessage(null);

        try {
            await t_on_upload_new_version(t_file, replacement_file);
            setStatus("success");
        } catch (error: unknown) {
            setStatus("error");
            setErrorMessage(error instanceof Error ? error.message : "Upload failed");
        }
    };

    return (
        <>
            <input
                ref={input_ref}
                type="file"
                className="visually-hidden"
                tabIndex={-1}
                aria-label={`Choose a replacement file for ${t_file.name}`}
                onChange={handleFileChange}
            />
            <button
                type="button"
                className="file-card-action-btn"
                title={status === "uploading" ? "Uploading new version…" : "Upload new version"}
                aria-label="Upload new version"
                aria-busy={status === "uploading"}
                disabled={status === "uploading"}
                onClick={(t_event) => {
                    t_event.stopPropagation();
                    input_ref.current?.click();
                }}
            >
                {status === "uploading" ? <Loader2 size={11} className="drive-spin" /> : <History size={11} />}
            </button>
            <span className="visually-hidden" role="status" aria-live="polite">
                {status === "uploading" && "Uploading new version"}
                {status === "success" && "New version uploaded"}
                {status === "error" && error_message}
            </span>
        </>
    );
}

interface FileDownloadActionProps {
    file: DriveFile;
    onFileClick: (file: DriveFile) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
}

function FileDownloadAction({
    file: t_file,
    onFileClick: t_on_file_click,
    onDownloadDecompressed: t_on_download_decompressed,
}: FileDownloadActionProps): React.ReactElement | null {
    const is_zstd_file = t_file.name.toLowerCase().endsWith(".zst");
    if (!is_zstd_file || !t_on_download_decompressed) return null;

    return (
        <div onClick={(t_event) => t_event.stopPropagation()}>
            <DropdownMenu>
                <DropdownMenuTrigger asChild>
                    <button type="button" className="file-card-action-btn" title="Download options" aria-label="Download options">
                        <Download size={11} />
                    </button>
                </DropdownMenuTrigger>
                <DropdownMenuContent align="end" className="w-48 bg-popover border-border text-popover-foreground shadow-xl">
                    <DropdownMenuItem
                        className="cursor-pointer hover:bg-white/10 focus:bg-white/10 py-2"
                        onClick={() => t_on_download_decompressed(t_file)}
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
    );
}

interface FileCardProps {
    file: DriveFile;
    selected: boolean;
    searchQuery: string;
    onFileClick: (file: DriveFile) => void;
    onPreview?: (file: DriveFile) => void;
    onInfo?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onRename?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onDelete?: (item: DriveGridItem, type: DriveGridItemType) => void;
    onToggleSelection: (item: DriveMoveItem) => void;
    onDownloadDecompressed?: (file: DriveFile) => void;
    onUploadNewVersion?: UploadNewVersionHandler;
    onIndexFile?: (file: DriveFile) => void;
    onDragStart: (event: React.DragEvent<HTMLDivElement>, file: DriveFile) => void;
}

function FileCard({
    file: t_file,
    selected: t_selected,
    searchQuery: t_search_query,
    onFileClick: t_on_file_click,
    onPreview: t_on_preview,
    onInfo: t_on_info,
    onRename: t_on_rename,
    onDelete: t_on_delete,
    onToggleSelection: t_on_toggle_selection,
    onDownloadDecompressed: t_on_download_decompressed,
    onUploadNewVersion: t_on_upload_new_version,
    onIndexFile: t_on_index_file,
    onDragStart: t_on_drag_start,
}: FileCardProps): React.ReactElement {
    const move_item = toFileMoveItem(t_file);

    return (
        <div
            className={`file-card group${t_selected ? " file-card--selected" : ""}`}
            draggable
            onDragStart={(t_event) => t_on_drag_start(t_event, t_file)}
            onClick={() => t_on_file_click(t_file)}
        >
            <div className="file-card-top">
                <div className="file-card-icon-wrap">{getFileIcon(t_file.extension)}</div>
                <div className="file-card-check">
                    <input
                        type="checkbox"
                        checked={t_selected}
                        aria-label={`Select file ${t_file.name}`}
                        className="checkbox-industrial"
                        onChange={() => t_on_toggle_selection(move_item)}
                        onClick={(t_event) => t_event.stopPropagation()}
                    />
                </div>
            </div>

            <div className="file-card-body">
                <div className="file-card-name">
                    <Highlight text={t_file.name} query={t_search_query} />
                </div>
                <div className="file-card-meta">
                    <span className="file-card-type">{t_file.extension || "DATA"}</span>
                    <span className="file-card-size">{formatFileSize(t_file.size)}</span>
                    {t_file.is_encrypted && (
                        <span
                            className="inline-flex items-center gap-0.5 text-[9px] font-mono text-amber-500 font-semibold"
                            title={`Encrypted (Key: ${t_file.key_id || "AES-256-GCM"})`}
                        >
                            <Lock size={10} className="stroke-[2.5]" />
                            <span>ENC</span>
                        </span>
                    )}
                </div>
            </div>

            <div className="file-card-actions" onClick={(t_event) => t_event.stopPropagation()}>
                {t_on_preview && <CardActionButton icon={Eye} label="Preview file" onClick={() => t_on_preview(t_file)} />}
                {t_on_info && <CardActionButton icon={Info} label="File information" onClick={() => t_on_info(t_file, "file")} />}
                {t_on_rename && <CardActionButton icon={Edit3} label="Rename file" onClick={() => t_on_rename(t_file, "file")} />}
                {t_on_upload_new_version && <UploadVersionButton file={t_file} onUploadNewVersion={t_on_upload_new_version} />}
                {t_on_index_file && <CardActionButton icon={DatabaseZap} label="Index file" onClick={() => t_on_index_file(t_file)} />}
                <FileDownloadAction file={t_file} onFileClick={t_on_file_click} onDownloadDecompressed={t_on_download_decompressed} />
                {t_on_delete && <CardActionButton icon={Trash2} label="Delete file" danger onClick={() => t_on_delete(t_file, "file")} />}
            </div>
        </div>
    );
}

export function FileGrid({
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
    isSelected: t_is_selected,
    onToggleSelection: t_on_toggle_selection,
    onMoveItems: t_on_move_items,
    onUploadNewVersion: t_on_upload_new_version,
    onIndexFile: t_on_index_file,
    searchQuery: t_search_query = "",
}: FileGridProps): React.ReactElement {
    const [drag_over_path, setDragOverPath] = useState<DriveFolder["path"] | null>(null);

    const handleDrop = (t_event: React.DragEvent<HTMLDivElement>, t_target_folder: DriveFolder): void => {
        t_event.preventDefault();
        setDragOverPath(null);

        if (!t_on_move_items || t_target_folder.id == null) return;

        const serialized_item = t_event.dataTransfer.getData("application/json");
        if (!serialized_item) return;

        let dragged_item: unknown;
        try {
            dragged_item = JSON.parse(serialized_item) as unknown;
        } catch {
            return;
        }

        if (!isDriveMoveItem(dragged_item)) return;
        if (dragged_item.type === "folder" && dragged_item.id === t_target_folder.id) {
            return;
        }

        t_on_move_items([dragged_item], t_target_folder.id);
    };

    const has_items = t_folders.length > 0 || t_files.length > 0;
    if (!has_items) {
        return <FileGridEmptyState />;
    }

    return (
        <div className="grid-industrial-drive">
            {t_folders.map((t_folder) => {
                const move_item = toFolderMoveItem(t_folder);
                const selected = move_item ? t_is_selected(move_item) : false;

                return (
                    <FolderCard
                        key={t_folder.path}
                        folder={t_folder}
                        selected={selected}
                        dragOver={drag_over_path === t_folder.path}
                        searchQuery={t_search_query}
                        onFolderClick={t_on_folder_click}
                        onFolderDownload={t_on_folder_download}
                        onInfo={t_on_info}
                        onRename={t_on_rename}
                        onDelete={t_on_delete}
                        onToggleSelection={t_on_toggle_selection}
                        onMoveItems={t_on_move_items}
                        onDrop={handleDrop}
                        setDragOverPath={setDragOverPath}
                    />
                );
            })}

            {t_files.map((t_file) => {
                const move_item = toFileMoveItem(t_file);
                return (
                    <FileCard
                        key={t_file.id}
                        file={t_file}
                        selected={t_is_selected(move_item)}
                        searchQuery={t_search_query}
                        onFileClick={t_on_file_click}
                        onPreview={t_on_preview}
                        onInfo={t_on_info}
                        onRename={t_on_rename}
                        onDelete={t_on_delete}
                        onToggleSelection={t_on_toggle_selection}
                        onDownloadDecompressed={t_on_download_decompressed}
                        onUploadNewVersion={t_on_upload_new_version}
                        onIndexFile={t_on_index_file}
                        onDragStart={(t_event, t_dragged_file) => {
                            handleDragStart(t_event, toFileMoveItem(t_dragged_file));
                        }}
                    />
                );
            })}
        </div>
    );
}
