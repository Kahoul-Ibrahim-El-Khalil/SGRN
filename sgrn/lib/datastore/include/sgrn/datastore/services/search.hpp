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
    std::string mode{"fts"}; // "fts" | "trigram"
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
    double rank{0.0};
    std::string snippet;
    std::optional<std::string> extracted_at;
    int64_t total_hits{0};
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

class SearchService {
public:
    SearchService() = default;

    /// Execute a 4-level permission-scoped (file, directory, domain, org)
    /// full-text or trigram search over indexed documents.
    drogon::Task<Result<SearchResponse, BackendError>> searchDocuments(const SearchActor& t_actor, const SearchQuery& t_query);

    /// Fetch the full extracted text and metadata for a single permitted document.
    drogon::Task<Result<IndexedDocumentContent, BackendError>> getDocumentContent(const SearchActor& t_actor, int64_t t_file_id);
};

} // namespace sgrn::datastore::services::search
