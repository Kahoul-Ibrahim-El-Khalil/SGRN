import { useState, useCallback, useRef } from "react";
import {
    uploadDriveFile,
    uploadResumableDriveFile,
    uploadDriveFilesBatch,
    downloadDriveFile,
    describeStorageTrace,
    summarizeBatchTrace,
    type StorageScope,
} from "@/pages/drive/api";
import type { UploadProgressItem } from "@/pages/drive/components/UploadProgressPanel";
import { useEvent } from "@/contexts/EventContext";
import { isError, type DriveFile } from "@sgrn/types";

let transferSequence = 0;
function createTransferId(): string {
    transferSequence += 1;
    return `transfer-${Date.now()}-${transferSequence}`;
}

export function useDriveUpload(
    currentPath: string,
    currentScope: StorageScope,
    onComplete: () => void,
    showEvent: ReturnType<typeof useEvent>["showEvent"],
) {
    const [uploading, setUploading] = useState(false);
    const [uploadItems, setUploadItems] = useState<UploadProgressItem[]>([]);
    // Encryption-at-rest preference persists across sessions so the default
    // upload mode (plaintext vs AES-256-GCM) survives a page reload.
    const [encryptUploads, setEncryptUploads] = useState<boolean>(() => {
        try {
            return localStorage.getItem("sgrn:encrypt-uploads") === "1";
        } catch {
            return false;
        }
    });
    const toggleEncrypt = useCallback(() => {
        setEncryptUploads((prev) => {
            const next = !prev;
            try {
                localStorage.setItem("sgrn:encrypt-uploads", next ? "1" : "0");
            } catch {
                // storage unavailable — the toggle stays session-local
            }
            return next;
        });
    }, []);
    const fileInputRef = useRef<HTMLInputElement>(null);
    const folderInputRef = useRef<HTMLInputElement>(null);

    const clearCompletedUploads = useCallback(() => {
        setUploadItems((prev) => prev.filter((i) => i.status !== "completed"));
    }, []);

    const updateItem = useCallback((id: string, patch: Partial<UploadProgressItem>) => {
        setUploadItems((prev) => prev.map((item) => (item.id === id ? { ...item, ...patch } : item)));
    }, []);

    const processSingleFile = useCallback(
        async (file: File) => {
            const id = createTransferId();
            const newItem: UploadProgressItem = {
                id,
                fileName: file.name,
                fileSize: file.size,
                status: "uploading",
                percent: 0,
                uploadedChunks: 0,
                totalChunks: Math.ceil(file.size / (5 * 1024 * 1024)) || 1,
            };

            setUploadItems((prev) => [newItem, ...prev]);

            try {
                if (file.size >= 5 * 1024 * 1024 || encryptUploads || currentScope === "domains") {
                    showEvent("info", `Initiating ${encryptUploads ? "encrypted " : ""}chunked upload for ${file.name}...`);
                    const result = await uploadResumableDriveFile(
                        currentPath,
                        file,
                        currentScope,
                        (progress) => {
                            updateItem(id, {
                                percent: progress.percent,
                                uploadedChunks: progress.uploadedChunks,
                                totalChunks: progress.totalChunks,
                                uploadedBytes: Math.round((file.size * progress.percent) / 100),
                            });
                        },
                        encryptUploads,
                    );
                    if (isError(result)) {
                        updateItem(id, { status: "error", errorMessage: result.error });
                        showEvent("error", `${file.name}: ${result.error}`);
                        return;
                    }

                    updateItem(id, { status: "completed", percent: 100, uploadedBytes: file.size });
                    // The datastore policy is authoritative: a domain may reject encryption.
                    const storedEncrypted = result.data?.is_encrypted ?? encryptUploads;
                    if (encryptUploads && !storedEncrypted) {
                        showEvent("info", `${file.name} uploaded (stored in plaintext: encryption is not allowed for this domain).`);
                    } else {
                        showEvent("success", `${file.name} uploaded successfully${storedEncrypted ? " (AES-256-GCM encrypted)" : ""}.`);
                    }
                    return;
                }

                const result = await uploadDriveFile(currentPath, file, currentScope);
                if (isError(result)) {
                    updateItem(id, { status: "error", errorMessage: result.error });
                    showEvent("error", `${file.name}: ${result.error}`);
                    return;
                }

                updateItem(id, { status: "completed", percent: 100, uploadedBytes: file.size });
                showEvent(
                    "success",
                    `${file.name} uploaded successfully${describeStorageTrace(result.data.upload_mode, result.data.part_count)}`,
                );
            } catch (error: unknown) {
                const message = error instanceof Error ? error.message : String(error);
                updateItem(id, { status: "error", errorMessage: message });
                showEvent("error", `${file.name}: ${message}`);
            }
        },
        [currentPath, currentScope, showEvent, updateItem, encryptUploads],
    );

    const processBatch = useCallback(
        async (files: File[], announceFolder = false): Promise<void> => {
            if (files.length === 0) return;
            const items: UploadProgressItem[] = files.map((file) => ({
                id: createTransferId(),
                fileName: file.name,
                fileSize: file.size,
                status: "uploading",
                percent: 0,
                uploadedChunks: 0,
                totalChunks: 1,
            }));
            setUploadItems((prev) => [...items, ...prev]);

            if (announceFolder) showEvent("info", `Uploading folder structure (${files.length} files)...`);

            try {
                const result = await uploadDriveFilesBatch(currentPath, files, currentScope);
                if (isError(result)) {
                    items.forEach((item) => updateItem(item.id, { status: "error", errorMessage: result.error }));
                    showEvent("error", result.error);
                    return;
                }

                const { success_count, fail_count, results } = result.data;
                items.forEach((item, index) => {
                    const outcome = results[index];
                    if (!outcome || outcome.success === false || outcome.error) {
                        updateItem(item.id, {
                            status: "error",
                            errorMessage: outcome?.error || "The datastore did not confirm this upload.",
                        });
                    } else {
                        updateItem(item.id, { status: "completed", percent: 100, uploadedBytes: item.fileSize });
                    }
                });

                const summary = announceFolder ? "Folder uploaded" : `${success_count} file${success_count === 1 ? "" : "s"} uploaded`;
                showEvent(
                    success_count > 0 ? "success" : "error",
                    success_count > 0
                        ? `${summary}${fail_count > 0 ? `, ${fail_count} failed` : ""}${summarizeBatchTrace(results)}`
                        : announceFolder
                          ? "Folder upload failed"
                          : `Failed to upload ${fail_count} files`,
                );
            } catch (error: unknown) {
                const message = error instanceof Error ? error.message : String(error);
                items.forEach((item) => updateItem(item.id, { status: "error", errorMessage: message }));
                showEvent("error", message);
            }
        },
        [currentPath, currentScope, showEvent, updateItem],
    );

    const handleFileSelect = useCallback(
        async (event: React.ChangeEvent<HTMLInputElement>) => {
            const input = event.currentTarget;
            const files = Array.from(input.files ?? []);
            if (files.length === 0) {
                input.value = "";
                return;
            }

            setUploading(true);
            try {
                if (files.length > 1) await processBatch(files);
                else await processSingleFile(files[0]);
            } finally {
                input.value = "";
                setUploading(false);
                onComplete();
            }
        },
        [onComplete, processBatch, processSingleFile],
    );

    const handleFolderSelect = useCallback(
        async (event: React.ChangeEvent<HTMLInputElement>) => {
            const input = event.currentTarget;
            const files = Array.from(input.files ?? []);
            if (files.length === 0) {
                input.value = "";
                return;
            }

            setUploading(true);
            try {
                await processBatch(files, true);
            } finally {
                input.value = "";
                setUploading(false);
                onComplete();
            }
        },
        [onComplete, processBatch],
    );

    const uploadFilesDirect = useCallback(
        async (files: File[]) => {
            if (files.length === 0) return;
            setUploading(true);
            try {
                if (files.length > 1) await processBatch(files);
                else await processSingleFile(files[0]);
            } finally {
                setUploading(false);
                onComplete();
            }
        },
        [onComplete, processBatch, processSingleFile],
    );

    const registerDownload = useCallback(
        async (file: DriveFile) => {
            const id = createTransferId();
            const newItem: UploadProgressItem = {
                id,
                fileName: file.name,
                fileSize: file.size || 0,
                status: "uploading",
                percent: 0,
                uploadedChunks: 1,
                totalChunks: 1,
                direction: "download",
            };

            setUploadItems((prev) => [newItem, ...prev]);
            showEvent("info", `Downloading ${file.name}...`);

            try {
                const result = await downloadDriveFile(file.path, file.name, currentScope, 0, (receivedBytes, totalBytes) => {
                    const total = totalBytes || file.size || receivedBytes || 1;
                    const percent = Math.min(100, Math.max(0, Math.round((receivedBytes / total) * 100)));
                    updateItem(id, { percent, uploadedBytes: receivedBytes, fileSize: total });
                });

                if (isError(result)) {
                    updateItem(id, { status: "error", errorMessage: result.error });
                    showEvent("error", result.error);
                    return;
                }

                updateItem(id, { status: "completed", percent: 100, uploadedBytes: file.size });
                showEvent("success", `${file.name} downloaded successfully`);
            } catch (error: unknown) {
                const message = error instanceof Error ? error.message : String(error);
                updateItem(id, { status: "error", errorMessage: message });
                showEvent("error", message);
            }
        },
        [currentScope, showEvent, updateItem],
    );

    return {
        uploading,
        fileInputRef,
        folderInputRef,
        handleFileSelect,
        handleFolderSelect,
        uploadFilesDirect,
        uploadItems,
        clearCompletedUploads,
        registerDownload,
        encryptUploads,
        toggleEncrypt,
    };
}
