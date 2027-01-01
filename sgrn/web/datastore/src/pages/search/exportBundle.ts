// @/pages/search/exportBundle.ts
//
// Downloads for the Search tab: one original, one extracted-text file, or a ZIP
// bundle (manifest.json + originals + full text) of a whole result set.
// Zipping happens in the browser because /api/v1/storage/drive/zip is not
// implemented server-side.

import { authenticatedFetch, processResponse } from "@/backend/api/fetcher";
import { StorageBackendApiEndpoints } from "@/backend/endpoints";
import {
    recordSearchExport,
    searchDocuments,
    searchHybridDocuments,
    searchSemanticDocuments,
    type IndexedDocumentContent,
    type SearchHit,
} from "@/backend/api/indexing";

type Bytes = Uint8Array<ArrayBuffer>;

export type Outcome<T> = { ok: true; value: T } | { ok: false; error: string };

export interface BundleOptions {
    includeOriginals: boolean;
    includeText: boolean;
}

export interface BundleProgress {
    done: number;
    total: number;
}

export interface BundleQuery {
    query: string;
    mode: "fts" | "trigram" | "semantic" | "hybrid";
    organisation?: string;
    domain?: string;
    path_prefix?: string;
    extension?: string;
}

export interface BundleSummary {
    filename: string;
    included: number;
    failed: number;
    bytes: number;
    truncated: boolean;
    /** Correlates the per-file audit rows of this bundle (details.export_id). */
    exportId: string;
    /** The one-per-bundle summary row was accepted by the server. */
    audited: boolean;
    /** Client and server agree on how many files left the server; null when not audited. */
    reconciled: boolean | null;
}

interface ManifestEntry {
    file_id: number;
    document_id: number;
    organisation: string;
    domain: string;
    full_path: string;
    mime_type: string | null;
    extension: string | null;
    original_size: number;
    rank: number;
    extracted_at: string | null;
    extractor_version: string | null;
    original_path_in_zip: string | null;
    original_sha256: string | null;
    text_path_in_zip: string | null;
    text_sha256: string | null;
    text_chars: number | null;
    status: "ok" | "partial" | "failed";
    errors: string[];
}

/** Most hits an "all matches" export will collect. */
export const BUNDLE_MAX_HITS = 500;
/** Browser-side cap on the bytes placed in one bundle (JSZip holds them in memory). */
export const BUNDLE_MAX_BYTES = 256 * 1024 * 1024;

const FETCH_CONCURRENCY = 3;
const SEARCH_PAGE_SIZE = 100;
const MAX_ATTEMPTS = 4;
const RETRYABLE_STATUSES = new Set([429, 502, 503, 504]);

function fail(t_error: string): { ok: false; error: string } {
    return { ok: false, error: t_error };
}

function describeError(t_error: unknown): string {
    if (t_error instanceof DOMException && t_error.name === "AbortError") return "Cancelled";
    return t_error instanceof Error ? t_error.message : String(t_error);
}

function baseName(t_fullPath: string): string {
    const slash = t_fullPath.lastIndexOf("/");
    return slash < 0 ? t_fullPath : t_fullPath.slice(slash + 1);
}

function slug(t_text: string): string {
    const s = t_text
        .toLowerCase()
        .replace(/[^a-z0-9]+/g, "-")
        .replace(/^-+|-+$/g, "")
        .slice(0, 40);
    return s || "query";
}

