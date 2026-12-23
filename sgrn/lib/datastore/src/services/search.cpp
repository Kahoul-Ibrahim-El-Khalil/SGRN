#include <sgrn/datastore/services/search.hpp>

#include <sgrn/datastore/core/db.hpp>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/crypto/key-store.hpp>
#include <sgrn/datastore/plugins/aws/S3Client.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/crypto.hpp>
#include <sgrn/utils/mime.hpp>

#include <json/json.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace sgrn::datastore::services::search
{

using drogon::Task;
namespace
{

struct DocumentContentCheckRow {
    int64_t document_id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::optional<int32_t> domain_id;
    std::string full_path;
    std::optional<int32_t> owner_user_id;
    std::optional<int32_t> owner_service_id;
    std::optional<std::string> mime_type;
    std::optional<std::string> extension;
    std::optional<std::string> format_hint;
    std::optional<std::string> extractor_version;
    std::optional<std::string> extracted_at;
    std::string content_text;
};

struct SemanticChunkMetaRow {
    int64_t chunk_id{0};
    int64_t file_id{0};
    int32_t chunk_index{0};
    std::string bucket;
    std::string object_key;
    std::string organisation;
    std::string domain;
    std::optional<int32_t> domain_id;
    std::string full_path;
    std::optional<int32_t> owner_user_id;
    std::optional<int32_t> owner_service_id;
};

static constexpr char kGetSemanticChunksMetaQuery[] =
    "SELECT sc.id AS chunk_id, sc.file_id, sc.chunk_index, sc.object_bucket AS bucket, sc.object_key, "
    "       coalesce(dom.organisation, u.organisation, a.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, f.domain_id, f.full_path, "
    "       f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id "
    "FROM indexing.semantic_chunks sc JOIN storage.files f ON f.id = sc.file_id "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "WHERE sc.id = ANY($1::bigint[]) ORDER BY sc.id";

// Full-text search (`content_tsv @@ websearch_to_tsquery`).
// Shares the 6-branch ACL predicate with kSearchTrigramQuery:
//   $8 (admin_level): >=3 platform, >=2 org, 1 domain-admin ($13 CSV domain IDs),
//   or personal owner ($10/$11), service owner ($12), or paired newline-delimited
//   (domain, allowed_subpath) grants ($14/$15) unpacked via unnest().
// The coalesce subqueries cross-check d.organisation/d.domain against live ownership.
static constexpr char kSearchFtsQuery[] =
    "WITH q AS (SELECT websearch_to_tsquery('simple', unaccent($2::text)) AS tsq) "
    "SELECT d.id AS document_id, d.file_id, d.organisation, d.domain, d.full_path, "
    "       d.mime_type, d.extension, d.original_size, 0::bigint AS chunk_id, 0::int AS chunk_index, "
    "       ts_rank_cd(b.content_tsv, q.tsq)::float8 AS rank, "
    "       ts_headline('simple', b.content_text, q.tsq, 'StartSel=«,StopSel=»,MaxFragments=2,MaxWords=30,MinWords=10') AS "
    "snippet, "
    "       d.extracted_at::text AS extracted_at, count(*) OVER()::bigint AS total_hits, "
    "       'full_text'::text AS retrieval_method, d.extractor_version, d.semantic_status, "
    "       d.semantic_embedding_model, d.semantic_chunk_count, d.semantic_indexed_at::text AS semantic_indexed_at "
    "FROM indexing.documents d "
    "JOIN indexing.content c ON c.document_id = d.id "
    "JOIN indexing.content_blobs b ON b.content_sha512 = c.text_blob_sha512 "
    "JOIN storage.files f ON f.id = d.file_id "
    "CROSS JOIN q "
    "WHERE ($1::text = '' OR d.organisation = $1::text) "
    "  AND d.organisation = coalesce((SELECT dom.organisation FROM core.domains dom WHERE dom.id = f.domain_id), (SELECT u.organisation "
    "FROM core.users u WHERE u.id = f.user_id), (SELECT a.organisation FROM core.automated_services a WHERE a.id = "
    "f.automated_service_id)) "
    "  AND d.domain = coalesce((SELECT dom.name FROM core.domains dom WHERE dom.id = f.domain_id), f.domain, (SELECT u.domain FROM "
    "core.users u WHERE u.id = f.user_id), 'default') "
    "  AND d.extraction_status = 'extracted' "
    "  AND ($3::text = '' OR d.domain = $3::text) "
    "  AND ($4::bigint = 0 OR f.directory_id = $4::bigint) "
    "  AND ($5::text = '' OR d.full_path = $5::text OR starts_with(d.full_path, rtrim($5::text, '/') || '/')) "
    "  AND ($6::bigint = 0 OR d.file_id = $6::bigint) "
    "  AND ($7::text = '' OR lower(coalesce(d.extension, '')) = lower($7::text)) "
    "  AND ("
    "       $8::int >= 3 "
    "    OR ($8::int >= 2 AND d.organisation = $9::text) "
    "    OR ($8::int = 1 AND d.organisation = $9::text "
    "        AND f.domain_id = ANY(string_to_array(nullif($13::text, ''), ',')::int[])) "
    "    OR (d.organisation = $9::text AND f.user_id = $10::int AND f.domain IS NULL AND $11::boolean = true) "
    "    OR (d.organisation = $9::text AND $12::int > 0 AND f.automated_service_id = $12::int) "
    "    OR (d.organisation = $9::text AND f.domain IS NOT NULL "
    "        AND exists (SELECT 1 FROM unnest(string_to_array(nullif($14::text, ''), E'\\n'), "
    "                                       string_to_array(nullif($15::text, ''), E'\\n')) AS g(dom, sub) "
    "                    WHERE g.dom = d.domain "
    "                      AND (g.sub = '/' OR d.full_path = g.sub "
    "                           OR starts_with(d.full_path, rtrim(g.sub, '/') || '/'))))"
    "  ) "
    "  AND b.content_tsv @@ q.tsq "
    "ORDER BY rank DESC, d.extracted_at DESC "
    "LIMIT $16::int OFFSET $17::int";

// Trigram/fuzzy search: `left(b.content_text, 65536)` intentionally matches the
// expression GIN index `idx_content_blob_search_text_trgm_gin` to avoid seq scans.
// Return raw typed columns over PG's binary protocol so sgrn::orm::fromResult
// maps directly into SearchHit structs without DB-side JSON serialization.
// Explicit ::int / ::bigint casts keep binary bind widths unambiguous (e.g. LIMIT/OFFSET).
static constexpr char kSearchTrigramQuery[] =
    "SELECT d.id AS document_id, d.file_id, d.organisation, d.domain, d.full_path, "
    "       d.mime_type, d.extension, d.original_size, 0::bigint AS chunk_id, 0::int AS chunk_index, "
    "       similarity(left(b.content_text, 65536), $2)::float8 AS rank, "
    "       left(b.content_text, 280) AS snippet, "
    "       d.extracted_at::text AS extracted_at, count(*) OVER()::bigint AS total_hits, "
    "       'fuzzy_trigram'::text AS retrieval_method, d.extractor_version, d.semantic_status, "
    "       d.semantic_embedding_model, d.semantic_chunk_count, d.semantic_indexed_at::text AS semantic_indexed_at "
    "FROM indexing.documents d "
    "JOIN indexing.content c ON c.document_id = d.id "
    "JOIN indexing.content_blobs b ON b.content_sha512 = c.text_blob_sha512 "
    "JOIN storage.files f ON f.id = d.file_id "
    "WHERE ($1 = '' OR d.organisation = $1) "
    "  AND d.organisation = coalesce((SELECT dom.organisation FROM core.domains dom WHERE dom.id = f.domain_id), (SELECT u.organisation "
    "FROM core.users u WHERE u.id = f.user_id), (SELECT a.organisation FROM core.automated_services a WHERE a.id = "
    "f.automated_service_id)) "
    "  AND d.domain = coalesce((SELECT dom.name FROM core.domains dom WHERE dom.id = f.domain_id), f.domain, (SELECT u.domain FROM "
    "core.users u WHERE u.id = f.user_id), 'default') "
    "  AND d.extraction_status = 'extracted' "
    "  AND ($3 = '' OR d.domain = $3) "
    "  AND ($4::bigint = 0 OR f.directory_id = $4) "
    "  AND ($5 = '' OR d.full_path = $5 OR starts_with(d.full_path, rtrim($5, '/') || '/')) "
    "  AND ($6::bigint = 0 OR d.file_id = $6) "
    "  AND ($7 = '' OR lower(coalesce(d.extension, '')) = lower($7)) "
    "  AND ("
    "       $8::int >= 3 "
    "    OR ($8::int >= 2 AND d.organisation = $9) "
    "    OR ($8::int = 1 AND d.organisation = $9 "
    "        AND f.domain_id = ANY(string_to_array(nullif($13, ''), ',')::int[])) "
    "    OR (d.organisation = $9 AND f.user_id = $10 AND f.domain IS NULL AND $11::boolean = true) "
    "    OR (d.organisation = $9 AND $12::int > 0 AND f.automated_service_id = $12) "
    "    OR (d.organisation = $9 AND f.domain IS NOT NULL "
    "        AND exists (SELECT 1 FROM unnest(string_to_array(nullif($14, ''), E'\\n'), "
    "                                       string_to_array(nullif($15, ''), E'\\n')) AS g(dom, sub) "
    "                    WHERE g.dom = d.domain "
    "                      AND (g.sub = '/' OR d.full_path = g.sub "
    "                           OR starts_with(d.full_path, rtrim(g.sub, '/') || '/'))))"
    "  ) "
    "  AND (left(b.content_text, 65536) ILIKE '%' || replace(replace(replace($2, '\\', '\\\\'), '%', '\\%'), '_', '\\_') || '%' ESCAPE "
    "'\\' "
    "       OR left(b.content_text, 65536) % $2) "
    "ORDER BY rank DESC, d.extracted_at DESC "
    "LIMIT $16::int OFFSET $17::int";

// Semantic search deliberately repeats the same ACL predicate as FTS/trigram.
// The embedding is supplied by the embedding worker; the datastore never
// calls an LLM or embedding provider inside the request path.
static constexpr char kSearchSemanticQuery[] =
    "SELECT d.id AS document_id, d.file_id, d.organisation, d.domain, d.full_path, "
    "       d.mime_type, d.extension, d.original_size, sc.id AS chunk_id, sc.chunk_index, "
    "       (1 - (sc.embedding <=> $2::vector))::float8 AS rank, "
    "       ''::text AS snippet, d.extracted_at::text AS extracted_at, count(*) OVER()::bigint AS total_hits, "
    "       'semantic_vector'::text AS retrieval_method, d.extractor_version, d.semantic_status, "
    "       sc.embedding_model AS semantic_embedding_model, d.semantic_chunk_count, "
    "       d.semantic_indexed_at::text AS semantic_indexed_at "
    "FROM indexing.semantic_chunks sc "
    "JOIN indexing.documents d ON d.id = sc.document_id "
    "JOIN storage.files f ON f.id = d.file_id "
    "WHERE ($1::text = '' OR d.organisation = $1::text) "
    "  AND d.organisation = coalesce((SELECT dom.organisation FROM core.domains dom WHERE dom.id = f.domain_id), (SELECT u.organisation "
    "FROM core.users u WHERE u.id = f.user_id), (SELECT a.organisation FROM core.automated_services a WHERE a.id = "
    "f.automated_service_id)) "
    "  AND d.domain = coalesce((SELECT dom.name FROM core.domains dom WHERE dom.id = f.domain_id), f.domain, (SELECT u.domain FROM "
    "core.users u WHERE u.id = f.user_id), 'default') "
    "  AND d.extraction_status = 'extracted' "
    "  AND ($3::text = '' OR d.domain = $3::text) "
    "  AND ($4::bigint = 0 OR f.directory_id = $4::bigint) "
    "  AND ($5::text = '' OR d.full_path = $5::text OR starts_with(d.full_path, rtrim($5::text, '/') || '/')) "
    "  AND ($6::bigint = 0 OR d.file_id = $6::bigint) "
    "  AND ($7::text = '' OR lower(coalesce(d.extension, '')) = lower($7::text)) "
    "  AND ($8::int >= 3 OR ($8::int >= 2 AND d.organisation = $9::text) "
    "       OR ($8::int = 1 AND d.organisation = $9::text AND f.domain_id = ANY(string_to_array(nullif($13::text, ''), ',')::int[])) "
    "       OR (d.organisation = $9::text AND f.user_id = $10::int AND f.domain IS NULL AND $11::boolean = true) "
    "       OR (d.organisation = $9::text AND $12::int > 0 AND f.automated_service_id = $12::int) "
    "       OR (d.organisation = $9::text AND f.domain IS NOT NULL AND exists (SELECT 1 FROM unnest(string_to_array(nullif($14::text, ''), "
    "E'\\n'), string_to_array(nullif($15::text, ''), E'\\n')) AS g(dom, sub) WHERE g.dom = d.domain AND (g.sub = '/' OR d.full_path = "
    "g.sub OR starts_with(d.full_path, rtrim(g.sub, '/') || '/'))))) "
    "ORDER BY sc.embedding <=> $2::vector "
    "LIMIT $16::int OFFSET $17::int";

static constexpr char kGetDocumentContentQuery[] =
    "SELECT d.id AS document_id, d.file_id, "
    "       coalesce(u.organisation, a.organisation, dom.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, f.domain_id, f.full_path, "
    "       f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id, "
    "       d.mime_type, d.extension, c.format_hint, d.extractor_version, "
    "       d.extracted_at::text AS extracted_at, left(b.content_text, $2::int) AS content_text "
    "FROM indexing.documents d "
    "JOIN indexing.content c ON c.document_id = d.id "
    "JOIN indexing.content_blobs b ON b.content_sha512 = c.text_blob_sha512 "
    "JOIN storage.files f ON f.id = d.file_id "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "WHERE d.file_id = $1 AND d.extraction_status = 'extracted'";

static constexpr char kGetSemanticChunkMetaQuery[] =
    "SELECT sc.id AS chunk_id, sc.file_id, sc.chunk_index, sc.object_bucket AS bucket, sc.object_key, "
    "       coalesce(dom.organisation, u.organisation, a.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, f.domain_id, f.full_path, "
    "       f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id "
    "FROM indexing.semantic_chunks sc JOIN storage.files f ON f.id = sc.file_id "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "WHERE sc.id = $1";

// Text-length caps for getDocumentContent: the viewer previews 1 MiB, exports ask for everything.
constexpr int32_t kPreviewTextChars = 1048576;
constexpr int32_t kFullTextChars = 2147483647;

// Everything is buffered in memory while reassembling a file, so direct downloads are capped.
constexpr int64_t kMaxDirectDownloadBytes = 256LL * 1024 * 1024;

struct DownloadMetaRow {
    int64_t id{0};
    std::string name;
    std::string full_path;
    bool is_encrypted{false};
    std::optional<std::string> key_id;
    std::string organisation;
    std::string domain;
    std::optional<int32_t> domain_id;
    std::optional<int32_t> owner_user_id;
    std::optional<int32_t> owner_service_id;
    int64_t original_size{0};
};

struct DownloadPartRow {
    std::string bucket;
    std::string key;
    bool is_compressed{false};
    std::optional<std::string> compression_algorithm;
    std::string sha512;
    int64_t original_size{0};
};

// Same organisation/domain resolution as the search queries, so the ACL sees identical coordinates.
static constexpr char kDownloadMetaQuery[] =
    "SELECT f.id, f.name, f.full_path, f.is_encrypted, f.key_id, "
    "       coalesce(dom.organisation, u.organisation, a.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, "
    "       f.domain_id, f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id, "
    "       coalesce((SELECT sum(o.original_size) FROM storage.file_objects fo "
    "                 JOIN storage.objects o ON o.id = fo.object_id WHERE fo.file_id = f.id), 0)::bigint AS original_size "
    "FROM storage.files f "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "WHERE f.id = $1";

static constexpr char kDownloadPartsQuery[] = "SELECT o.bucket, o.key, o.is_compressed, o.compression_algorithm, o.sha512, o.original_size "
                                              "FROM storage.file_objects fo JOIN storage.objects o ON o.id = fo.object_id "
                                              "WHERE fo.file_id = $1 ORDER BY fo.part_index";

// Mirrors the reassembly in IndexingService::indexFile: concatenate the parts,
// decrypt when encrypted, then inflate the single zstd stream when compressed.
// TODO: hoist into services/helpers/storage so the indexer and downloads share one copy.
Result<std::string, BackendError> decryptWithKey(const std::string& t_cipher, const std::string& t_key_id) {
    sgrn::datastore::crypto::SqliteKeyProvider* ks = sgrn::datastore::crypto::getKeyStore();
    if (!ks) {
        return BackendError(BackendErrorKind::Runtime, "Key store unavailable");
    }

    Result<sgrn::utils::crypto::KeyRecord> key = ks->get(t_key_id);
    if (key.hasError()) {
        return BackendError(BackendErrorKind::Runtime, "File encryption key unavailable");
    }

    std::span<const uint8_t> cipher_span(reinterpret_cast<const uint8_t*>(t_cipher.data()), t_cipher.size());
    Result<std::vector<uint8_t>> dec = sgrn::utils::crypto::decryptBuffer(cipher_span, key.value().dek, t_key_id);
    if (dec.hasError()) {
        return BackendError(BackendErrorKind::Runtime, "Decryption failed");
    }

    const std::vector<uint8_t>& plain = dec.value();
    return std::string(reinterpret_cast<const char*>(plain.data()), plain.size());
}

Task<Result<std::string, BackendError>> loadPlainBytes(
    drogon::orm::DbClientPtr t_db, sgrn::datastore::plugins::aws::S3Client* t_s3, const DownloadMetaRow& t_meta) {
    drogon::orm::Result parts_res = co_await t_db->execSqlCoro(kDownloadPartsQuery, t_meta.id);
    CO_RETURN_ERROR_IF(parts_res.empty(), BackendError(BackendErrorKind::NotFound, "File has no stored objects"));
    const std::vector<DownloadPartRow> parts = sgrn::orm::fromResult<DownloadPartRow, kDownloadPartsQuery>(parts_res);

    std::string raw;
    for (const DownloadPartRow& part : parts) {
        Result<std::string, BackendError> obj = co_await t_s3->getObjectContent(part.bucket, part.key);
        CO_RETURN_ERROR_IF(obj.hasError(), obj.error());
        raw.append(*obj);
    }

    if (t_meta.is_encrypted) {
        CO_RETURN_ERROR_IF(!t_meta.key_id.has_value(), BackendError(BackendErrorKind::Runtime, "Encrypted file has no key_id"));
        Result<std::string, BackendError> dec = decryptWithKey(raw, *t_meta.key_id);
        CO_RETURN_ERROR_IF(dec.hasError(), dec.error());
        raw = std::move(dec.value());
    }

    if (parts.front().is_compressed) {
        const std::string algo = parts.front().compression_algorithm.value_or("");
        CO_RETURN_ERROR_IF(algo != "zstd", BackendError(BackendErrorKind::Runtime, "Unsupported compression algorithm: " + algo));
        Result<std::string> inflated = sgrn::utils::compression::decompressStringZstd(raw, static_cast<size_t>(t_meta.original_size));
        CO_RETURN_ERROR_IF(inflated.hasError(), BackendError(BackendErrorKind::Runtime, "Decompression failed: " + inflated.error()));
        raw = std::move(inflated.value());
    }

    co_return raw;
}

struct ExportTotalsRow {
    int64_t events{0};
    int64_t bytes{0};
};

// Reads back the rows the search handler appended itself (details.bytes / details.export_id).
static constexpr char kExportTotalsQuery[] = "SELECT count(*)::bigint AS events, "
                                             "       coalesce(sum((details->>'bytes')::bigint), 0)::bigint AS bytes "
                                             "FROM core.audit_logs "
                                             "WHERE actor_type = $1 AND actor_id = $2 AND status = 'success' "
                                             "  AND action IN ('search.file.downloaded', 'search.text.exported') "
                                             "  AND details->>'export_id' = $3";

struct HydratedSqlGrants {
    std::string admin_domain_ids_csv;
    std::string domains_nl;
    std::string subpaths_nl;
};

HydratedSqlGrants packHydratedGrants(const SearchActor& t_actor) {
    HydratedSqlGrants out;
    for (size_t i = 0; i < t_actor.admin_domain_ids.size(); ++i) {
        if (i > 0)
            out.admin_domain_ids_csv += ',';
        out.admin_domain_ids_csv += std::to_string(t_actor.admin_domain_ids[i]);
    }
    bool first = true;
    for (const sgrn::datastore::filters::DomainPermissionGrant& g : t_actor.domain_permissions) {
        if (!(g.can_read && g.can_search))
            continue;
        if (!first) {
            out.domains_nl += '\n';
            out.subpaths_nl += '\n';
        }
        first = false;
        out.domains_nl += g.domain;
        out.subpaths_nl += g.allowed_subpath.empty() ? "/" : g.allowed_subpath;
    }
    return out;
}

int32_t effectiveAdminLevel(const SearchActor& t_actor) {
    const int32_t lvl = static_cast<int32_t>(t_actor.admin_level);
    return t_actor.is_platform_admin ? std::max(lvl, 3) : lvl;
}

} // namespace

Task<Result<SearchResponse, BackendError>> SearchService::searchDocuments(const SearchActor& t_actor, const SearchQuery& t_query) {
    CO_RETURN_ERROR_IF(t_query.query.empty(), BackendError(BackendErrorKind::Validation, "Search query 'q' must not be empty"));

    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
    CO_RETURN_ERROR_IF(db_res.hasError(), db_res.error());
    drogon::orm::DbClientPtr db = db_res.value();

    const int32_t limit = std::clamp(t_query.limit, 1, 100);
    const int32_t offset = std::max(t_query.offset, 0);
    const bool semantic = t_query.mode == "semantic" || t_query.mode == "hybrid";
    if (semantic) {
        const char* enabled_file = std::getenv("SGRN_SEMANTIC_ENABLED_FILE");
        if (enabled_file && *enabled_file) {
            std::ifstream state(enabled_file);
            std::string value;
            std::getline(state, value);
            if (value == "0")
                co_return BackendError(BackendErrorKind::Runtime, "semantic search is disabled by the platform operator");
        }
    }
    if (semantic && (!t_query.embedding.has_value() || t_query.embedding->empty()))
        co_return BackendError(BackendErrorKind::Validation, "semantic search requires an embedding");
    const std::string mode = semantic ? t_query.mode : ((t_query.mode == "trigram") ? "trigram" : "fts");

    const int32_t adm = effectiveAdminLevel(t_actor);
    const std::string org_filter = (adm >= 3) ? t_query.organisation.value_or("") : t_actor.organisation;
    const std::string domain_filter = t_query.domain.value_or("");
    const int64_t dir_filter = t_query.directory_id.value_or(0);
    const std::string path_filter = t_query.path_prefix.value_or("");
    const int64_t file_filter = t_query.file_id.value_or(0);
    const std::string ext_filter = t_query.extension.value_or("");
    const int32_t svc_id = t_actor.automated_service_id.value_or(0);
    const HydratedSqlGrants grants = packHydratedGrants(t_actor);

    try {
        SearchResponse resp;
        resp.query = t_query.query;
        resp.mode = mode;

        if (mode == "semantic" || mode == "hybrid") {
            drogon::orm::Result rows = co_await db->execSqlCoro(kSearchSemanticQuery, org_filter, *t_query.embedding, domain_filter,
                dir_filter, path_filter, file_filter, ext_filter, adm, t_actor.organisation, t_actor.user_id, t_actor.can_read_personal,
                svc_id, grants.admin_domain_ids_csv, grants.domains_nl, grants.subpaths_nl, limit, offset);
            resp.hits = sgrn::orm::fromResult<SearchHit, kSearchSemanticQuery>(rows);
        } else if (mode == "trigram") {
            drogon::orm::Result rows = co_await db->execSqlCoro(kSearchTrigramQuery, org_filter, t_query.query, domain_filter, dir_filter,
                path_filter, file_filter, ext_filter, adm, t_actor.organisation, t_actor.user_id, t_actor.can_read_personal, svc_id,
                grants.admin_domain_ids_csv, grants.domains_nl, grants.subpaths_nl, limit, offset);
            resp.hits = sgrn::orm::fromResult<SearchHit, kSearchTrigramQuery>(rows);
        } else {
            drogon::orm::Result rows = co_await db->execSqlCoro(kSearchFtsQuery, org_filter, t_query.query, domain_filter, dir_filter,
                path_filter, file_filter, ext_filter, adm, t_actor.organisation, t_actor.user_id, t_actor.can_read_personal, svc_id,
                grants.admin_domain_ids_csv, grants.domains_nl, grants.subpaths_nl, limit, offset);
            resp.hits = sgrn::orm::fromResult<SearchHit, kSearchFtsQuery>(rows);
        }

        if (!resp.hits.empty()) {
            resp.total_hits = resp.hits.front().total_hits;
        }
        co_return resp;
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

Task<Result<IndexedDocumentContent, BackendError>> SearchService::getDocumentContent(
    const SearchActor& t_actor, int64_t t_file_id, bool t_full) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_IF_ERROR_PROPAGATE(db_res);

    drogon::orm::DbClientPtr db = db_res.value();

    const int32_t char_limit = t_full ? kFullTextChars : kPreviewTextChars;

    try {
        drogon::orm::Result rows = co_await db->execSqlCoro(kGetDocumentContentQuery, t_file_id, char_limit);
        CO_RETURN_ERROR_IF(rows.empty(), BackendError(BackendErrorKind::NotFound, "Indexed document not found"));

        const DocumentContentCheckRow row = sgrn::orm::fromRow<DocumentContentCheckRow, kGetDocumentContentQuery>(rows[0]);
        CO_RETURN_ERROR_IF(!t_actor.canAccessFile(row.organisation, row.domain, row.domain_id, row.full_path, row.owner_user_id,
                               row.owner_service_id, /*t_for_indexing=*/false),
            BackendError(BackendErrorKind::Auth, "Access Denied: insufficient permissions to read this indexed document"));

        co_return IndexedDocumentContent{
            .document_id = row.document_id,
            .file_id = row.file_id,
            .organisation = row.organisation,
            .domain = row.domain,
            .full_path = row.full_path,
            .mime_type = row.mime_type,
            .extension = row.extension,
            .format_hint = row.format_hint,
            .extractor_version = row.extractor_version,
            .extracted_at = row.extracted_at,
            .content_text = row.content_text,
        };
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

Task<Result<SemanticChunkContent, BackendError>> SearchService::getSemanticChunk(const SearchActor& t_actor, int64_t t_chunk_id) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
    CO_IF_ERROR_PROPAGATE(db_res);
    Result<sgrn::datastore::plugins::aws::S3Client*, BackendError> s3_res =
        sgrn::datastore::core::getPlugin<sgrn::datastore::plugins::aws::S3Client>();
    CO_IF_ERROR_PROPAGATE(s3_res);

    try {
        drogon::orm::Result rows = co_await db_res.value()->execSqlCoro(kGetSemanticChunkMetaQuery, t_chunk_id);
        CO_RETURN_ERROR_IF(rows.empty(), BackendError(BackendErrorKind::NotFound, "Semantic chunk not found"));
        const SemanticChunkMetaRow meta = sgrn::orm::fromRow<SemanticChunkMetaRow, kGetSemanticChunkMetaQuery>(rows[0]);
        CO_RETURN_ERROR_IF(!t_actor.canAccessFile(meta.organisation, meta.domain, meta.domain_id, meta.full_path, meta.owner_user_id,
                               meta.owner_service_id, /*t_for_indexing=*/false),
            BackendError(BackendErrorKind::Auth, "Access Denied: insufficient permissions to read this semantic chunk"));

        Result<std::string, BackendError> object = co_await s3_res.value()->getObjectContent(meta.bucket, meta.object_key);
        CO_IF_ERROR_PROPAGATE(object);
        Json::CharReaderBuilder builder;
        Json::Value root;
        std::string errors;
        std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
        CO_RETURN_ERROR_IF(!reader->parse(object->data(), object->data() + object->size(), &root, &errors),
            BackendError(BackendErrorKind::Runtime, "Semantic chunk object is invalid JSON"));
        const Json::Value& chunks = root["chunks"];
        CO_RETURN_ERROR_IF(!chunks.isArray() || meta.chunk_index < 0 || static_cast<Json::ArrayIndex>(meta.chunk_index) >= chunks.size(),
            BackendError(BackendErrorKind::Runtime, "Semantic chunk object does not contain the requested chunk"));
        const Json::Value& chunk = chunks[static_cast<Json::ArrayIndex>(meta.chunk_index)];
        co_return SemanticChunkContent{meta.chunk_id, meta.file_id, meta.chunk_index, meta.full_path, chunk["text"].asString()};
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

Task<Result<std::vector<SemanticChunkContent>, BackendError>> SearchService::getSemanticChunks(
    const SearchActor& t_actor, const std::vector<int64_t>& t_chunk_ids) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
    CO_IF_ERROR_PROPAGATE(db_res);
    Result<sgrn::datastore::plugins::aws::S3Client*, BackendError> s3_res =
        sgrn::datastore::core::getPlugin<sgrn::datastore::plugins::aws::S3Client>();
    CO_IF_ERROR_PROPAGATE(s3_res);

    std::string ids = "{";
    for (size_t i = 0; i < t_chunk_ids.size(); ++i) {
        if (i)
            ids += ',';
        ids += std::to_string(t_chunk_ids[i]);
    }
    ids += '}';

    try {
        drogon::orm::Result rows = co_await db_res.value()->execSqlCoro(kGetSemanticChunksMetaQuery, ids);
        const std::vector<SemanticChunkMetaRow> metadata = sgrn::orm::fromResult<SemanticChunkMetaRow, kGetSemanticChunksMetaQuery>(rows);
        std::unordered_map<std::string, Json::Value> object_cache;
        std::vector<SemanticChunkContent> result;
        result.reserve(metadata.size());
        for (const auto& meta : metadata) {
            // A concurrent ACL change can revoke one hit after vector search.
            // Omit that chunk from the batch rather than failing or exposing
            // neighboring permitted chunks.
            if (!t_actor.canAccessFile(meta.organisation, meta.domain, meta.domain_id, meta.full_path, meta.owner_user_id,
                    meta.owner_service_id, /*t_for_indexing=*/false))
                continue;
            const std::string object_id = meta.bucket + "\n" + meta.object_key;
            auto cached = object_cache.find(object_id);
            if (cached == object_cache.end()) {
                Result<std::string, BackendError> object = co_await s3_res.value()->getObjectContent(meta.bucket, meta.object_key);
                CO_IF_ERROR_PROPAGATE(object);
                Json::CharReaderBuilder builder;
                Json::Value root;
                std::string errors;
                std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
                CO_RETURN_ERROR_IF(!reader->parse(object->data(), object->data() + object->size(), &root, &errors),
                    BackendError(BackendErrorKind::Runtime, "Semantic chunk object is invalid JSON"));
                cached = object_cache.emplace(object_id, std::move(root)).first;
            }
            const Json::Value& chunks = cached->second["chunks"];
            CO_RETURN_ERROR_IF(
                !chunks.isArray() || meta.chunk_index < 0 || static_cast<Json::ArrayIndex>(meta.chunk_index) >= chunks.size(),
                BackendError(BackendErrorKind::Runtime, "Semantic chunk object does not contain the requested chunk"));
            result.push_back(SemanticChunkContent{meta.chunk_id, meta.file_id, meta.chunk_index, meta.full_path,
                chunks[static_cast<Json::ArrayIndex>(meta.chunk_index)]["text"].asString()});
        }
        co_return result;
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

Task<Result<DownloadedFile, BackendError>> SearchService::downloadOriginal(const SearchActor& t_actor, int64_t t_file_id) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_IF_ERROR_PROPAGATE(db_res);

    drogon::orm::DbClientPtr db = db_res.value();

    Result<sgrn::datastore::plugins::aws::S3Client*, BackendError> s3_res =
        sgrn::datastore::core::getPlugin<sgrn::datastore::plugins::aws::S3Client>();

    CO_IF_ERROR_PROPAGATE(s3_res);

    try {
        drogon::orm::Result rows = co_await db->execSqlCoro(kDownloadMetaQuery, t_file_id);
        CO_RETURN_ERROR_IF(rows.empty(), BackendError(BackendErrorKind::NotFound, "File not found"));

        const DownloadMetaRow meta = sgrn::orm::fromRow<DownloadMetaRow, kDownloadMetaQuery>(rows[0]);
        CO_RETURN_ERROR_IF(!t_actor.canAccessFile(meta.organisation, meta.domain, meta.domain_id, meta.full_path, meta.owner_user_id,
                               meta.owner_service_id, /*t_for_indexing=*/false),
            BackendError(BackendErrorKind::Auth, "Access Denied: insufficient permissions to download this file"));
        CO_RETURN_ERROR_IF(meta.original_size > kMaxDirectDownloadBytes,
            BackendError(BackendErrorKind::Validation, "File exceeds the direct download size limit"));

        Result<std::string, BackendError> plain = co_await loadPlainBytes(db, s3_res.value(), meta);
        CO_IF_ERROR_PROPAGATE(plain);

        co_return DownloadedFile{
            .file_id = meta.id,
            .name = meta.name,
            .mime_type = sgrn::utils::mime::inferMimeType(meta.name),
            .bytes = std::move(plain.value()),
            .organisation = meta.organisation,
            .domain = meta.domain,
            .full_path = meta.full_path,
        };
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

Task<Result<ExportAuditTotals, BackendError>> SearchService::summarizeExport(
    const std::string& t_actor_type, int32_t t_actor_id, const std::string& t_export_id) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_IF_ERROR_PROPAGATE(db_res);

    drogon::orm::DbClientPtr db = db_res.value();

    try {
        drogon::orm::Result rows = co_await db->execSqlCoro(kExportTotalsQuery, t_actor_type, t_actor_id, t_export_id);
        CO_RETURN_ERROR_IF(rows.empty(), BackendError(BackendErrorKind::Database, "Export totals query returned no row"));

        const ExportTotalsRow row = sgrn::orm::fromRow<ExportTotalsRow, kExportTotalsQuery>(rows[0]);
        co_return ExportAuditTotals{.events = row.events, .bytes = row.bytes};
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

} // namespace sgrn::datastore::services::search
