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
}

export interface IndexingStatusCounts {
  total: number;
  pending: number;
  extracted: number;
  failed: number;
  superseded: number;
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
  rank: number;
  snippet: string;
  extracted_at?: string | null;
  total_hits: number;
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
  const query = t_fileId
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
  mode: "fts" | "trigram";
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
