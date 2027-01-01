import { StorageBackendApiEndpoints } from "./web";
import { authenticatedFetch, processResponse } from "./web";
import { jsonBody } from "./wire";
import type { SgrnResult } from "@sgrn/types";
import { ErrorScope } from "@sgrn/types";
import { AdminBackendApiEndpoints } from "./web";

export interface IndexedDocumentSummary {
  id: number;
  file_id: number;
  organisation: string;
  domain: string;
  full_path: string;
  extraction_status: string;
  extractor_version?: string | null;
  extracted_at?: string | null;
  extraction_error?: string | null;
  text_length: number;
  semantic_status?: "pending" | "indexed" | "failed" | "not_requested" | string;
  semantic_indexer_version?: string | null;
  semantic_chunker?: string | null;
  semantic_embedding_model?: string | null;
  semantic_chunk_count?: number;
  semantic_indexed_at?: string | null;
  semantic_error?: string | null;
}

export type SearchMode = "fts" | "trigram" | "semantic" | "hybrid";

export type IndexReadiness = "pending" | "partial" | "ready" | "failed";

/** One operator-facing state for the lexical + semantic indexing pipeline. */
export function indexReadiness(
  t_document: Pick<
    IndexedDocumentSummary,
    "extraction_status" | "semantic_status"
  >,
): IndexReadiness {
  if (
    t_document.extraction_status === "failed" ||
    t_document.semantic_status === "failed"
  )
    return "failed";
  if (t_document.extraction_status !== "extracted") return "pending";
  if (t_document.semantic_status === "indexed") return "ready";
  return "partial";
}

export interface IndexingStatusCounts {
  total: number;
  pending: number;
  extracted: number;
  failed: number;
  superseded: number;
  semantic_pending?: number;
  semantic_indexed?: number;
  semantic_failed?: number;
}

export interface IndexingStatusResponse {
  counts: IndexingStatusCounts;
  document?: IndexedDocumentSummary | null;
}

export interface SearchHit {
  document_id: number;
  file_id: number;
  organisation: string;
  domain: string;
  full_path: string;
  mime_type?: string | null;
  extension?: string | null;
  original_size: number;
  chunk_id?: number;
  chunk_index?: number;
  rank: number;
  snippet: string;
  extracted_at?: string | null;
  total_hits: number;
  retrieval_method?: string;
  extractor_version?: string | null;
  semantic_status?: string;
  semantic_embedding_model?: string | null;
  semantic_chunk_count?: number;
  semantic_indexed_at?: string | null;
}

export interface SearchResponse {
  query: string;
  mode: string;
  total_hits: number;
  hits: SearchHit[];
}

export interface IndexedDocumentContent {
  document_id: number;
  file_id: number;
  organisation: string;
  domain: string;
  full_path: string;
  mime_type?: string | null;
  extension?: string | null;
  format_hint?: string | null;
  extractor_version?: string | null;
  extracted_at?: string | null;
  content_text: string;
}

export interface SemanticChunkContent {
  chunk_id: number;
  file_id: number;
  chunk_index: number;
  full_path: string;
  content_text: string;
}

export interface IndexingJob {
  id: number;
  job_type: string;
  file_id: number;
  status: string;
  attempts: number;
  last_error: string;
  full_path?: string;
  domain?: string;
  created_at?: string;
  available_at?: string;
  locked_at?: string;
  completed_at?: string;
}

export interface QueueSummary {
  jobs: IndexingJob[];
  next_cursor: number;
  counts?: Record<string, number>;
}

async function request<T>(
  t_url: string,
  t_init?: RequestInit,
): Promise<SgrnResult<T>> {
  try {
    const res = await authenticatedFetch(t_url, t_init);
    return await processResponse<T>(res);
  } catch (e) {
    return {
      error: `Request failed: ${e instanceof Error ? e.message : String(e)}`,
      scope: ErrorScope.Network,
    };
  }
}

