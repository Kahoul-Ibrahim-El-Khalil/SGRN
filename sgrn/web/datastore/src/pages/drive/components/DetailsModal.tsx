// @/pages/drive/components/DetailsModal.tsx
//
// Centered dialog with metadata for the selected file or folder.
//
// Layout of this file:
//   DetailsModal   – overlay, dialog chrome, Escape / backdrop-click closing
//   DetailsHeading – icon, name and kind
//   DetailList     – rows built from a plain { icon, label, value } array
//   FolderDetails / FileDetails – build the rows for each item type

import { useEffect, useRef, type ReactNode } from "react";
import { X, File, Folder, Calendar, HardDrive, Info, Lock } from "lucide-react";
import type { DriveFolder, DriveFile } from "@sgrn/types";
import { toDisplayDrivePath } from "@/pages/drive/pathDisplay";
import { formatDate, formatFileSize } from "@/pages/drive/format";
import { VersionHistory } from "@/pages/drive/components/VersionHistory";
import type { StorageScope } from "@/pages/drive/api";

type DetailsItem = DriveFolder | DriveFile;

interface DetailsModalProps {
    item: DetailsItem | null;
    onClose: () => void;
    scope?: StorageScope;
    onChanged?: () => void;
    canWrite?: boolean;
    canDelete?: boolean;
}

interface DetailRowData {
    icon: ReactNode;
    label: string;
    value: string;
    wrap?: boolean;
}

function isDriveFolder(t_item: DetailsItem): t_item is DriveFolder {
    return "count_sub_files" in t_item;
}

function describeEncryption(t_file: DriveFile): string {
    if (!t_file.is_encrypted) return "Plaintext";
    const key_hint = t_file.key_id ? ` · ${t_file.key_id.slice(0, 8)}...` : "";
    return `AES-256-GCM (Protected${key_hint})`;
}

function describeStorage(t_file: DriveFile): string {
    return t_file.upload_mode === "multipart" ? `Multipart · ${t_file.part_count ?? "?"} parts` : "Single PUT";
}

// ─── pieces ──────────────────────────────────────────────────────────────────

function DetailsHeading({ name: t_name, kind: t_kind, isFolder: t_is_folder }: { name: string; kind: string; isFolder: boolean }) {
    return (
        <div className="drive-details-heading">
            <div className="drive-details-heading-icon">{t_is_folder ? <Folder size={40} /> : <File size={40} />}</div>
            <h3 className="drive-details-heading-name">{t_name}</h3>
            <span className="drive-details-heading-kind">{t_kind}</span>
        </div>
    );
}

function DetailList({ rows: t_rows }: { rows: DetailRowData[] }) {
    return (
        <div className="drive-details-list">
            {t_rows.map((t_row) => (
                <div key={t_row.label} className="drive-detail-item">
                    <div className="drive-detail-item-icon">{t_row.icon}</div>
                    <div className="drive-detail-item-text">
                        <span className="drive-detail-item-label">{t_row.label}</span>
                        <span className={`drive-detail-item-value${t_row.wrap ? " drive-detail-item-value--wrap" : ""}`}>
                            {t_row.value}
                        </span>
                    </div>
                </div>
            ))}
        </div>
    );
}

function FolderDetails({ folder: t_folder }: { folder: DriveFolder }) {
    const rows: DetailRowData[] = [
        { icon: <HardDrive size={16} />, label: "Size", value: formatFileSize(t_folder.virtual_size ?? 0) },
        { icon: <Calendar size={16} />, label: "Created At", value: formatDate(t_folder.created_at) },
        { icon: <Info size={16} />, label: "Path", value: toDisplayDrivePath(t_folder.path), wrap: true },
        { icon: <File size={14} />, label: "Sub-files", value: String(t_folder.count_sub_files ?? 0) },
        { icon: <Folder size={14} />, label: "Sub-folders", value: String(t_folder.count_sub_directories ?? 0) },
    ];

    return (
        <>
            <DetailsHeading name={t_folder.name} kind="Folder" isFolder />
            <DetailList rows={rows} />
        </>
    );
}

interface FileDetailsProps {
    file: DriveFile;
    scope: StorageScope;
    canWrite: boolean;
    canDelete: boolean;
    onChanged?: () => void;
}

function FileDetails({
    file: t_file,
    scope: t_scope,
    canWrite: t_can_write,
    canDelete: t_can_delete,
    onChanged: t_on_changed,
}: FileDetailsProps) {
    const rows: DetailRowData[] = [
        { icon: <HardDrive size={16} />, label: "Size", value: formatFileSize(t_file.size ?? 0) },
        ...(t_file.original_size !== t_file.size
            ? [{ icon: <HardDrive size={16} />, label: "Uncompressed Size", value: formatFileSize(t_file.original_size ?? 0) }]
            : []),
        { icon: <HardDrive size={16} />, label: "Storage", value: describeStorage(t_file) },
        { icon: <Lock size={16} />, label: "Encryption", value: describeEncryption(t_file) },
        { icon: <Calendar size={16} />, label: "Created At", value: formatDate(t_file.created_at) },
        { icon: <Info size={16} />, label: "Path", value: toDisplayDrivePath(t_file.path), wrap: true },
    ];

    return (
        <>
            <DetailsHeading name={t_file.name} kind={t_file.extension ? `.${t_file.extension} file` : "File"} isFolder={false} />
            <DetailList rows={rows} />
            <VersionHistory file={t_file} scope={t_scope} canWrite={t_can_write} canDelete={t_can_delete} onChanged={t_on_changed} />
        </>
    );
}

// ─── dialog ──────────────────────────────────────────────────────────────────

export function DetailsModal({
    item: t_item,
    onClose: t_on_close,
    scope: t_scope = "personal",
    onChanged: t_on_changed,
    canWrite: t_can_write = true,
    canDelete: t_can_delete = true,
}: DetailsModalProps) {
    const dialog_ref = useRef<HTMLDivElement>(null);
    const is_open = t_item !== null;

    // Close on Escape and move focus into the dialog while it is open.
    useEffect(() => {
        if (!is_open) return;
        dialog_ref.current?.focus();

        const handleKeyDown = (t_event: KeyboardEvent) => {
            if (t_event.key === "Escape") t_on_close();
        };
        document.addEventListener("keydown", handleKeyDown);
        return () => document.removeEventListener("keydown", handleKeyDown);
    }, [is_open, t_on_close]);

    if (!t_item) return null;

    return (
        <div className="drive-details-overlay" onClick={t_on_close}>
            <div
                ref={dialog_ref}
                role="dialog"
                aria-modal="true"
                aria-label="Selected item details"
                tabIndex={-1}
                className="drive-details-modal"
                onClick={(t_event) => t_event.stopPropagation()}
            >
                <div className="drive-details-header">
                    <div className="drive-details-title">
                        <Info size={18} className="text-primary" />
                        <span>Details</span>
                    </div>
                    <button type="button" onClick={t_on_close} aria-label="Close details" className="drive-details-close">
                        <X size={20} />
                    </button>
                </div>
                <div className="drive-details-body">
                    {isDriveFolder(t_item) ? (
                        <FolderDetails folder={t_item} />
                    ) : (
                        <FileDetails
                            file={t_item}
                            scope={t_scope}
                            canWrite={t_can_write}
                            canDelete={t_can_delete}
                            onChanged={t_on_changed}
                        />
                    )}
                </div>
            </div>
        </div>
    );
}
