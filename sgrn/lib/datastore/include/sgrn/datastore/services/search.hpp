#pragma once

#include <drogon/utils/coroutine.h>
#include <sgrn/Result.hpp>
#include <sgrn/datastore/BackendError.hpp>
#include <sgrn/datastore/filters/indexing.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sgrn::datastore::services::search
{

using SearchActor = ::sgrn::datastore::filters::HydratedAccessContext;

struct SearchQuery {
    std::string query;
    std::optional<std::string> organisation;
    std::optional<std::string> domain;
    std::optional<int64_t> directory_id;
    std::optional<std::string> path_prefix;
    std::optional<int64_t> file_id;
    std::optional<std::string> extension;
    std::string mode{"fts"};              // "fts" | "trigram" | "semantic"
    std::optional<std::string> embedding; // pgvector literal, supplied by an embedding worker
    int32_t limit{20};
    int32_t offset{0};
};

struct SearchHit {
    int64_t document_id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::string full_path;
    std::optional<std::string> mime_type;
    std::optional<std::string> extension;
    int64_t original_size{0};
    int64_t chunk_id{0};
    int32_t chunk_index{0};
    double rank{0.0};
    std::string snippet;
    std::optional<std::string> extracted_at;
    int64_t total_hits{0};
    std::string retrieval_method{};
    std::optional<std::string> extractor_version{};
    std::string semantic_status{"pending"};
    std::optional<std::string> semantic_embedding_model{};
    int32_t semantic_chunk_count{0};
    std::optional<std::string> semantic_indexed_at{};
};

struct SearchResponse {
    std::string query;
    std::string mode;
    int64_t total_hits{0};
    std::vector<SearchHit> hits;
};

struct IndexedDocumentContent {
    int64_t document_id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::string full_path;
    std::optional<std::string> mime_type;
    std::optional<std::string> extension;
    std::optional<std::string> format_hint;
    std::optional<std::string> extractor_version;
    std::optional<std::string> extracted_at;
    std::string content_text;
};

struct SemanticChunkContent {
    int64_t chunk_id{0};
    int64_t file_id{0};
    int32_t chunk_index{0};
    std::string full_path;
    std::string content_text;
};

/// Original file bytes (decrypted and decompressed) for a permitted search hit.
struct DownloadedFile {
    int64_t file_id{0};
    std::string name;
    std::string mime_type;
    std::string bytes;
    // Owner coordinates, so the handler can append the audit row to the data owner's chain.
    std::string organisation;
    std::string domain;
    std::string full_path;
};

/// Totals of the per-file audit rows that share one export id (see summarizeExport).
struct ExportAuditTotals {
    int64_t events{0};
    int64_t bytes{0};
};

class SearchService {
public:
    SearchService() = default;

    /// Execute a 4-level permission-scoped (file, directory, domain, org)
    /// full-text or trigram search over indexed documents.
    drogon::Task<Result<SearchResponse, BackendError>> searchDocuments(const SearchActor& t_actor, const SearchQuery& t_query);

    /// Fetch the extracted text and metadata for a single permitted document.
    /// The text is truncated to 1 MiB unless `t_full` is set (used by exports).
    drogon::Task<Result<IndexedDocumentContent, BackendError>> getDocumentContent(
        const SearchActor& t_actor, int64_t t_file_id, bool t_full = false);

    /// Fetch one permitted semantic chunk from its Garage object bundle.
    drogon::Task<Result<SemanticChunkContent, BackendError>> getSemanticChunk(const SearchActor& t_actor, int64_t t_chunk_id);
    drogon::Task<Result<std::vector<SemanticChunkContent>, BackendError>> getSemanticChunks(
        const SearchActor& t_actor, const std::vector<int64_t>& t_chunk_ids);

    /// Reassemble the original file bytes of a permitted document. Access is
    /// decided by the same search ACL as getDocumentContent (read + search
    /// capability), so a search hit can never expose bytes Drive would refuse.
    drogon::Task<Result<DownloadedFile, BackendError>> downloadOriginal(const SearchActor& t_actor, int64_t t_file_id);

    /// Count and sum the successful per-file download / text-export audit rows
    /// one actor recorded under `t_export_id`. Lets the export summary row carry
    /// server-verified numbers next to what the browser reports.
    drogon::Task<Result<ExportAuditTotals, BackendError>> summarizeExport(
        const std::string& t_actor_type, int32_t t_actor_id, const std::string& t_export_id);
};

} // namespace sgrn::datastore::services::search
