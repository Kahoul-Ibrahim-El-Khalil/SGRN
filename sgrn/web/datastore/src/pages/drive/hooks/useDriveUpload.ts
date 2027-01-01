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

let transfer_sequence = 0;
function createTransferId(): string {
    transfer_sequence += 1;
    return `transfer-${Date.now()}-${transfer_sequence}`;
}

export function useDriveUpload(
    t_current_path: string,
    t_current_scope: StorageScope,
    t_on_complete: () => void,
    t_show_event: ReturnType<typeof useEvent>["showEvent"],
) {
    const [uploading, setUploading] = useState(false);
    const [upload_items, setUploadItems] = useState<UploadProgressItem[]>([]);
    // Encryption-at-rest preference persists across sessions so the default
    // upload mode (plaintext vs AES-256-GCM) survives a page reload.
    const [encrypt_uploads, setEncryptUploads] = useState<boolean>(() => {
        try {
            return localStorage.getItem("sgrn:encrypt-uploads") === "1";
        } catch {
            return false;
        }
    });
    const toggleEncrypt = useCallback(() => {
        setEncryptUploads((t_prev) => {
            const next = !t_prev;
            try {
                localStorage.setItem("sgrn:encrypt-uploads", next ? "1" : "0");
            } catch {
                // storage unavailable — the toggle stays session-local
            }
            return next;
        });
    }, []);
    const file_input_ref = useRef<HTMLInputElement>(null);
    const folder_input_ref = useRef<HTMLInputElement>(null);

    const clearCompletedUploads = useCallback(() => {
        setUploadItems((t_prev) => t_prev.filter((t_i) => t_i.status !== "completed"));
    }, []);

    const updateItem = useCallback((t_id: string, t_patch: Partial<UploadProgressItem>) => {
        setUploadItems((t_prev) => t_prev.map((t_item) => (t_item.id === t_id ? { ...t_item, ...t_patch } : t_item)));
    }, []);

    const processSingleFile = useCallback(
        async (t_file: File) => {
            const id = createTransferId();
            const new_item: UploadProgressItem = {
                id,
                fileName: t_file.name,
                fileSize: t_file.size,
                status: "uploading",
                percent: 0,
                uploadedChunks: 0,
                totalChunks: Math.ceil(t_file.size / (5 * 1024 * 1024)) || 1,
            };

            setUploadItems((t_prev) => [new_item, ...t_prev]);

            try {
                if (t_file.size >= 5 * 1024 * 1024 || encrypt_uploads || t_current_scope === "domains") {
                    t_show_event("info", `Initiating ${encrypt_uploads ? "encrypted " : ""}chunked upload for ${t_file.name}...`);
                    const result = await uploadResumableDriveFile(
                        t_current_path,
                        t_file,
                        t_current_scope,
                        (t_progress) => {
                            updateItem(id, {
                                percent: t_progress.percent,
                                uploadedChunks: t_progress.uploadedChunks,
                                totalChunks: t_progress.totalChunks,
                                uploadedBytes: Math.round((t_file.size * t_progress.percent) / 100),
                            });
                        },
                        encrypt_uploads,
                    );
                    if (isError(result)) {
                        updateItem(id, { status: "error", errorMessage: result.error });
                        t_show_event("error", `${t_file.name}: ${result.error}`);
                        return;
                    }

                    updateItem(id, { status: "completed", percent: 100, uploadedBytes: t_file.size });
                    // The datastore policy is authoritative: a domain may reject encryption.
                    const stored_encrypted = result.data?.is_encrypted ?? encrypt_uploads;
                    if (encrypt_uploads && !stored_encrypted) {
                        t_show_event("info", `${t_file.name} uploaded (stored in plaintext: encryption is not allowed for this domain).`);
                    } else {
                        t_show_event(
                            "success",
                            `${t_file.name} uploaded successfully${stored_encrypted ? " (AES-256-GCM encrypted)" : ""}.`,
                        );
                    }
                    return;
                }

                const result = await uploadDriveFile(t_current_path, t_file, t_current_scope);
                if (isError(result)) {
                    updateItem(id, { status: "error", errorMessage: result.error });
                    t_show_event("error", `${t_file.name}: ${result.error}`);
                    return;
                }

                updateItem(id, { status: "completed", percent: 100, uploadedBytes: t_file.size });
                t_show_event(
                    "success",
                    `${t_file.name} uploaded successfully${describeStorageTrace(result.data.upload_mode, result.data.part_count)}`,
                );
            } catch (error: unknown) {
                const message = error instanceof Error ? error.message : String(error);
                updateItem(id, { status: "error", errorMessage: message });
                t_show_event("error", `${t_file.name}: ${message}`);
            }
        },
        [t_current_path, t_current_scope, t_show_event, updateItem, encrypt_uploads],
    );

    const processBatch = useCallback(
        async (t_files: File[], t_announce_folder = false): Promise<void> => {
            if (t_files.length === 0) return;
            const items: UploadProgressItem[] = t_files.map((t_file) => ({
                id: createTransferId(),
                fileName: t_file.name,
                fileSize: t_file.size,
                status: "uploading",
                percent: 0,
                uploadedChunks: 0,
                totalChunks: 1,
            }));
            setUploadItems((t_prev) => [...items, ...t_prev]);

            if (t_announce_folder) t_show_event("info", `Uploading folder structure (${t_files.length} files)...`);

            try {
                const result = await uploadDriveFilesBatch(t_current_path, t_files, t_current_scope);
                if (isError(result)) {
                    items.forEach((t_item) => updateItem(t_item.id, { status: "error", errorMessage: result.error }));
                    t_show_event("error", result.error);
                    return;
                }

                const { success_count, fail_count, results } = result.data;
                items.forEach((t_item, t_index) => {
                    const outcome = results[t_index];
                    if (!outcome || outcome.success === false || outcome.error) {
                        updateItem(t_item.id, {
                            status: "error",
                            errorMessage: outcome?.error || "The datastore did not confirm this upload.",
                        });
                    } else {
                        updateItem(t_item.id, { status: "completed", percent: 100, uploadedBytes: t_item.fileSize });
                    }
                });

                const summary = t_announce_folder ? "Folder uploaded" : `${success_count} file${success_count === 1 ? "" : "s"} uploaded`;
                t_show_event(
                    success_count > 0 ? "success" : "error",
                    success_count > 0
                        ? `${summary}${fail_count > 0 ? `, ${fail_count} failed` : ""}${summarizeBatchTrace(results)}`
                        : t_announce_folder
                          ? "Folder upload failed"
                          : `Failed to upload ${fail_count} files`,
                );
            } catch (error: unknown) {
                const message = error instanceof Error ? error.message : String(error);
                items.forEach((t_item) => updateItem(t_item.id, { status: "error", errorMessage: message }));
                t_show_event("error", message);
            }
        },
        [t_current_path, t_current_scope, t_show_event, updateItem],
    );

    const handleFileSelect = useCallback(
        async (t_event: React.ChangeEvent<HTMLInputElement>) => {
            const input = t_event.currentTarget;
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
                t_on_complete();
            }
        },
        [t_on_complete, processBatch, processSingleFile],
    );

    const handleFolderSelect = useCallback(
        async (t_event: React.ChangeEvent<HTMLInputElement>) => {
            const input = t_event.currentTarget;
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
                t_on_complete();
            }
        },
        [t_on_complete, processBatch],
    );

    const uploadFilesDirect = useCallback(
        async (t_files: File[]) => {
            if (t_files.length === 0) return;
            setUploading(true);
            try {
                if (t_files.length > 1) await processBatch(t_files);
                else await processSingleFile(t_files[0]);
            } finally {
                setUploading(false);
                t_on_complete();
            }
        },
        [t_on_complete, processBatch, processSingleFile],
    );

    const registerDownload = useCallback(
        async (t_file: DriveFile) => {
            const id = createTransferId();
            const new_item: UploadProgressItem = {
                id,
                fileName: t_file.name,
                fileSize: t_file.size || 0,
                status: "uploading",
                percent: 0,
                uploadedChunks: 1,
                totalChunks: 1,
                direction: "download",
            };

            setUploadItems((t_prev) => [new_item, ...t_prev]);
            t_show_event("info", `Downloading ${t_file.name}...`);

            try {
                const result = await downloadDriveFile(t_file.path, t_file.name, t_current_scope, 0, (t_received_bytes, t_total_bytes) => {
                    const total = t_total_bytes || t_file.size || t_received_bytes || 1;
                    const percent = Math.min(100, Math.max(0, Math.round((t_received_bytes / total) * 100)));
                    updateItem(id, { percent, uploadedBytes: t_received_bytes, fileSize: total });
                });

                if (isError(result)) {
                    updateItem(id, { status: "error", errorMessage: result.error });
                    t_show_event("error", result.error);
                    return;
                }

                updateItem(id, { status: "completed", percent: 100, uploadedBytes: t_file.size });
                t_show_event("success", `${t_file.name} downloaded successfully`);
            } catch (error: unknown) {
                const message = error instanceof Error ? error.message : String(error);
                updateItem(id, { status: "error", errorMessage: message });
                t_show_event("error", message);
            }
        },
        [t_current_scope, t_show_event, updateItem],
    );

    return {
        uploading,
        fileInputRef: file_input_ref,
        folderInputRef: folder_input_ref,
        handleFileSelect,
        handleFolderSelect,
        uploadFilesDirect,
        uploadItems: upload_items,
        clearCompletedUploads,
        registerDownload,
        encryptUploads: encrypt_uploads,
        toggleEncrypt,
    };
}
