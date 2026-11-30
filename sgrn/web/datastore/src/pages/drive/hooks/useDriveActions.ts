import { useState, useCallback, useEffect, useRef } from "react";
import type { UploadNewVersionHandler } from "@/pages/drive/components/FileGrid";
import { downloadDriveFile, createDirectory, deleteDriveItem, renameItem, bulkAction, type StorageScope } from "@/pages/drive/api";
import { useEvent } from "@/contexts/EventContext";
import type { DriveFolder, DriveFile } from "@sgrn/types";
import { isError } from "@sgrn/types";
import type { DriveListing, DriveMoveItem } from "@/pages/drive/types";
import { uploadDriveFileVersion } from "@/pages/drive/versioning";

export function getDriveItemKey(item: DriveMoveItem) {
    return `${item.type}:${item.id}`;
}

export function useDriveActions(
    currentPath: string,
    currentScope: StorageScope,
    onRefresh: () => void,
    onClearSelection: () => void,
    showEvent: ReturnType<typeof useEvent>["showEvent"],
    listing?: DriveListing | null,
    onDownloadFile?: (file: DriveFile) => void | Promise<void>,
    encryptUploads: boolean = false,
) {
    const [newFolder, setNewFolder] = useState<{ show: boolean; name: string; creating: boolean }>({
        show: false,
        name: "",
        creating: false,
    });
    const [renamingItem, setRenamingItem] = useState<{ id: number; type: "file" | "folder"; name: string } | null>(null);
    const [infoItem, setInfoItem] = useState<DriveFolder | DriveFile | null>(null);
    const newFolderInputRef = useRef<HTMLInputElement>(null);

    // Auto-focus the field without leaving a timer alive after the prompt closes.
    useEffect(() => {
        if (!newFolder.show) return;
        const timer = window.setTimeout(() => newFolderInputRef.current?.focus(), 50);
        return () => window.clearTimeout(timer);
    }, [newFolder.show]);

    const openNewFolder = useCallback(() => {
        const canWrite = listing?.capabilities?.can_write !== false;
        if (!canWrite) {
            showEvent("error", "Write permission denied in this workspace");
            return;
        }
        setNewFolder({ show: true, name: "", creating: false });
    }, [listing, showEvent]);

    const submitNewFolder = useCallback(async () => {
        const canWrite = listing?.capabilities?.can_write !== false;
        if (!canWrite) {
            showEvent("error", "Write permission denied in this workspace");
            return;
        }

        const name = newFolder.name.trim();
        if (!name) return;
        if (name.includes("/") || name === "." || name === "..") {
            showEvent("error", "Invalid folder name");
            return;
        }

        const fullPath = currentPath === "/" ? `/${name}` : `${currentPath}/${name}`;
        setNewFolder((prev) => ({ ...prev, creating: true }));
        try {
            const result = await createDirectory(fullPath, currentScope);
            if (isError(result)) {
                showEvent("error", result.error);
                return;
            }

            showEvent("success", `Folder "${name}" created`);
            setNewFolder({ show: false, name: "", creating: false });
            onRefresh();
            onClearSelection();
        } catch (error: unknown) {
            showEvent("error", `Failed to create folder: ${error instanceof Error ? error.message : String(error)}`);
        } finally {
            setNewFolder((prev) => ({ ...prev, creating: false }));
        }
    }, [newFolder.name, currentPath, currentScope, showEvent, onRefresh, onClearSelection, listing]);

    const handleDelete = useCallback(
        async (item: DriveFolder | DriveFile, type: "file" | "folder") => {
            const canDelete = listing?.capabilities?.can_delete !== false;
            if (!canDelete) {
                showEvent("error", "Delete permission denied in this workspace");
                return;
            }

            const id = item.id;
            if (id == null) {
                showEvent("error", "Cannot delete virtual folders");
                return;
            }
            if (!confirm(`Are you sure you want to delete this ${type}?`)) return;

            showEvent("info", `Deleting ${item.name}...`);
            const result = await deleteDriveItem(id, type, currentScope);
            if (isError(result)) showEvent("error", result.error);
            else {
                showEvent("success", `${item.name} deleted`);
                onRefresh();
                onClearSelection();
            }
        },
        [currentScope, showEvent, onRefresh, onClearSelection, listing],
    );

    const handleBulkDelete = useCallback(
        async (selectedItems: DriveMoveItem[]) => {
            const canDelete = listing?.capabilities?.can_delete !== false;
            if (!canDelete) {
                showEvent("error", "Delete permission denied in this workspace");
                return;
            }

            if (!selectedItems.length) return;
            if (!confirm(`Are you sure you want to delete ${selectedItems.length} items?`)) return;

            const items = selectedItems.map(({ id, type }) => ({ id, type }));
            const result = await bulkAction("delete", items, undefined, currentScope);

            if (isError(result)) {
                showEvent("error", result.error);
            } else {
                showEvent("success", `Processed ${result.data.success_count} of ${result.data.total} items`);
                onClearSelection();
                onRefresh();
            }
        },
        [currentScope, showEvent, onRefresh, onClearSelection, listing],
    );

    const handleRenameConfirm = useCallback(
        async (newName: string): Promise<boolean> => {
            const canWrite = listing?.capabilities?.can_write !== false;
            if (!canWrite) {
                showEvent("error", "Rename permission denied in this workspace");
                return false;
            }

            if (!renamingItem) return false;
            const result = await renameItem(renamingItem.id, renamingItem.type, newName, currentScope);
            if (isError(result)) {
                showEvent("error", result.error);
                return false;
            }
            showEvent("success", "Item renamed successfully");
            onRefresh();
            return true;
        },
        [renamingItem, currentScope, showEvent, onRefresh, listing],
    );

    const handleFileClick = useCallback(
        async (file: DriveFile) => {
            try {
                if (onDownloadFile) {
                    await onDownloadFile(file);
                    return;
                }

                showEvent("info", `Downloading ${file.name}...`);
                const result = await downloadDriveFile(file.path, file.name, currentScope);
                if (isError(result)) showEvent("error", result.error);
                else showEvent("success", `${file.name} downloaded successfully`);
            } catch (error: unknown) {
                showEvent("error", `Download failed: ${error instanceof Error ? error.message : String(error)}`);
            }
        },
        [showEvent, currentScope, onDownloadFile],
    );

    const handleFileDownloadDecompressed = useCallback(
        async (file: DriveFile) => {
            showEvent("info", `Decompressing & downloading ${file.name}...`);
            try {
                const { fetchDriveFileContent } = await import("@/pages/drive/api");
                const result = await fetchDriveFileContent(file.path, currentScope);
                if (isError(result)) {
                    showEvent("error", result.error);
                    return;
                }

                const view = new Uint8Array(result.data);
                const { decompress } = await import("fzstd");
                const decompressed = decompress(view).slice();
                const blob = new Blob([decompressed.buffer as ArrayBuffer], { type: "application/octet-stream" });
                const url = URL.createObjectURL(blob);
                const anchor = document.createElement("a");
                anchor.href = url;
                const newName = file.name.toLowerCase().endsWith(".zst") ? file.name.slice(0, -4) : file.name;
                anchor.download = newName;
                document.body.appendChild(anchor);
                anchor.click();
                document.body.removeChild(anchor);
                window.setTimeout(() => URL.revokeObjectURL(url), 1000);
                showEvent("success", `${newName} decompressed successfully`);
            } catch (error: unknown) {
                showEvent("error", `Failed to decompress ${file.name}: ${error instanceof Error ? error.message : String(error)}`);
            }
        },
        [showEvent, currentScope],
    );

    const handleFolderDownload = useCallback(
        async (folder: DriveFolder) => {
            showEvent("info", `Preparing to download folder ${folder.name}...`);

            try {
                const JSZip = (await import("jszip")).default;
                const { fetchDriveFileContent, listDirectory } = await import("@/pages/drive/api");

                const zip = new JSZip();
                let downloadedFiles = 0;

                type ZipFolder = InstanceType<typeof import("jszip")>;
                const processFolder = async (path: string, currentZipFolder: ZipFolder): Promise<void> => {
                    let page = 1;
                    let hasMore = true;
                    while (hasMore) {
                        const result = await listDirectory(path, currentScope, page, 100);
                        if (isError(result)) throw new Error(`Failed to list ${path}: ${result.error}`);
                        const directoryListing = result.data;

                        // Process files
                        for (const file of directoryListing.files) {
                            showEvent("info", `Downloading ${file.name}...`);

                            const fileRes = await fetchDriveFileContent(file.path, currentScope);
                            if (isError(fileRes)) throw new Error(`Failed to download ${file.path}: ${fileRes.error}`);
                            {
                                const buffer = fileRes.data;
                                const view = new Uint8Array(buffer);

                                let isZstd = file.name.toLowerCase().endsWith(".zst");
                                if (
                                    !isZstd &&
                                    view.length >= 4 &&
                                    view[0] === 0x28 &&
                                    view[1] === 0xb5 &&
                                    view[2] === 0x2f &&
                                    view[3] === 0xfd
                                ) {
                                    isZstd = true;
                                }

                                let dataToSave: Uint8Array | ArrayBuffer = buffer;
                                let fileName = file.name;

                                if (isZstd) {
                                    try {
                                        const { decompress } = await import("fzstd");
                                        const decompressed = decompress(view).slice();
                                        dataToSave = decompressed;
                                        if (fileName.toLowerCase().endsWith(".zst")) {
                                            fileName = fileName.slice(0, -4);
                                        }
                                    } catch (error: unknown) {
                                        // Preserve the original compressed file rather than writing corrupt bytes under an uncompressed name.
                                        showEvent(
                                            "info",
                                            `Could not decompress ${file.name}; adding the original .zst file to the archive.`,
                                        );
                                    }
                                }

                                currentZipFolder.file(fileName, dataToSave);
                                downloadedFiles++;
                            }
                        }

                        // Process subfolders sequentially to avoid swamping the server
                        for (const sub of directoryListing.folders) {
                            if (sub.token) continue; // Skip virtual infrastructure folders if they exist
                            const subFolderZip = currentZipFolder.folder(sub.name);
                            if (subFolderZip) await processFolder(sub.path, subFolderZip);
                        }

                        hasMore = page < directoryListing.total_pages;
                        page++;
                    }
                };

                const rootZipFolder = zip.folder(folder.name);
                if (!rootZipFolder) throw new Error("Unable to create the ZIP root folder.");
                await processFolder(folder.path, rootZipFolder);

                if (downloadedFiles === 0) {
                    showEvent("info", "Folder is empty.");
                    return;
                }

                showEvent("info", `Zipping ${downloadedFiles} files...`);
                const blob = await zip.generateAsync({ type: "blob" });

                const url = URL.createObjectURL(blob);
                const a = document.createElement("a");
                a.href = url;
                a.download = `${folder.name}.zip`;
                document.body.appendChild(a);
                a.click();
                document.body.removeChild(a);
                window.setTimeout(() => URL.revokeObjectURL(url), 1000);
                showEvent("success", `Downloaded ${folder.name}.zip`);
            } catch (err: unknown) {
                showEvent("error", `Error creating zip: ${err instanceof Error ? err.message : String(err)}`);
            }
        },
        [showEvent, currentScope],
    );

    const handleMoveItems = useCallback(
        async (items: DriveMoveItem[], targetId: number) => {
            if (!items.length) return;
            if (listing?.capabilities?.can_write === false) {
                showEvent("error", "Write permission denied in this workspace");
                return;
            }
            if (!Number.isSafeInteger(targetId) || targetId <= 0) {
                showEvent("error", "The target folder is invalid");
                return;
            }
            showEvent("info", `Moving ${items.length} item${items.length > 1 ? "s" : ""}...`);

            const result = await bulkAction(
                "move",
                items.map((i) => ({ id: i.id, type: i.type })),
                targetId,
                currentScope,
            );

            if (isError(result)) {
                showEvent("error", result.error);
            } else {
                showEvent("success", `Moved ${result.data.success_count} of ${result.data.total} items`);
                onRefresh();
                onClearSelection();
            }
        },
        [currentScope, showEvent, onRefresh, onClearSelection, listing],
    );

    const handleUploadNewVersion = useCallback<UploadNewVersionHandler>(
        async (existingFile, replacementFile, onProgress) => {
            const canWrite = listing?.capabilities?.can_write !== false;
            if (!canWrite) {
                const message = "Write permission denied in this workspace";
                showEvent("error", message);
                throw new Error(message);
            }

            showEvent("info", `Uploading a new version of ${existingFile.name}...`);
            const result = await uploadDriveFileVersion(existingFile, replacementFile, currentScope, onProgress, encryptUploads);
            if (isError(result)) {
                showEvent("error", result.error);
                throw new Error(result.error);
            }

            const encrypted = result.data.is_encrypted ?? (encryptUploads || existingFile.is_encrypted);
            showEvent(
                "success",
                `New version of ${existingFile.name} uploaded successfully${encrypted ? " (AES-256-GCM encrypted)" : ""}.`,
            );
            onRefresh();
        },
        [currentScope, encryptUploads, listing, onRefresh, showEvent],
    );

    return {
        newFolder,
        setNewFolder,
        newFolderInputRef,
        renamingItem,
        infoItem,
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
