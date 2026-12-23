#pragma once
// indexing.hpp — indexing & search wire types shared by server and clients.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sgrn::datastore::indexing
{

struct IndexingScopeRequest {
    std::optional<std::string> organisation{};
    std::optional<std::string> domain{};
    std::optional<int64_t> directory_id{};
    std::optional<std::string> path_prefix{};
    std::optional<int64_t> file_id{};
};

struct IndexFileRequest {
    int64_t file_id{0};
    bool force{false};
};

struct IndexPendingRequest {
    std::optional<std::string> organisation{};
    std::optional<std::string> domain{};
    std::optional<int64_t> directory_id{};
    std::optional<std::string> path_prefix{};
    int32_t limit{25};
};

struct IndexedDocumentSummary {
    int64_t id{0};
    int64_t file_id{0};
    std::string organisation{};
    std::string domain{};
    std::string full_path{};
    std::string extraction_status{};
    std::optional<std::string> extractor_version{};
    std::optional<std::string> extracted_at{};
    std::optional<std::string> extraction_error{};
    int64_t text_length{0};
    std::string semantic_status{"pending"};
    std::optional<std::string> semantic_indexer_version{};
    std::optional<std::string> semantic_chunker{};
    std::optional<std::string> semantic_embedding_model{};
    int32_t semantic_chunk_count{0};
    std::optional<std::string> semantic_indexed_at{};
    std::optional<std::string> semantic_error{};
};

struct BootstrapResult {
    int64_t inserted_count{0};
};

struct BatchIndexResult {
    int64_t processed{0};
    int64_t succeeded{0};
    int64_t failed{0};
    std::vector<IndexedDocumentSummary> documents{};
};

struct IndexingStatusCounts {
    int64_t total{0};
    int64_t pending{0};
    int64_t extracted{0};
    int64_t failed{0};
    int64_t superseded{0};
};

struct IndexingStatusResponse {
    IndexingStatusCounts counts{};
    std::optional<IndexedDocumentSummary> document{};
};

struct SearchRequest {
    std::string query{};
    std::optional<std::string> organisation{};
    std::optional<std::string> domain{};
    std::optional<int64_t> directory_id{};
    std::optional<std::string> path_prefix{};
    std::optional<int64_t> file_id{};
    std::optional<std::string> extension{};
    std::string mode{"fts"};                // "fts" | "trigram" | "semantic" | "hybrid"
    std::optional<std::string> embedding{}; // pgvector literal supplied by an embedding service
    int32_t limit{20};
    int32_t offset{0};
};

struct SearchHit {
    int64_t document_id{0};
    int64_t file_id{0};
    std::string organisation{};
    std::string domain{};
    std::string full_path{};
    std::optional<std::string> mime_type{};
    std::optional<std::string> extension{};
    int64_t original_size{0};
    int64_t chunk_id{0};
    int32_t chunk_index{0};
    double rank{0.0};
    std::string snippet{};
    std::optional<std::string> extracted_at{};
    int64_t total_hits{0};
    std::string retrieval_method{}; // full_text | fuzzy_trigram | semantic_vector
    std::optional<std::string> extractor_version{};
    std::string semantic_status{"pending"};
    std::optional<std::string> semantic_embedding_model{};
    int32_t semantic_chunk_count{0};
    std::optional<std::string> semantic_indexed_at{};
};

struct SearchResponse {
    std::string query{};
    std::string mode{};
    int64_t total_hits{0};
    std::vector<SearchHit> hits{};
};

struct IndexedDocumentContent {
    int64_t document_id{0};
    int64_t file_id{0};
    std::string organisation{};
    std::string domain{};
    std::string full_path{};
    std::optional<std::string> mime_type{};
    std::optional<std::string> extension{};
    std::optional<std::string> format_hint{};
    std::optional<std::string> extractor_version{};
    std::optional<std::string> extracted_at{};
    std::string content_text{};
};

/// One-per-bundle summary a browser reports after a search export. The server
/// reconciles it against the per-file audit rows that share `export_id`.
struct SearchExportAuditRequest {
    std::string export_id{};
    std::string query{};
    std::string mode{"fts"}; // "fts" | "trigram"
    std::optional<std::string> organisation{};
    std::optional<std::string> domain{};
    std::optional<std::string> path_prefix{};
    std::optional<std::string> extension{};
    int32_t total_hits{0};
    int32_t requested_hits{0};
    bool include_originals{false};
    bool include_text{false};
    int32_t events_received{0}; // successful file/text fetches the client counted
    int64_t bytes_received{0};
    int32_t files_included{0};
    int32_t files_failed{0};
    bool truncated{false};
    bool cancelled{false};
};

struct SearchExportAuditResponse {
    bool recorded{false};
    bool reconciled{false}; // client events_received == server-recorded events
    int64_t server_events{0};
    int64_t server_bytes{0};
};

} // namespace sgrn::datastore::indexing
