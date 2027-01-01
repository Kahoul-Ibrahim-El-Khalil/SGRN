import { useState, useCallback, useEffect, useRef } from "react";
import type { UploadNewVersionHandler } from "@/pages/drive/components/FileGrid";
import { downloadDriveFile, createDirectory, deleteDriveItem, renameItem, bulkAction, type StorageScope } from "@/pages/drive/api";
import { useEvent } from "@/contexts/EventContext";
import type { DriveFolder, DriveFile } from "@sgrn/types";
import { isError } from "@sgrn/types";
import type { DriveListing, DriveMoveItem } from "@/pages/drive/types";
import { uploadDriveFileVersion } from "@/pages/drive/versioning";

export function getDriveItemKey(t_item: DriveMoveItem) {
    return `${t_item.type}:${t_item.id}`;
}

export function useDriveActions(
    t_current_path: string,
    t_current_scope: StorageScope,
    t_on_refresh: () => void,
    t_on_clear_selection: () => void,
    t_show_event: ReturnType<typeof useEvent>["showEvent"],
    t_listing?: DriveListing | null,
    t_on_download_file?: (file: DriveFile) => void | Promise<void>,
    t_encrypt_uploads: boolean = false,
) {
    const [new_folder, setNewFolder] = useState<{ show: boolean; name: string; creating: boolean }>({
        show: false,
        name: "",
        creating: false,
    });
    const [renaming_item, setRenamingItem] = useState<{ id: number; type: "file" | "folder"; name: string } | null>(null);
    const [info_item, setInfoItem] = useState<DriveFolder | DriveFile | null>(null);
    const new_folder_input_ref = useRef<HTMLInputElement>(null);

    // Auto-focus the field without leaving a timer alive after the prompt closes.
    useEffect(() => {
        if (!new_folder.show) return;
        const timer = window.setTimeout(() => new_folder_input_ref.current?.focus(), 50);
        return () => window.clearTimeout(timer);
    }, [new_folder.show]);

    const openNewFolder = useCallback(() => {
        const canWrite = t_listing?.capabilities?.can_write !== false;
        if (!canWrite) {
            t_show_event("error", "Write permission denied in this workspace");
            return;
        }
        setNewFolder({ show: true, name: "", creating: false });
    }, [t_listing, t_show_event]);

    const submitNewFolder = useCallback(async () => {
        const canWrite = t_listing?.capabilities?.can_write !== false;
        if (!canWrite) {
            t_show_event("error", "Write permission denied in this workspace");
            return;
        }

        const name = new_folder.name.trim();
        if (!name) return;
        if (name.includes("/") || name === "." || name === "..") {
            t_show_event("error", "Invalid folder name");
            return;
        }

        const full_path = t_current_path === "/" ? `/${name}` : `${t_current_path}/${name}`;
        setNewFolder((t_prev) => ({ ...t_prev, creating: true }));
        try {
            const result = await createDirectory(full_path, t_current_scope);
            if (isError(result)) {
                t_show_event("error", result.error);
                return;
            }

            t_show_event("success", `Folder "${name}" created`);
            setNewFolder({ show: false, name: "", creating: false });
            t_on_refresh();
            t_on_clear_selection();
        } catch (error: unknown) {
            t_show_event("error", `Failed to create folder: ${error instanceof Error ? error.message : String(error)}`);
        } finally {
            setNewFolder((t_prev) => ({ ...t_prev, creating: false }));
        }
    }, [new_folder.name, t_current_path, t_current_scope, t_show_event, t_on_refresh, t_on_clear_selection, t_listing]);

    const handleDelete = useCallback(
        async (t_item: DriveFolder | DriveFile, t_type: "file" | "folder") => {
            const canDelete = t_listing?.capabilities?.can_delete !== false;
            if (!canDelete) {
                t_show_event("error", "Delete permission denied in this workspace");
                return;
            }

            const id = t_item.id;
            if (id == null) {
                t_show_event("error", "Cannot delete virtual folders");
                return;
            }
            if (!confirm(`Are you sure you want to delete this ${t_type}?`)) return;

            t_show_event("info", `Deleting ${t_item.name}...`);
            const result = await deleteDriveItem(id, t_type, t_current_scope);
            if (isError(result)) t_show_event("error", result.error);
            else {
                t_show_event("success", `${t_item.name} deleted`);
                t_on_refresh();
                t_on_clear_selection();
            }
        },
        [t_current_scope, t_show_event, t_on_refresh, t_on_clear_selection, t_listing],
    );

    const handleBulkDelete = useCallback(
        async (t_selected_items: DriveMoveItem[]) => {
            const canDelete = t_listing?.capabilities?.can_delete !== false;
            if (!canDelete) {
                t_show_event("error", "Delete permission denied in this workspace");
                return;
            }

            if (!t_selected_items.length) return;
            if (!confirm(`Are you sure you want to delete ${t_selected_items.length} items?`)) return;

            const items = t_selected_items.map(({ id: t_id, type: t_type }) => ({ id: t_id, type: t_type }));
            const result = await bulkAction("delete", items, undefined, t_current_scope);

            if (isError(result)) {
                t_show_event("error", result.error);
            } else {
                t_show_event("success", `Processed ${result.data.success_count} of ${result.data.total} items`);
                t_on_clear_selection();
                t_on_refresh();
            }
        },
        [t_current_scope, t_show_event, t_on_refresh, t_on_clear_selection, t_listing],
    );

    const handleRenameConfirm = useCallback(
        async (t_new_name: string): Promise<boolean> => {
            const canWrite = t_listing?.capabilities?.can_write !== false;
            if (!canWrite) {
                t_show_event("error", "Rename permission denied in this workspace");
                return false;
            }

            if (!renaming_item) return false;
            const result = await renameItem(renaming_item.id, renaming_item.type, t_new_name, t_current_scope);
            if (isError(result)) {
                t_show_event("error", result.error);
                return false;
            }
            t_show_event("success", "Item renamed successfully");
            t_on_refresh();
            return true;
        },
        [renaming_item, t_current_scope, t_show_event, t_on_refresh, t_listing],
    );

    const handleFileClick = useCallback(
        async (t_file: DriveFile) => {
            try {
                if (t_on_download_file) {
                    await t_on_download_file(t_file);
                    return;
                }

                t_show_event("info", `Downloading ${t_file.name}...`);
                const result = await downloadDriveFile(t_file.path, t_file.name, t_current_scope);
                if (isError(result)) t_show_event("error", result.error);
                else t_show_event("success", `${t_file.name} downloaded successfully`);
            } catch (error: unknown) {
                t_show_event("error", `Download failed: ${error instanceof Error ? error.message : String(error)}`);
            }
        },
        [t_show_event, t_current_scope, t_on_download_file],
    );

    const handleFileDownloadDecompressed = useCallback(
        async (t_file: DriveFile) => {
            t_show_event("info", `Decompressing & downloading ${t_file.name}...`);
            try {
                const { fetchDriveFileContent: fetch_drive_file_content } = await import("@/pages/drive/api");
                const result = await fetch_drive_file_content(t_file.path, t_current_scope);
                if (isError(result)) {
                    t_show_event("error", result.error);
                    return;
                }

                const view = new Uint8Array(result.data);
                const { decompress } = await import("fzstd");
                const decompressed = decompress(view).slice();
                const blob = new Blob([decompressed.buffer as ArrayBuffer], { type: "application/octet-stream" });
                const url = URL.createObjectURL(blob);
                const anchor = document.createElement("a");
                anchor.href = url;
                const new_name = t_file.name.toLowerCase().endsWith(".zst") ? t_file.name.slice(0, -4) : t_file.name;
                anchor.download = new_name;
                document.body.appendChild(anchor);
                anchor.click();
                document.body.removeChild(anchor);
                window.setTimeout(() => URL.revokeObjectURL(url), 1000);
                t_show_event("success", `${new_name} decompressed successfully`);
            } catch (error: unknown) {
                t_show_event("error", `Failed to decompress ${t_file.name}: ${error instanceof Error ? error.message : String(error)}`);
            }
        },
        [t_show_event, t_current_scope],
    );

    const handleFolderDownload = useCallback(
        async (t_folder: DriveFolder) => {
            t_show_event("info", `Preparing to download folder ${t_folder.name}...`);

            try {
                const JSZip = (await import("jszip")).default;
                const { fetchDriveFileContent: fetch_drive_file_content, listDirectory: list_directory } =
                    await import("@/pages/drive/api");

                const zip = new JSZip();
                let downloaded_files = 0;

                type ZipFolder = InstanceType<typeof import("jszip")>;
                const processFolder = async (t_path: string, t_current_zip_folder: ZipFolder): Promise<void> => {
                    let page = 1;
                    let has_more = true;
                    while (has_more) {
                        const result = await list_directory(t_path, t_current_scope, page, 100);
                        if (isError(result)) throw new Error(`Failed to list ${t_path}: ${result.error}`);
                        const directory_listing = result.data;

                        // Process files
                        for (const file of directory_listing.files) {
                            t_show_event("info", `Downloading ${file.name}...`);

                            const file_res = await fetch_drive_file_content(file.path, t_current_scope);
                            if (isError(file_res)) throw new Error(`Failed to download ${file.path}: ${file_res.error}`);
                            {
                                const buffer = file_res.data;
                                const view = new Uint8Array(buffer);

                                let is_zstd = file.name.toLowerCase().endsWith(".zst");
                                if (
                                    !is_zstd &&
                                    view.length >= 4 &&
                                    view[0] === 0x28 &&
                                    view[1] === 0xb5 &&
                                    view[2] === 0x2f &&
                                    view[3] === 0xfd
                                ) {
                                    is_zstd = true;
                                }

                                let data_to_save: Uint8Array | ArrayBuffer = buffer;
                                let file_name = file.name;

                                if (is_zstd) {
                                    try {
                                        const { decompress } = await import("fzstd");
                                        const decompressed = decompress(view).slice();
                                        data_to_save = decompressed;
                                        if (file_name.toLowerCase().endsWith(".zst")) {
                                            file_name = file_name.slice(0, -4);
                                        }
                                    } catch (error: unknown) {
                                        // Preserve the original compressed file rather than writing corrupt bytes under an uncompressed name.
                                        t_show_event(
                                            "info",
                                            `Could not decompress ${file.name}; adding the original .zst file to the archive.`,
                                        );
                                    }
                                }

                                t_current_zip_folder.file(file_name, data_to_save);
                                downloaded_files++;
                            }
                        }

                        // Process subfolders sequentially to avoid swamping the server
                        for (const sub of directory_listing.folders) {
                            if (sub.token) continue; // Skip virtual infrastructure folders if they exist
                            const sub_folder_zip = t_current_zip_folder.folder(sub.name);
                            if (sub_folder_zip) await processFolder(sub.path, sub_folder_zip);
                        }

                        has_more = page < directory_listing.total_pages;
                        page++;
                    }
                };

                const root_zip_folder = zip.folder(t_folder.name);
                if (!root_zip_folder) throw new Error("Unable to create the ZIP root folder.");
                await processFolder(t_folder.path, root_zip_folder);

                if (downloaded_files === 0) {
                    t_show_event("info", "Folder is empty.");
                    return;
                }

                t_show_event("info", `Zipping ${downloaded_files} files...`);
                const blob = await zip.generateAsync({ type: "blob" });

                const url = URL.createObjectURL(blob);
                const a = document.createElement("a");
                a.href = url;
                a.download = `${t_folder.name}.zip`;
                document.body.appendChild(a);
                a.click();
                document.body.removeChild(a);
                window.setTimeout(() => URL.revokeObjectURL(url), 1000);
                t_show_event("success", `Downloaded ${t_folder.name}.zip`);
            } catch (err: unknown) {
                t_show_event("error", `Error creating zip: ${err instanceof Error ? err.message : String(err)}`);
            }
        },
        [t_show_event, t_current_scope],
    );

    const handleMoveItems = useCallback(
        async (t_items: DriveMoveItem[], t_target_id: number) => {
            if (!t_items.length) return;
            if (t_listing?.capabilities?.can_write === false) {
                t_show_event("error", "Write permission denied in this workspace");
                return;
            }
            if (!Number.isSafeInteger(t_target_id) || t_target_id <= 0) {
                t_show_event("error", "The target folder is invalid");
                return;
            }
            t_show_event("info", `Moving ${t_items.length} item${t_items.length > 1 ? "s" : ""}...`);

            const result = await bulkAction(
                "move",
                t_items.map((t_i) => ({ id: t_i.id, type: t_i.type })),
                t_target_id,
                t_current_scope,
            );

            if (isError(result)) {
                t_show_event("error", result.error);
            } else {
                t_show_event("success", `Moved ${result.data.success_count} of ${result.data.total} items`);
                t_on_refresh();
                t_on_clear_selection();
            }
        },
        [t_current_scope, t_show_event, t_on_refresh, t_on_clear_selection, t_listing],
    );

    const handleUploadNewVersion = useCallback<UploadNewVersionHandler>(
        async (t_existing_file, t_replacement_file, t_on_progress) => {
            const canWrite = t_listing?.capabilities?.can_write !== false;
            if (!canWrite) {
                const message = "Write permission denied in this workspace";
                t_show_event("error", message);
                throw new Error(message);
            }

            t_show_event("info", `Uploading a new version of ${t_existing_file.name}...`);
            const result = await uploadDriveFileVersion(
                t_existing_file,
                t_replacement_file,
                t_current_scope,
                t_on_progress,
                t_encrypt_uploads,
            );
            if (isError(result)) {
                t_show_event("error", result.error);
                throw new Error(result.error);
            }

            const encrypted = result.data.is_encrypted ?? (t_encrypt_uploads || t_existing_file.is_encrypted);
            t_show_event(
                "success",
                `New version of ${t_existing_file.name} uploaded successfully${encrypted ? " (AES-256-GCM encrypted)" : ""}.`,
            );
            t_on_refresh();
        },
        [t_current_scope, t_encrypt_uploads, t_listing, t_on_refresh, t_show_event],
    );

    return {
        newFolder: new_folder,
        setNewFolder,
        newFolderInputRef: new_folder_input_ref,
        renamingItem: renaming_item,
        infoItem: info_item,
        setRenamingItem,
        setInfoItem,
        openNewFolder,
        submitNewFolder,
        handleDelete,
        handleBulkDelete,
        handleRenameConfirm,
        handleFileClick,
        handleFileDownloadDecompressed,
        handleFolderDownload,
        handleMoveItems,
        handleUploadNewVersion,
    };
}

/**
 * Tracks whether files are being dragged over the page and forwards dropped
 * files to `onFiles`. Only reacts to OS file drags, not in-app item moves.
 */