export function indexFile(
  t_fileId: number,
  t_force = true,
): Promise<SgrnResult<IndexedDocumentSummary>> {
  return request<IndexedDocumentSummary>(
    StorageBackendApiEndpoints.INDEXING_INDEX,
    {
      method: "POST",
      ...jsonBody({ file_id: t_fileId, force: t_force }),
    },
  );
}

export function bootstrapIndexing(
  t_params: {
    organisation?: string;
    domain?: string;
    path_prefix?: string;
  } = {},
) {
  return request<{ inserted_count: number }>(
    StorageBackendApiEndpoints.INDEXING_BOOTSTRAP,
    {
      method: "POST",
      ...jsonBody(t_params),
    },
  );
}

export function indexPending(t_limit = 25) {
  return request<{ processed: number; succeeded: number; failed: number }>(
    StorageBackendApiEndpoints.INDEXING_PENDING,
    {
      method: "POST",
      ...jsonBody({ limit: t_limit }),
    },
  );
}

export function fetchIndexingStatus(
  t_fileId?: number,
): Promise<SgrnResult<IndexingStatusResponse>> {
  const query =
    t_fileId !== undefined
      ? `?file_id=${encodeURIComponent(String(t_fileId))}`
      : "";
  return request<IndexingStatusResponse>(
    `${StorageBackendApiEndpoints.INDEXING_STATUS}${query}`,
  );
}

export function searchDocuments(t_params: {
  query: string;
  organisation?: string;
  domain?: string;
  path_prefix?: string;
  extension?: string;
  mode?: "fts" | "trigram";
  limit?: number;
  offset?: number;
}): Promise<SgrnResult<SearchResponse>> {
  return request<SearchResponse>(StorageBackendApiEndpoints.SEARCH, {
    method: "POST",
    ...jsonBody(t_params),
  });
}

/**
 * Operator-facing hybrid retrieval. The datastore remains the authority for
 * ACL-filtered lexical/fuzzy search; the prompt service supplies semantic
 * retrieval. Results are merged by file and ranked with normalized scores so
 * users do not have to understand the underlying index types.
 */
export async function searchHybridDocuments(t_params: {
  query: string;
  organisation?: string;
  domain?: string;
  path_prefix?: string;
  extension?: string;
  limit?: number;
  offset?: number;
}): Promise<SgrnResult<SearchResponse>> {
  const [fts, fuzzy, semantic] = await Promise.all([
    searchDocuments({ ...t_params, mode: "fts" }),
    searchDocuments({ ...t_params, mode: "trigram" }),
    searchSemanticDocuments(t_params),
  ]);
  const successful = [fts, fuzzy, semantic].filter((t_result) => t_result.data);
  if (successful.length === 0) {
    return {
      error:
        [fts, fuzzy, semantic]
          .map((t_result) => t_result.error)
          .filter(Boolean)
          .join("; ") || "Hybrid search failed",
      scope: ErrorScope.Network,
    };
  }

  const merged = new Map<number, SearchHit>();
  for (const [source, result] of [
    ["full_text", fts],
    ["fuzzy_trigram", fuzzy],
    ["semantic_vector", semantic],
  ] as const) {
    if (!result.data) continue;
    const max_rank = Math.max(
      ...result.data.hits.map((t_hit) => t_hit.rank),
      1,
    );
    for (const hit of result.data.hits) {
      const normalized = hit.rank / max_rank;
      const weight =
        source === "semantic_vector"
          ? 0.45
          : source === "full_text"
            ? 0.4
            : 0.15;
      const existing = merged.get(hit.file_id);
      if (!existing || normalized * weight > existing.rank) {
        merged.set(hit.file_id, {
          ...hit,
          rank: normalized * weight,
          retrieval_method: source,
        });
      } else if (
        existing.retrieval_method &&
        !existing.retrieval_method.includes(source)
      ) {
        existing.retrieval_method += `+${source}`;
      }
    }
  }
  const hits = [...merged.values()]
    .sort((t_a, t_b) => t_b.rank - t_a.rank)
    .slice(0, t_params.limit ?? 20);
  return {
    data: {
      query: t_params.query,
      mode: "hybrid",
      total_hits: merged.size,
      hits,
    },
  };
}

