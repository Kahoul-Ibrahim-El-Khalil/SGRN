import { StorageBackendApiEndpoints } from "../backend/endpoints";
import { jsonBody, readBody, type ApiErrorBody } from "@/backend/api/fetcher";
import type { UploadCompleteRequest, UploadInitRequest } from "@sgrn/datastore/requests";
import type { UploadInitResponse, UploadCompleteResponse } from "@sgrn/types";
import { errorMessage } from "@/lib/errors";

export interface ChunkUploadProgress {
    uploadId: string;
    filename: string;
    totalSize: number;
    chunkSize: number;
    totalChunks: number;
    uploadedChunks: number;
    percent: number;
    status: "idle" | "uploading" | "paused" | "completed" | "error";
    error?: string;
}

export interface ResumableUploadReceipt {
    /** Whether the backend actually stored the file encrypted. May differ from the requested
     *  flag when the target domain's encryption_policy is `none` (requests are disregarded). */
    is_encrypted: boolean;
}

export class ResumableUploader {
    private file: File;
    private targetPath: string;
    private scope: string;
    private chunkSize: number; // default 5MB
    private uploadId: string | null = null;
    private status: ChunkUploadProgress["status"] = "idle";
    private onProgressCallback?: (progress: ChunkUploadProgress) => void;
    private isAborted = false;
    private encrypt: boolean = false;
    private serverEncrypted: boolean | null = null;

    constructor(
        t_file: File,
        t_target_path: string = "/",
        t_scope: string = "personal",
        t_chunk_size: number = 5 * 1024 * 1024,
        t_encrypt: boolean = false,
    ) {
        this.file = t_file;
        this.targetPath = t_target_path;
        this.scope = t_scope;
        this.chunkSize = t_chunk_size;
        this.encrypt = t_encrypt;
    }

    /** Server-reported encryption state for the completed upload, or null if unset. */
    public get serverIsEncrypted(): boolean | null {
        return this.serverEncrypted;
    }

    public onProgress(t_callback: (progress: ChunkUploadProgress) => void) {
        this.onProgressCallback = t_callback;
    }

    private emitProgress(t_uploaded_chunks: number, t_total_chunks: number, t_error?: string) {
        const percent = Math.min(100, Math.round((t_uploaded_chunks / Math.max(t_total_chunks, 1)) * 100));
        if (this.onProgressCallback) {
            this.onProgressCallback({
                uploadId: this.uploadId || "",
                filename: this.file.name,
                totalSize: this.file.size,
                chunkSize: this.chunkSize,
                totalChunks: t_total_chunks,
                uploadedChunks: t_uploaded_chunks,
                percent,
                status: this.status,
                error: t_error,
            });
        }
    }

    /** Upload a single chunk with retry-backoff on 429 / 5xx. */
    private async uploadChunkWithRetry(
        t_authenticated_fetch: (url: string, init?: RequestInit) => Promise<Response>,
        t_chunk_url: string,
        t_chunk_blob: Blob,
        t_chunk_idx: number,
        t_total_chunks: number,
    ): Promise<void> {
        const MAX_RETRIES = 5;
        const BASE_DELAY_MS = 1000;

        for (let attempt = 0; attempt <= MAX_RETRIES; attempt++) {
            if (this.isAborted) throw new Error("Upload aborted");

            const resp = await t_authenticated_fetch(t_chunk_url, {
                method: "PUT",
                headers: { "Content-Type": "application/octet-stream" },
                body: t_chunk_blob,
            });

            if (resp.ok) return;

            // 409 = duplicate — propagate immediately, no retry.
            if (resp.status === 409) {
                const body = await readBody<ApiErrorBody>(resp, {});
                throw new Error(errorMessage(body, "A file with that name already exists."));
            }

            // 429 = rate-limited — respect Retry-After header or use exponential backoff.
            if (resp.status === 429 && attempt < MAX_RETRIES) {
                const retry_after = parseInt(resp.headers.get("Retry-After") ?? "0", 10);
                const delay = retry_after > 0 ? retry_after * 1000 : Math.min(BASE_DELAY_MS * Math.pow(2, attempt), 30_000);
                await new Promise((t_r) => setTimeout(t_r, delay));
                continue;
            }

            // 5xx — retry with exponential backoff.
            if (resp.status >= 500 && attempt < MAX_RETRIES) {
                await new Promise((t_r) => setTimeout(t_r, Math.min(BASE_DELAY_MS * Math.pow(2, attempt), 30_000)));
                continue;
            }

            const body = await readBody<ApiErrorBody>(resp, {});
            throw new Error(errorMessage(body, `Chunk ${t_chunk_idx + 1}/${t_total_chunks} failed (HTTP ${resp.status})`));
        }
        throw new Error(`Chunk ${t_chunk_idx + 1}/${t_total_chunks} failed after retries`);
    }

