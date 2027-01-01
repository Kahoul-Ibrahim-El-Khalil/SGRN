// @/pages/drive/format.ts
//
// Single source of truth for drive presentation formatting. Both the list and
// grid views, the details panel, and version history format sizes/dates and
// build drag items here so the two views cannot drift apart.

import type { DriveFile, DriveFolder } from "@sgrn/types";
import type { DriveMoveItem } from "@/pages/drive/types";

const SIZE_UNITS = ["B", "KB", "MB", "GB", "TB"] as const;

/** Human-readable file size, e.g. 1.4 KB. */
export function formatFileSize(t_bytes: number): string {
    if (!Number.isFinite(t_bytes) || t_bytes <= 0) return "0 B";

    const index = Math.min(Math.floor(Math.log(t_bytes) / Math.log(1024)), SIZE_UNITS.length - 1);
    return `${(t_bytes / 1024 ** index).toFixed(index === 0 ? 0 : 1)} ${SIZE_UNITS[index]}`;
}

/** Locale date + time; falls back to the raw string when unparseable. */
export function formatDate(t_date_string: string | null | undefined): string {
    if (!t_date_string) return "Unknown";
    try {
        const date = new Date(t_date_string);
        if (Number.isNaN(date.getTime())) return t_date_string;

        return date.toLocaleDateString(undefined, {
            year: "numeric",
            month: "short",
            day: "numeric",
            hour: "2-digit",
            minute: "2-digit",
        });
    } catch {
        return t_date_string;
    }
}

/** Display label for a folder, preferring the server-provided display name. */
export function getFolderLabel(t_folder: DriveFolder): string {
    return t_folder.display_name || t_folder.name;
}

export function toFolderMoveItem(t_folder: DriveFolder): DriveMoveItem | null {
    if (t_folder.id == null) return null;

    return {
        id: t_folder.id,
        type: "folder",
        source_path: t_folder.path,
        name: getFolderLabel(t_folder),
    };
}

export function toFileMoveItem(t_file: DriveFile): DriveMoveItem {
    return {
        id: t_file.id,
        type: "file",
        source_path: t_file.path,
        name: t_file.name,
    };
}