/** Zip-entry segments with no traversal, control characters or reserved characters. */
function safeSegments(t_path: string): string[] {
    return t_path
        .split(/[\\/]+/)
        .map((t_s) => t_s.replace(/[\u0000-\u001f<>:"|?*]/g, "_").trim())
        .filter((t_s) => t_s !== "" && t_s !== "." && t_s !== "..");
}

function uniqueZipPath(
    t_root: string,
    t_domain: string,
    t_fullPath: string,
    t_fileId: number,
    t_suffix: string,
    t_used: Set<string>,
): string {
    const stem = [t_root, ...safeSegments(t_domain), ...safeSegments(t_fullPath)].join("/");
    let candidate = `${stem}${t_suffix}`;
    if (t_used.has(candidate.toLowerCase())) candidate = `${stem}__${t_fileId}${t_suffix}`;
    t_used.add(candidate.toLowerCase());
    return candidate;
}

async function sha256Hex(t_bytes: Bytes): Promise<string | null> {
    // crypto.subtle only exists in secure contexts (https / localhost).
    if (typeof crypto === "undefined" || !crypto.subtle) return null;
    const digest = await crypto.subtle.digest("SHA-256", t_bytes);
    return Array.from(new Uint8Array(digest), (t_b) => t_b.toString(16).padStart(2, "0")).join("");
}

/**
 * 128-bit random id sent as X-Export-Id on every fetch of one bundle, so the
 * server's per-file audit rows can be grouped and reconciled with the summary.
 * crypto.randomUUID() needs a secure context; getRandomValues() does not.
 */
function newExportId(): string {
    const bytes = new Uint8Array(16);
    crypto.getRandomValues(bytes);
    return Array.from(bytes, (t_b) => t_b.toString(16).padStart(2, "0")).join("");
}

function sleep(t_ms: number, t_signal?: AbortSignal): Promise<void> {
    return new Promise((t_resolve, t_reject) => {
        const onAbort = (): void => {
            window.clearTimeout(timer);
            t_reject(new DOMException("Aborted", "AbortError"));
        };
        const timer = window.setTimeout(() => {
            t_signal?.removeEventListener("abort", onAbort);
            t_resolve();
        }, t_ms);
        if (t_signal?.aborted) {
            onAbort();
            return;
        }
        t_signal?.addEventListener("abort", onAbort, { once: true });
    });
}

/**
 * GET with backoff on 429 / 502 / 503 / 504. nginx limits /api/v1/ to 30 r/s
 * (503, no Retry-After) and the app limiter answers 429 + Retry-After, so a
 * large export must tolerate both instead of failing files at random.
 */
async function fetchWithRetry(t_url: string, t_signal?: AbortSignal, t_exportId?: string): Promise<Response> {
    let attempt = 0;
    for (;;) {
        const res = await authenticatedFetch(t_url, {
            signal: t_signal,
            headers: t_exportId ? { "X-Export-Id": t_exportId } : undefined,
        });
        attempt++;
        if (!RETRYABLE_STATUSES.has(res.status) || attempt >= MAX_ATTEMPTS) return res;

        void res.body?.cancel();
        const retry_after = Number(res.headers.get("Retry-After"));
        const delay_ms = Number.isFinite(retry_after) && retry_after > 0 ? retry_after * 1000 : 500 * 2 ** attempt;
        await sleep(Math.min(delay_ms, 10_000), t_signal);
    }
}

export function saveBlob(t_blob: Blob, t_filename: string): void {
    const url = URL.createObjectURL(t_blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = t_filename;
    document.body.appendChild(a);
    a.click();
    document.body.removeChild(a);
    window.setTimeout(() => URL.revokeObjectURL(url), 1000);
}

/** Original bytes (decrypted + decompressed server-side), gated by the search ACL. */
export async function fetchOriginalBytes(t_fileId: number, t_signal?: AbortSignal, t_exportId?: string): Promise<Outcome<Bytes>> {
    try {
        const url = `${StorageBackendApiEndpoints.SEARCH_DOCUMENT_FILE}?file_id=${encodeURIComponent(String(t_fileId))}`;
        const res = await fetchWithRetry(url, t_signal, t_exportId);
        if (!res.ok) {
            const failure = await processResponse<unknown>(res);
            return fail(failure.error ?? `Download failed (HTTP ${res.status})`);
        }

        const bytes = new Uint8Array(await res.arrayBuffer());
        const expected = Number(res.headers.get("X-Original-Size"));
        if (Number.isFinite(expected) && expected > 0 && bytes.byteLength !== expected) {
            return fail(`Truncated transfer: expected ${expected} B, received ${bytes.byteLength} B`);
        }
        return { ok: true, value: bytes };
    } catch (e) {
        return fail(describeError(e));
    }
}

/** Full extracted text (no 1 MiB viewer truncation) plus indexing metadata. */
export async function fetchFullText(
    t_fileId: number,
    t_signal?: AbortSignal,
    t_exportId?: string,
): Promise<Outcome<IndexedDocumentContent>> {
    try {
        const url = `${StorageBackendApiEndpoints.SEARCH_DOCUMENT}?file_id=${encodeURIComponent(String(t_fileId))}&full=1`;
        const res = await fetchWithRetry(url, t_signal, t_exportId);
        const parsed = await processResponse<IndexedDocumentContent>(res);
        if (parsed.error !== undefined) return fail(parsed.error);
        if (!parsed.data || typeof parsed.data.content_text !== "string") return fail("Malformed extracted-text response");
        return { ok: true, value: parsed.data };
    } catch (e) {
        return fail(describeError(e));
    }
}

export async function downloadOriginal(t_hit: SearchHit): Promise<Outcome<void>> {
    const res = await fetchOriginalBytes(t_hit.file_id);
    if (!res.ok) return res;
    saveBlob(new Blob([res.value], { type: t_hit.mime_type ?? "application/octet-stream" }), baseName(t_hit.full_path));
    return { ok: true, value: undefined };
}

export async function downloadExtractedText(t_hit: SearchHit): Promise<Outcome<void>> {
    const res = await fetchFullText(t_hit.file_id);
    if (!res.ok) return res;
    saveBlob(new Blob([res.value.content_text], { type: "text/plain;charset=utf-8" }), `${baseName(t_hit.full_path)}.txt`);
    return { ok: true, value: undefined };
}

/** Pages through the search (server clamps to 100 per page) until `t_cap` hits or the end. */
export async function collectAllHits(
    t_query: BundleQuery,
    t_cap: number = BUNDLE_MAX_HITS,
    t_signal?: AbortSignal,
): Promise<Outcome<{ hits: SearchHit[]; total: number }>> {
    const hits: SearchHit[] = [];
    let total = 0;
    let offset = 0;

    while (hits.length < t_cap) {
        if (t_signal?.aborted) return fail("Cancelled");
        const res =
            t_query.mode === "semantic"
                ? await searchSemanticDocuments({
                      query: t_query.query,
                      organisation: t_query.organisation,
                      domain: t_query.domain,
                      path_prefix: t_query.path_prefix,
                      extension: t_query.extension,
                      limit: SEARCH_PAGE_SIZE,
                      offset,
                  })
                : t_query.mode === "hybrid"
                  ? await searchHybridDocuments({
                        query: t_query.query,
                        organisation: t_query.organisation,
                        domain: t_query.domain,
                        path_prefix: t_query.path_prefix,
                        extension: t_query.extension,
                        limit: SEARCH_PAGE_SIZE,
                        offset,
                    })
                  : await searchDocuments({
                        query: t_query.query,
                        organisation: t_query.organisation,
                        domain: t_query.domain,
                        path_prefix: t_query.path_prefix,
                        extension: t_query.extension,
                        mode: t_query.mode,
                        limit: Math.min(SEARCH_PAGE_SIZE, t_cap - hits.length),
                        offset,
                    });
        if (res.error !== undefined) return fail(res.error);
        if (!res.data) return fail("Search failed");

        total = res.data.total_hits;
        hits.push(...res.data.hits);
        offset += res.data.hits.length;
        if (res.data.hits.length === 0 || offset >= total) break;
    }
    return { ok: true, value: { hits, total } };
}

/**
 * Builds <root>.zip holding manifest.json, files/<domain>/<path> (originals)
 * and text/<domain>/<path>.txt (full extracted text), then saves it. Every
 * entry carries a SHA-256 in the manifest so the bundle can be verified later.
 */
export async function downloadResultsBundle(
    t_hits: readonly SearchHit[],
    t_query: BundleQuery & { total_hits: number },
    t_options: BundleOptions,
    t_onProgress?: (t_progress: BundleProgress) => void,
    t_signal?: AbortSignal,
): Promise<Outcome<BundleSummary>> {
    if (t_hits.length === 0) return fail("Nothing to export");
    if (!t_options.includeOriginals && !t_options.includeText) return fail("Choose originals, text, or both");

    const { default: JSZip } = await import("jszip");
    const zip = new JSZip();

    const generatedAt = new Date();
    const stamp = generatedAt.toISOString().replace(/[-:]/g, "").replace(/\..+$/, "").replace("T", "-");
    const root = `search-${slug(t_query.query)}-${stamp}`;
    const filename = `${root}.zip`;
    const encoder = new TextEncoder();
    const exportId = newExportId();

    const used = new Set<string>();
    const entries: ManifestEntry[] = new Array<ManifestEntry>(t_hits.length);
    const requested = (t_options.includeOriginals ? 1 : 0) + (t_options.includeText ? 1 : 0);
    let total_bytes = 0;
    let truncated = false;
    let done = 0;
    let next = 0;
    // What the server actually sent (counted at receipt, before any size-limit skip);
    // reconciled against the server's own per-file audit rows in the summary.
    let eventsReceived = 0;
    let bytesReceived = 0;

    const processHit = async (t_index: number): Promise<void> => {
        const hit = t_hits[t_index];
        const [original, text] = await Promise.all([
            t_options.includeOriginals ? fetchOriginalBytes(hit.file_id, t_signal, exportId) : Promise.resolve(null),
            t_options.includeText ? fetchFullText(hit.file_id, t_signal, exportId) : Promise.resolve(null),
        ]);
        const received_text = text && text.ok ? encoder.encode(text.value.content_text) : null;
        if (original && original.ok) {
            eventsReceived++;
            bytesReceived += original.value.byteLength;
        }
        if (received_text) {
            eventsReceived++;
            bytesReceived += received_text.byteLength;
        }
        if (t_signal?.aborted) return;

        const entry: ManifestEntry = {
            file_id: hit.file_id,
            document_id: hit.document_id,
            organisation: hit.organisation,
            domain: hit.domain,
            full_path: hit.full_path,
            mime_type: hit.mime_type ?? null,
            extension: hit.extension ?? null,
            original_size: hit.original_size,
            rank: hit.rank,
            extracted_at: hit.extracted_at ?? null,
            extractor_version: text && text.ok ? (text.value.extractor_version ?? null) : null,
            original_path_in_zip: null,
            original_sha256: null,
            text_path_in_zip: null,
            text_sha256: null,
            text_chars: null,
            status: "failed",
            errors: [],
        };
        let succeeded = 0;

        if (original) {
            if (!original.ok) {
                entry.errors.push(`original: ${original.error}`);
            } else if (total_bytes + original.value.byteLength > BUNDLE_MAX_BYTES) {
                truncated = true;
                entry.errors.push("original: skipped, bundle size limit reached");
            } else {
                total_bytes += original.value.byteLength; // reserve before awaiting
                const sha = await sha256Hex(original.value);
                const path = uniqueZipPath(`${root}/files`, hit.domain, hit.full_path, hit.file_id, "", used);
                zip.file(path, original.value, { compression: "STORE" });
                entry.original_path_in_zip = path;
                entry.original_sha256 = sha;
                succeeded++;
            }
        }

        if (text) {
            if (!text.ok) {
                entry.errors.push(`text: ${text.error}`);
            } else {
                const text_bytes = received_text ?? encoder.encode(text.value.content_text);
                if (total_bytes + text_bytes.byteLength > BUNDLE_MAX_BYTES) {
                    truncated = true;
                    entry.errors.push("text: skipped, bundle size limit reached");
                } else {
                    total_bytes += text_bytes.byteLength;
                    const sha = await sha256Hex(text_bytes);
                    const path = uniqueZipPath(`${root}/text`, hit.domain, hit.full_path, hit.file_id, ".txt", used);
                    zip.file(path, text_bytes, { compression: "DEFLATE", compressionOptions: { level: 6 } });
                    entry.text_path_in_zip = path;
                    entry.text_sha256 = sha;
                    entry.text_chars = text.value.content_text.length;
                    succeeded++;
                }
            }
        }

        entry.status = succeeded === requested ? "ok" : succeeded > 0 ? "partial" : "failed";
        entries[t_index] = entry;
        done++;
        t_onProgress?.({ done, total: t_hits.length });
    };

    const worker = async (): Promise<void> => {
        while (!t_signal?.aborted) {
            const index = next++;
            if (index >= t_hits.length) return;
            await processHit(index);
        }
    };

    // One summary row per bundle (also for cancelled or failed ones that already pulled data).
    // Never throws: the per-file rows are the authoritative record, this only adds context.
    const reportExport = async (t_cancelled: boolean): Promise<{ audited: boolean; reconciled: boolean | null }> => {
        try {
            const failed_count = entries.filter((t_e) => t_e.status === "failed").length;
            const included_count = entries.filter((t_e) => t_e.status !== "failed").length;
            const res = await recordSearchExport({
                export_id: exportId,
                query: t_query.query,
                mode: t_query.mode,
                organisation: t_query.organisation,
                domain: t_query.domain,
                path_prefix: t_query.path_prefix,
                extension: t_query.extension,
                total_hits: t_query.total_hits,
                requested_hits: t_hits.length,
                include_originals: t_options.includeOriginals,
                include_text: t_options.includeText,
                events_received: eventsReceived,
                bytes_received: bytesReceived,
                files_included: included_count,
                files_failed: failed_count,
                truncated,
                cancelled: t_cancelled,
            });
            if (res.error !== undefined || !res.data) return { audited: false, reconciled: null };
            return { audited: res.data.recorded, reconciled: res.data.reconciled };
        } catch {
            return { audited: false, reconciled: null };
        }
    };

    try {
        await Promise.all(Array.from({ length: Math.min(FETCH_CONCURRENCY, t_hits.length) }, worker));
        if (t_signal?.aborted) {
            if (eventsReceived > 0) await reportExport(true);
            return fail("Cancelled");
        }

        const manifest = {
            schema_version: 1,
            generator: "sgrn-datastore search export",
            generated_at: generatedAt.toISOString(),
            query: {
                query: t_query.query,
                mode: t_query.mode,
                organisation: t_query.organisation ?? null,
                domain: t_query.domain ?? null,
                path_prefix: t_query.path_prefix ?? null,
                extension: t_query.extension ?? null,
            },
            total_hits: t_query.total_hits,
            exported_hits: t_hits.length,
            options: t_options,
            truncated_by_size_limit: truncated,
            export_id: exportId,
            files: entries,
        };
        zip.file(`${root}/manifest.json`, JSON.stringify(manifest, null, 2), { compression: "DEFLATE" });

        const blob = await zip.generateAsync({ type: "blob", streamFiles: true, compression: "STORE" });
        if (t_signal?.aborted) {
            if (eventsReceived > 0) await reportExport(true);
            return fail("Cancelled");
        }
        saveBlob(blob, filename);

        const failed = entries.filter((t_e) => t_e.status === "failed").length;
        const audit = await reportExport(false);
        return {
            ok: true,
            value: {
                filename,
                included: entries.length - failed,
                failed,
                bytes: total_bytes,
                truncated,
                exportId,
                audited: audit.audited,
                reconciled: audit.reconciled,
            },
        };
    } catch (e) {
        if (eventsReceived > 0) await reportExport(false);
        return fail(describeError(e));
    }
}
