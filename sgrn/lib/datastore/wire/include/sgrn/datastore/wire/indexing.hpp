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
    std::string mode{"fts"}; // "fts" | "trigram"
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
    double rank{0.0};
    std::string snippet{};
    std::optional<std::string> extracted_at{};
    int64_t total_hits{0};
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

} // namespace sgrn::datastore::indexing
