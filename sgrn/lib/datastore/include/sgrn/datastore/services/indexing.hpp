#pragma once

#include <drogon/orm/DbClient.h>
#include <drogon/utils/coroutine.h>
#include <sgrn/Result.hpp>
#include <sgrn/datastore/BackendError.hpp>
#include <sgrn/datastore/filters/indexing.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sgrn::datastore::services::indexing
{

using IndexingActor = ::sgrn::datastore::filters::HydratedAccessContext;

struct IndexingScope {
    std::optional<std::string> organisation;
    std::optional<std::string> domain;
    std::optional<int64_t> directory_id;
    std::optional<std::string> path_prefix;
    std::optional<int64_t> file_id;
};

struct IndexedDocumentSummary {
    int64_t id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::string full_path;
    std::string extraction_status;
    std::optional<std::string> extractor_version;
    std::optional<std::string> extracted_at;
    std::optional<std::string> extraction_error;
    int64_t text_length{0};
    std::string semantic_status{"pending"};
    std::optional<std::string> semantic_indexer_version;
    std::optional<std::string> semantic_chunker;
    std::optional<std::string> semantic_embedding_model;
    int32_t semantic_chunk_count{0};
    std::optional<std::string> semantic_indexed_at;
    std::optional<std::string> semantic_error;
};

struct BootstrapResult {
    int64_t inserted_count{0};
};

struct BatchIndexResult {
    int64_t processed{0};
    int64_t succeeded{0};
    int64_t failed{0};
    std::vector<IndexedDocumentSummary> documents;
};

struct IndexingStatusCounts {
    int64_t total{0};
    int64_t pending{0};
    int64_t extracted{0};
    int64_t failed{0};
    int64_t superseded{0};
    int64_t semantic_pending{0};
    int64_t semantic_indexed{0};
    int64_t semantic_failed{0};
};

struct IndexingStatusResponse {
    IndexingStatusCounts counts;
    std::optional<IndexedDocumentSummary> document;
};

class IndexingService {
public:
    IndexingService() = default;

    /// Idempotently populate `indexing.documents` from `storage.files` within the
    /// caller's permitted scope (org / domain / directory / file).
    drogon::Task<Result<BootstrapResult, BackendError>> bootstrapDocuments(const IndexingActor& t_actor, const IndexingScope& t_scope = {});

    /// Enqueue or mark a file as pending/superseded in `indexing.documents` using
    /// an existing DB client/transaction (used by storage upload/restore hooks).
    static drogon::Task<Result<void, BackendError>> enqueueFile(
        drogon::orm::DbClientPtr tsp_db, int64_t t_file_id, bool t_mark_superseded = false);

    /// Sync `indexing.documents.full_path` when a file or directory is moved/renamed.
    static drogon::Task<Result<void, BackendError>> syncFilePath(
        drogon::orm::DbClientPtr tsp_db, int64_t t_file_id, const std::string& t_new_full_path);

    /// Extract text for a single `storage.files.id` using Docling and persist
    /// into `indexing.documents` + `indexing.content`, enforcing 4-level ACLs.
    drogon::Task<Result<IndexedDocumentSummary, BackendError>> indexFile(
        const IndexingActor& t_actor, int64_t t_file_id, bool t_force = false);

    /// Index up to `t_limit` pending/superseded documents within the caller's
    /// permitted scope (org / domain / directory / file).
    drogon::Task<Result<BatchIndexResult, BackendError>> indexPending(
        const IndexingActor& t_actor, const IndexingScope& t_scope = {}, int32_t t_limit = 25);

    /// Query aggregate status counts within the caller's permitted scope, or a
    /// single file's indexing status when `t_scope.file_id` is provided.
    drogon::Task<Result<IndexingStatusResponse, BackendError>> getStatus(const IndexingActor& t_actor, const IndexingScope& t_scope = {});

    /// Remove a document from `indexing.documents` (cascades to `indexing.content`),
    /// enforcing file/directory/domain/org delete/write permissions.
    drogon::Task<Result<bool, BackendError>> removeDocument(const IndexingActor& t_actor, int64_t t_file_id);
};

} // namespace sgrn::datastore::services::indexing