function promptApiBase(): string {
  const configured = import.meta.env.VITE_SGRN_PROMPT_API?.trim();
  if (configured) return configured.replace(/\/$/, "");
  return typeof window !== "undefined" &&
    window.location.pathname.startsWith("/sgrn/")
    ? "/sgrn/prompt-api"
    : "/prompt-api";
}

/** Semantic retrieval is mediated by the prompt service, which owns embeddings. */
export function searchSemanticDocuments(t_params: {
  query: string;
  organisation?: string;
  domain?: string;
  path_prefix?: string;
  extension?: string;
  limit?: number;
  offset?: number;
}): Promise<SgrnResult<SearchResponse>> {
  return request<SearchResponse>(`${promptApiBase()}/v1/knowledge/search`, {
    method: "POST",
    ...jsonBody(t_params),
  });
}

export function fetchSemanticChunk(
  t_chunkId: number,
): Promise<SgrnResult<SemanticChunkContent>> {
  return request<SemanticChunkContent>(
    `${StorageBackendApiEndpoints.SEARCH_CHUNK}?chunk_id=${encodeURIComponent(String(t_chunkId))}`,
  );
}

export function fetchIndexedDocument(
  t_fileId: number,
): Promise<SgrnResult<IndexedDocumentContent>> {
  return request<IndexedDocumentContent>(
    `${StorageBackendApiEndpoints.SEARCH_DOCUMENT}?file_id=${encodeURIComponent(String(t_fileId))}`,
  );
}

export interface SearchExportAuditRequest {
  export_id: string;
  query: string;
  mode: SearchMode;
  organisation?: string;
  domain?: string;
  path_prefix?: string;
  extension?: string;
  total_hits: number;
  requested_hits: number;
  include_originals: boolean;
  include_text: boolean;
  events_received: number;
  bytes_received: number;
  files_included: number;
  files_failed: number;
  truncated: boolean;
  cancelled: boolean;
}

export interface SearchExportAuditResponse {
  recorded: boolean;
  reconciled: boolean;
  server_events: number;
  server_bytes: number;
}

/** Record one audit summary for a finished (or cancelled) search export. */
export function recordSearchExport(
  t_report: SearchExportAuditRequest,
): Promise<SgrnResult<SearchExportAuditResponse>> {
  return request<SearchExportAuditResponse>(
    StorageBackendApiEndpoints.SEARCH_EXPORT_AUDIT,
    { method: "POST", ...jsonBody(t_report) },
  );
}

export function fetchIndexingJobs(): Promise<SgrnResult<IndexingJob[]>> {
  return request<IndexingJob[]>(AdminBackendApiEndpoints.INDEXING_JOBS);
}

export function fetchIndexingQueue(
  t_params: {
    status?: string;
    domain?: string;
    limit?: number;
    cursor?: number;
  } = {},
) {
  const query = new URLSearchParams();
  if (t_params.status && t_params.status !== "all")
    query.set("status", t_params.status);
  if (t_params.domain) query.set("domain", t_params.domain);
  query.set("limit", String(t_params.limit ?? 50));
  if (t_params.cursor) query.set("cursor", String(t_params.cursor));
  return request<QueueSummary>(`/api/v1/indexing/queue?${query.toString()}`);
}

export function clearIndexingQueue(
  t_params: {
    status?: "completed" | "failed" | "cancelled" | "all";
    include_pending?: boolean;
  } = {},
) {
  const query = new URLSearchParams();
  if (t_params.status) query.set("status", t_params.status);
  if (t_params.include_pending) query.set("include_pending", "true");
  const qs = query.toString();
  return request<{ deleted_count: number }>(
    `/api/v1/indexing/queue${qs ? `?${qs}` : ""}`,
    { method: "DELETE" },
  );
}