    public async start(t_authenticated_fetch: (url: string, init?: RequestInit) => Promise<Response>): Promise<boolean> {
        this.status = "uploading";
        this.isAborted = false;

        const total_chunks = Math.ceil(this.file.size / this.chunkSize);
        let completed_chunks = 0;

        try {
            // 1. Initialize upload session
            const init_resp = await t_authenticated_fetch(StorageBackendApiEndpoints.UPLOAD_INIT, {
                method: "POST",
                ...jsonBody<UploadInitRequest>({
                    filename: this.file.name,
                    target_path: this.targetPath,
                    scope: this.scope,
                    mime_type: this.file.type || "application/octet-stream",
                    total_size: this.file.size,
                    chunk_size: this.chunkSize,
                    encrypt: this.encrypt,
                }),
            });

            // Backend error bodies are {"error": "...", "scope": "..."} — read
            // the `error` key so the real reason reaches the UI (not just the
            // generic HTTP-status line).
            if (!init_resp.ok) {
                const err_data = await readBody<ApiErrorBody>(init_resp, {});
                throw new Error(err_data.error || err_data.message || `Failed to initialize upload session (HTTP ${init_resp.status})`);
            }

            const init_data = await readBody<UploadInitResponse>(init_resp);
            this.uploadId = init_data.upload_id;
            // init answers the effective early: `required` upgrades, `none` downgrades.
            if (typeof init_data.is_encrypted === "boolean") {
                this.serverEncrypted = init_data.is_encrypted;
            }

            this.emitProgress(0, total_chunks);

            // 2. Upload chunks sequentially with per-chunk retry on transient errors
            for (let chunk_idx = 0; chunk_idx < total_chunks; chunk_idx++) {
                if (this.isAborted) return false;
                if ((this.status as string) === "paused") {
                    this.emitProgress(chunk_idx, total_chunks);
                    return false;
                }

                const start_byte = chunk_idx * this.chunkSize;
                const end_byte = Math.min(this.file.size, start_byte + this.chunkSize);
                const chunk_blob = this.file.slice(start_byte, end_byte);

                const chunk_url = `${StorageBackendApiEndpoints.UPLOAD_CHUNK}?upload_id=${encodeURIComponent(this.uploadId!)}&chunk_index=${chunk_idx}`;

                await this.uploadChunkWithRetry(t_authenticated_fetch, chunk_url, chunk_blob, chunk_idx, total_chunks);

                completed_chunks = chunk_idx + 1;
                this.emitProgress(completed_chunks, total_chunks);
            }

            // 3. Complete upload — server assembles chunks, hashes, and pushes to S3
            const complete_resp = await t_authenticated_fetch(StorageBackendApiEndpoints.UPLOAD_COMPLETE, {
                method: "POST",
                ...jsonBody<UploadCompleteRequest>({ upload_id: this.uploadId ?? "" }),
            });

            if (!complete_resp.ok) {
                const err_data = await readBody<ApiErrorBody>(complete_resp, {});
                throw new Error(err_data.error || err_data.message || `Failed to finalize upload (HTTP ${complete_resp.status})`);
            }

            // The completion receipt is authoritative for the encryption state.
            try {
                const complete_data = await readBody<UploadCompleteResponse>(complete_resp);
                if (typeof complete_data.is_encrypted === "boolean") {
                    this.serverEncrypted = complete_data.is_encrypted;
                }
            } catch {
                // receipt body is not strict JSON — keep the init-time value
            }

            this.status = "completed";
            this.emitProgress(total_chunks, total_chunks);
            return true;
        } catch (err: unknown) {
            this.status = "error";
            this.emitProgress(completed_chunks, total_chunks, errorMessage(err, "Upload error"));
            return false;
        }
    }

    public pause() {
        if (this.status === "uploading") {
            this.status = "paused";
        }
    }

    public abort() {
        this.isAborted = true;
        this.status = "idle";
    }
}
