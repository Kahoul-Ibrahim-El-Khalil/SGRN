#include <sgrn/datastore/services/indexing.hpp>

#include <drogon/orm/Exception.h>
#include <sgrn/datastore/core/db.hpp>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/crypto/key-store.hpp>
#include <sgrn/datastore/plugins/aws/S3Client.hpp>
#include <sgrn/datastore/services/helpers/storage.hpp>
#include <sgrn/datastore/services/indexing-events.hpp>
#include <sgrn/datastore/services/storage.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/crypto.hpp>

#ifdef SGRN_HAS_DOCLING
#include <sgrn/docling/document-converter.hpp>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sgrn::datastore::services::indexing
{

namespace
{

// An extracted-text blob is stored in Garage under its bare content hash and
// nothing else: the base64url SHA-512 of the text (86 chars, 88 with the two
// '=' padding chars), no prefix and no extension. Keys of this shape cannot
// collide with file objects (uploads/..., pending/...), and both orphan GCs
// treat them like any other key: protected while a storage.objects row names
// them. The guard refuses to ever write a key that is not exactly that.
bool isBlobHashKey(std::string_view t_key) {
    std::size_t body = t_key.size();
    while (body > 0 && t_key[body - 1] == '=') {
        --body;
    }
    const std::size_t padding = t_key.size() - body;
    if (body != 86 || (padding != 0 && padding != 2)) {
        return false;
    }
    for (std::size_t i = 0; i < body; ++i) {
        const char c = t_key[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

struct IdRow {
    int64_t id{0};
};

struct FileIdRow {
    int64_t file_id{0};
};

struct FileMetaRow {
    int64_t id{0};
    std::string name;
    std::string full_path;
    std::optional<std::string> extension;
    bool is_encrypted{false};
    std::optional<std::string> key_id;
    std::optional<std::string> content_sha512;
    std::string organisation;
    std::string domain;
    std::optional<int32_t> domain_id;
    std::optional<int32_t> owner_user_id;
    std::optional<int32_t> owner_service_id;
    std::optional<std::string> mime_type;
    int64_t size_bytes{0};
    int64_t original_size{0};
};

struct ObjectPartRow {
    std::string bucket;
    std::string key;
    bool is_compressed{false};
    std::optional<std::string> compression_algorithm;
    std::string sha512;
    int64_t original_size{0};
};

struct RemoveCheckRow {
    int64_t id{0};
    std::string organisation;
    std::string domain;
    std::optional<int32_t> domain_id;
    std::string full_path;
    std::optional<int32_t> owner_user_id;
    std::optional<int32_t> owner_service_id;
};

struct SingleDocRow {
    int64_t id{0};
    int64_t file_id{0};
    std::string organisation;
    std::string domain;
    std::optional<int32_t> domain_id;
    std::string full_path;
    std::optional<int32_t> owner_user_id;
    std::optional<int32_t> owner_service_id;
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

static constexpr char kFileMetaQuery[] =
    "SELECT f.id, f.name, f.full_path, f.extension, f.is_encrypted, f.key_id, f.content_sha512, "
    "       coalesce(dom.organisation, u.organisation, a.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, "
    "       f.domain_id, f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id, "
    "       fmt.mime_type, "
    "       coalesce(sizes.compressed_size, 0)::bigint AS size_bytes, "
    "       coalesce(sizes.original_size, 0)::bigint AS original_size "
    "FROM storage.files f "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "LEFT JOIN storage.formats fmt ON fmt.extension = f.extension "
    "LEFT JOIN LATERAL (SELECT sum(o.size) AS compressed_size, sum(o.original_size) AS original_size "
    "  FROM storage.file_objects fo JOIN storage.objects o ON o.id = fo.object_id WHERE fo.file_id = f.id) sizes ON true "
    "WHERE f.id = $1";

static constexpr char kObjectPartsQuery[] = "SELECT o.bucket, o.key, o.is_compressed, o.compression_algorithm, o.sha512, o.original_size "
                                            "FROM storage.file_objects fo "
                                            "JOIN storage.objects o ON o.id = fo.object_id "
                                            "WHERE fo.file_id = $1 ORDER BY fo.part_index";

static constexpr char kExistingSummaryQuery[] =
    "SELECT d.id, d.file_id, d.organisation, d.domain, d.full_path, d.extraction_status, "
    "       d.extractor_version, d.extracted_at::text AS extracted_at, d.extraction_error, "
    "       coalesce(length(c.content_text), 0)::bigint AS text_length, d.semantic_status, "
    "       d.semantic_indexer_version, d.semantic_chunker, d.semantic_embedding_model, "
    "       d.semantic_chunk_count, d.semantic_indexed_at::text AS semantic_indexed_at, d.semantic_error "
    "FROM indexing.documents d "
    "LEFT JOIN indexing.content c ON c.document_id = d.id "
    "WHERE d.organisation = $1 AND d.domain = $2 AND d.file_id = $3";

static constexpr char kRemoveCheckQuery[] = "SELECT d.id, coalesce(dom.organisation, u.organisation, a.organisation) AS organisation, "
                                            "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, f.domain_id, f.full_path, "
                                            "       f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id "
                                            "FROM indexing.documents d "
                                            "JOIN storage.files f ON f.id = d.file_id "
                                            "LEFT JOIN core.users u ON u.id = f.user_id "
                                            "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
                                            "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
                                            "WHERE d.file_id = $1";

static constexpr char kSingleDocQuery[] =
    "SELECT d.id, d.file_id, coalesce(dom.organisation, u.organisation, a.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, f.domain_id, f.full_path, "
    "       f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id, "
    "       d.extraction_status, d.extractor_version, d.extracted_at::text AS extracted_at, "
    "       d.extraction_error, coalesce(length(c.content_text), 0)::bigint AS text_length, d.semantic_status, "
    "       d.semantic_indexer_version, d.semantic_chunker, d.semantic_embedding_model, d.semantic_chunk_count, "
    "       d.semantic_indexed_at::text AS semantic_indexed_at, d.semantic_error "
    "FROM indexing.documents d "
    "JOIN storage.files f ON f.id = d.file_id "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "LEFT JOIN indexing.content c ON c.document_id = d.id "
    "WHERE d.file_id = $1";

// Status counts & pending job queries below share a 6-branch ACL predicate:
//   $6 (admin_level): >=3 platform, >=2 org, 1 domain-admin ($11 CSV domain IDs),
//   or personal owner ($8/$9), service owner ($10), or paired newline-delimited
//   (domain, allowed_subpath) grants ($12/$13) unpacked via unnest().
static constexpr char kCountsQuery[] =
    "SELECT "
    "  count(*)::bigint AS total, "
    "  count(*) FILTER (WHERE d.extraction_status = 'pending')::bigint AS pending, "
    "  count(*) FILTER (WHERE d.extraction_status = 'extracted')::bigint AS extracted, "
    "  count(*) FILTER (WHERE d.extraction_status = 'failed')::bigint AS failed, "
    "  count(*) FILTER (WHERE d.extraction_status = 'superseded')::bigint AS superseded, "
    "  count(*) FILTER (WHERE d.extraction_status = 'extracted' AND d.semantic_status IN ('pending', 'processing'))::bigint AS "
    "semantic_pending, "
    "  count(*) FILTER (WHERE d.extraction_status = 'extracted' AND d.semantic_status = 'indexed')::bigint AS semantic_indexed, "
    "  count(*) FILTER (WHERE d.extraction_status = 'extracted' AND d.semantic_status = 'failed')::bigint AS semantic_failed "
    "FROM indexing.documents d "
    "JOIN storage.files f ON f.id = d.file_id "
    "WHERE ($1 = '' OR d.organisation = $1) "
    "  AND d.organisation = coalesce((SELECT u.organisation FROM core.users u WHERE u.id = f.user_id), "
    "                               (SELECT a.organisation FROM core.automated_services a WHERE a.id = f.automated_service_id), "
    "                               (SELECT dom.organisation FROM core.domains dom WHERE dom.id = f.domain_id)) "
    "  AND d.domain = coalesce(f.domain, (SELECT u.domain FROM core.users u WHERE u.id = f.user_id), 'default') "
    "  AND d.full_path = f.full_path "
    "  AND ($2 = '' OR d.domain = $2) "
    "  AND ($3::bigint = 0 OR f.directory_id = $3) "
    "  AND ($4 = '' OR d.full_path = $4 OR d.full_path LIKE (rtrim($4, '/') || '/%')) "
    "  AND ($5::bigint = 0 OR d.file_id = $5) "
    "  AND ("
    "       $6::int >= 3 "
    "    OR ($6::int >= 2 AND d.organisation = $7) "
    "    OR ($6::int = 1 AND d.organisation = $7 "
    "        AND f.domain_id = ANY(string_to_array(nullif($11, ''), ',')::int[])) "
    "    OR (d.organisation = $7 AND f.user_id = $8 AND f.domain IS NULL AND $9::boolean = true) "
    "    OR (d.organisation = $7 AND $10::int > 0 AND f.automated_service_id = $10) "
    "    OR (d.organisation = $7 AND f.domain IS NOT NULL "
    "        AND exists (SELECT 1 FROM unnest(string_to_array(nullif($12, ''), E'\\n'), "
    "                                       string_to_array(nullif($13, ''), E'\\n')) AS g(dom, sub) "
    "                    WHERE g.dom = d.domain "
    "                      AND (g.sub = '/' OR d.full_path = g.sub "
    "                           OR d.full_path LIKE (rtrim(g.sub, '/') || '/%'))))"
    "  )";

static constexpr char kPendingIdsQuery[] =
    "SELECT d.file_id "
    "FROM indexing.documents d "
    "JOIN storage.files f ON f.id = d.file_id "
    "WHERE d.extraction_status IN ('pending', 'superseded') "
    "  AND d.organisation = coalesce((SELECT u.organisation FROM core.users u WHERE u.id = f.user_id), "
    "                               (SELECT a.organisation FROM core.automated_services a WHERE a.id = f.automated_service_id), "
    "                               (SELECT dom.organisation FROM core.domains dom WHERE dom.id = f.domain_id)) "
    "  AND d.domain = coalesce(f.domain, (SELECT u.domain FROM core.users u WHERE u.id = f.user_id), 'default') "
    "  AND d.full_path = f.full_path "
    "  AND ($1 = '' OR d.organisation = $1) "
    "  AND ($2 = '' OR d.domain = $2) "
    "  AND ($3::bigint = 0 OR f.directory_id = $3) "
    "  AND ($4 = '' OR d.full_path = $4 OR d.full_path LIKE (rtrim($4, '/') || '/%')) "
    "  AND ($5::bigint = 0 OR d.file_id = $5) "
    "  AND ("
    "       $6::int >= 3 "
    "    OR ($6::int >= 2 AND d.organisation = $7) "
    "    OR ($6::int = 1 AND d.organisation = $7 "
    "        AND f.domain_id = ANY(string_to_array(nullif($11, ''), ',')::int[])) "
    "    OR (d.organisation = $7 AND f.user_id = $8 AND f.domain IS NULL AND $9::boolean = true) "
    "    OR (d.organisation = $7 AND $10::int > 0 AND f.automated_service_id = $10) "
    "    OR (d.organisation = $7 AND f.domain IS NOT NULL "
    "        AND exists (SELECT 1 FROM unnest(string_to_array(nullif($12, ''), E'\\n'), "
    "                                       string_to_array(nullif($13, ''), E'\\n')) AS g(dom, sub) "
    "                    WHERE g.dom = d.domain "
    "                      AND (g.sub = '/' OR d.full_path = g.sub "
    "                           OR d.full_path LIKE (rtrim(g.sub, '/') || '/%'))))"
    "  ) "
    "ORDER BY d.created_at ASC LIMIT $14";

struct HydratedSqlGrants {
    std::string admin_domain_ids_csv;
    std::string domains_nl;
    std::string subpaths_nl;
};

HydratedSqlGrants packHydratedGrants(const IndexingActor& t_actor) {
    HydratedSqlGrants out;
    for (size_t i = 0; i < t_actor.admin_domain_ids.size(); ++i) {
        if (i > 0)
            out.admin_domain_ids_csv += ',';
        out.admin_domain_ids_csv += std::to_string(t_actor.admin_domain_ids[i]);
    }
    bool first = true;
    for (const sgrn::datastore::filters::DomainPermissionGrant& g : t_actor.domain_permissions) {
        if (!(g.can_index || g.can_write))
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

int32_t effectiveAdminLevel(const IndexingActor& t_actor) {
    const int32_t lvl = static_cast<int32_t>(t_actor.admin_level);
    return t_actor.is_platform_admin ? std::max(lvl, 3) : lvl;
}

std::string resolveOrgFilter(const IndexingActor& t_actor, const IndexingScope& t_scope) {
    if (effectiveAdminLevel(t_actor) >= 3) {
        return t_scope.organisation.value_or("");
    }
    return t_actor.organisation;
}

Result<std::string, BackendError> decryptWithKey(const std::string& t_cipher, const std::string& t_key_id) {
    sgrn::datastore::crypto::SqliteKeyProvider* ks = sgrn::datastore::crypto::getKeyStore();
    RETURN_ERROR_IF(!ks, BackendError(BackendErrorKind::Runtime, "Key store unavailable"));

    Result<sgrn::utils::crypto::KeyRecord> key = ks->get(t_key_id);
    RETURN_ERROR_IF(key.hasError(), BackendError(BackendErrorKind::Runtime, "File encryption key unavailable"));

    std::span<const uint8_t> cipher_span(reinterpret_cast<const uint8_t*>(t_cipher.data()), t_cipher.size());
    Result<std::vector<uint8_t>> dec = sgrn::utils::crypto::decryptBuffer(cipher_span, key.value().dek, t_key_id);

    RETURN_ERROR_IF(dec.hasError(), BackendError(BackendErrorKind::Runtime, "Decryption failed"));

    const std::vector<uint8_t>& plain = dec.value();
    return std::string(reinterpret_cast<const char*>(plain.data()), plain.size());
}

struct ExtractionOutput {
    std::string text;
    std::string extractor_version;
};

Result<ExtractionOutput, BackendError> extractTextWithDocling(const std::string& t_bytes, const std::string& t_filename) {
#ifdef SGRN_HAS_DOCLING
    // Keep runtime assets with the generated deployment configuration rather
    // than depending on the service working directory or the source checkout.
    // An explicit environment override remains authoritative.
    if (std::getenv("DOCLING_RS_MODELS_DIR") == nullptr) {
        if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
            const std::filesystem::path models = std::filesystem::path(home) / ".local" / "share" / "sgrn" / "docling" / "models";
            ::setenv("DOCLING_RS_MODELS_DIR", models.c_str(), 0);
        }
    }
    docling::ConvertOptions options;
    options.to = docling::OutputFormat::Text;
    options.metadata = docling::MetadataOutput::None;

    docling::DocumentConverter converter(options);
    std::span<const uint8_t> bytes_span(reinterpret_cast<const uint8_t*>(t_bytes.data()), t_bytes.size());
    docling::ConversionResult res = converter.convert(bytes_span, t_filename);
    if (!res.has_value()) {
        return BackendError(BackendErrorKind::Runtime, "Docling conversion failed: " + res.error().message);
    }

    ExtractionOutput out;
    out.text = res->str();
    out.extractor_version = "docling-" + std::string(docling::version());
    return out;
#else
    (void)t_bytes;
    (void)t_filename;
    return BackendError(BackendErrorKind::Runtime, "Docling support is not enabled in this build; configure with "
                                                   "xmake f --docling=y --docling_dir=/path/to/docling-cpp and rebuild");
#endif
}

} // namespace

drogon::Task<Result<void, BackendError>> IndexingService::enqueueFile(
    drogon::orm::DbClientPtr tsp_db, int64_t t_file_id, bool t_mark_superseded) {
    try {
        const std::string status = t_mark_superseded ? "superseded" : "pending";
        co_await tsp_db->execSqlCoro(
            "INSERT INTO indexing.documents ("
            "  organisation, domain, file_id, full_path, "
            "  blob_sha512, mime_type, extension, size_bytes, original_size, extraction_status, permission_state"
            ") "
            "SELECT "
            "  coalesce(dom.organisation, u.organisation, a.organisation), "
            "  coalesce(dom.name, f.domain, u.domain, 'default'), "
            "  f.id, f.full_path, "
            "  coalesce(nullif(f.content_sha512, ''), primary_obj.sha512, ''), "
            "  fmt.mime_type, "
            "  coalesce(nullif(f.extension, ''), 'unk'), "
            "  coalesce(sizes.compressed_size, 0), "
            "  coalesce(sizes.original_size, 0), "
            "  $2, 'denied' "
            "FROM storage.files f "
            "LEFT JOIN core.users u ON u.id = f.user_id "
            "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
            "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
            "LEFT JOIN storage.formats fmt ON fmt.extension = f.extension "
            "LEFT JOIN storage.file_objects fo0 ON fo0.file_id = f.id AND fo0.part_index = 0 "
            "LEFT JOIN storage.objects primary_obj ON primary_obj.id = fo0.object_id "
            "LEFT JOIN LATERAL (SELECT sum(o.size) AS compressed_size, sum(o.original_size) AS original_size "
            "  FROM storage.file_objects fo JOIN storage.objects o ON o.id = fo.object_id WHERE fo.file_id = f.id) sizes ON true "
            "WHERE f.id = $1 "
            "  AND coalesce(dom.organisation, u.organisation, a.organisation) IS NOT NULL "
            "ON CONFLICT (organisation, domain, file_id) DO UPDATE SET "
            "  full_path = excluded.full_path, "
            "  blob_sha512 = excluded.blob_sha512, "
            "  mime_type = excluded.mime_type, "
            "  extension = excluded.extension, "
            "  size_bytes = excluded.size_bytes, "
            "  original_size = excluded.original_size, "
            "  extraction_status = $2, "
            "  updated_at = now()",
            t_file_id, status);
        if (!t_mark_superseded) {
            co_await tsp_db->execSqlCoro("INSERT INTO indexing.jobs (job_type, file_id) VALUES ('index_file', $1) "
                                         "ON CONFLICT (job_type, file_id) WHERE status IN ('pending','running') DO NOTHING",
                t_file_id);
            // pg_notify only accepts a single text payload; query paths avoid DB-side JSON.
            co_await tsp_db->execSqlCoro("SELECT pg_notify('sgrn_indexing_jobs', "
                                         "json_build_object('job_type','index_file','file_id',$1::bigint,'status','pending')::text)",
                t_file_id);
            IndexingEventHub::instance().publishRefresh();
        }
        co_return {};
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

drogon::Task<Result<void, BackendError>> IndexingService::syncFilePath(
    drogon::orm::DbClientPtr tsp_db, int64_t t_file_id, const std::string& t_new_full_path) {
    try {
        co_await tsp_db->execSqlCoro(
            "UPDATE indexing.documents SET full_path = $2, updated_at = now() WHERE file_id = $1", t_file_id, t_new_full_path);
        co_return {};
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

drogon::Task<Result<BootstrapResult, BackendError>> IndexingService::bootstrapDocuments(
    const IndexingActor& t_actor, const IndexingScope& t_scope) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_IF_ERROR_PROPAGATE(db_res);
    drogon::orm::DbClientPtr db = db_res.value();

    const int32_t adm = effectiveAdminLevel(t_actor);
    const std::string org_filter = resolveOrgFilter(t_actor, t_scope);
    const std::string dom_filter = t_scope.domain.value_or("");
    const int64_t dir_filter = t_scope.directory_id.value_or(0);
    const std::string path_filter = t_scope.path_prefix.value_or("");
    const int64_t file_filter = t_scope.file_id.value_or(0);
    const int32_t svc_id = t_actor.automated_service_id.value_or(0);
    const HydratedSqlGrants grants = packHydratedGrants(t_actor);

    try {
        drogon::orm::Result res = co_await db->execSqlCoro(
            "INSERT INTO indexing.documents ("
            "  organisation, domain, file_id, full_path, "
            "  blob_sha512, mime_type, extension, size_bytes, original_size, permission_state"
            ") "
            "SELECT "
            "  coalesce(dom.organisation, u.organisation, a.organisation), "
            "  coalesce(dom.name, f.domain, u.domain, 'default'), "
            "  f.id, f.full_path, "
            "  coalesce(nullif(f.content_sha512, ''), primary_obj.sha512, ''), "
            "  fmt.mime_type, "
            "  coalesce(nullif(f.extension, ''), 'unk'), "
            "  coalesce(sizes.compressed_size, 0), "
            "  coalesce(sizes.original_size, 0), "
            "  'denied' "
            "FROM storage.files f "
            "LEFT JOIN core.users u ON u.id = f.user_id "
            "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
            "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
            "LEFT JOIN storage.formats fmt ON fmt.extension = f.extension "
            "LEFT JOIN storage.file_objects fo0 ON fo0.file_id = f.id AND fo0.part_index = 0 "
            "LEFT JOIN storage.objects primary_obj ON primary_obj.id = fo0.object_id "
            "LEFT JOIN LATERAL (SELECT sum(o.size) AS compressed_size, sum(o.original_size) AS original_size FROM storage.file_objects fo "
            "JOIN storage.objects o ON o.id = fo.object_id WHERE fo.file_id = f.id) sizes ON true "
            "WHERE coalesce(dom.organisation, u.organisation, a.organisation) IS NOT NULL "
            "  AND ($1 = '' OR coalesce(dom.organisation, u.organisation, a.organisation) = $1) "
            "  AND ($2 = '' OR coalesce(dom.name, f.domain, u.domain, 'default') = $2) "
            "  AND ($3::bigint = 0 OR f.directory_id = $3) "
            "  AND ($4 = '' OR f.full_path = $4 OR starts_with(f.full_path, rtrim($4, '/') || '/')) "
            "  AND ($5::bigint = 0 OR f.id = $5) "
            "  AND ("
            "       $6::int >= 3 "
            "    OR ($6::int >= 2 AND coalesce(u.organisation, a.organisation, dom.organisation) = $7) "
            "    OR ($6::int = 1 AND coalesce(u.organisation, a.organisation, dom.organisation) = $7 "
            "        AND f.domain_id = ANY(string_to_array(nullif($11, ''), ',')::int[])) "
            "    OR (coalesce(u.organisation, a.organisation, dom.organisation) = $7 "
            "        AND f.user_id = $8 AND f.domain IS NULL AND $9::boolean = true) "
            "    OR (coalesce(u.organisation, a.organisation, dom.organisation) = $7 "
            "        AND $10::int > 0 AND f.automated_service_id = $10) "
            "    OR (coalesce(u.organisation, a.organisation, dom.organisation) = $7 "
            "        AND f.domain IS NOT NULL "
            "        AND exists (SELECT 1 FROM unnest(string_to_array(nullif($12, ''), E'\\n'), "
            "                                       string_to_array(nullif($13, ''), E'\\n')) AS g(dom, sub) "
            "                    WHERE g.dom = f.domain "
            "                      AND (g.sub = '/' OR f.full_path = g.sub "
            "                           OR f.full_path LIKE (rtrim(g.sub, '/') || '/%'))))"
            "  ) "
            "ON CONFLICT (organisation, domain, file_id) DO UPDATE SET full_path = excluded.full_path, blob_sha512 = excluded.blob_sha512, "
            "updated_at = now() "
            "RETURNING id",
            org_filter, dom_filter, dir_filter, path_filter, file_filter, adm, t_actor.organisation, t_actor.user_id,
            (t_actor.can_read_personal || t_actor.can_write_personal), svc_id, grants.admin_domain_ids_csv, grants.domains_nl,
            grants.subpaths_nl);

        co_return BootstrapResult{static_cast<int64_t>(res.size())};
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

drogon::Task<Result<IndexedDocumentSummary, BackendError>> IndexingService::indexFile(
    const IndexingActor& t_actor, int64_t t_file_id, bool t_force) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_IF_ERROR_PROPAGATE(db_res);
    drogon::orm::DbClientPtr db = db_res.value();

    Result<plugins::aws::S3Client*, BackendError> s3_res = sgrn::datastore::core::getPlugin<plugins::aws::S3Client>();
    CO_IF_ERROR_PROPAGATE(s3_res);
    plugins::aws::S3Client* p_s3 = s3_res.value();

    try {
        // 1. Resolve file metadata and check hydrated session ACL in memory (zero permission SQL queries)
        drogon::orm::Result meta_res = co_await db->execSqlCoro(kFileMetaQuery, t_file_id);
        CO_RETURN_ERROR_IF(meta_res.empty(), BackendError(BackendErrorKind::NotFound, "File not found"));

        const FileMetaRow meta = sgrn::orm::fromRow<FileMetaRow, kFileMetaQuery>(meta_res[0]);
        CO_RETURN_ERROR_IF(!t_actor.canAccessFile(meta.organisation, meta.domain, meta.domain_id, meta.full_path, meta.owner_user_id,
                               meta.owner_service_id, /*t_for_indexing=*/true),
            BackendError(BackendErrorKind::Auth, "Access Denied: insufficient permissions to index this file"));

        // Keep the durable queue state aligned with the synchronous extractor.
        // Direct API indexing can arrive without the upload enqueue hook, so
        // ensure a job exists before marking it running.
        co_await db->execSqlCoro("INSERT INTO indexing.jobs (job_type, file_id) VALUES ('index_file', $1) "
                                 "ON CONFLICT (job_type, file_id) WHERE status IN ('pending','running') DO NOTHING",
            t_file_id);
        co_await db->execSqlCoro("UPDATE indexing.jobs SET status = 'running', attempts = attempts + 1, locked_at = now(), "
                                 "last_error = NULL WHERE job_type = 'index_file' AND file_id = $1 "
                                 "AND status IN ('pending','running','failed')",
            t_file_id);
        IndexingEventHub::instance().publishRefresh();

        const std::string ext = meta.extension.value_or("unk");
        const std::string stored_sha512 = meta.content_sha512.value_or("");

        // 2. Return cached extraction if already extracted and !t_force
        if (!t_force) {
            drogon::orm::Result existing = co_await db->execSqlCoro(kExistingSummaryQuery, meta.organisation, meta.domain, t_file_id);
            if (!existing.empty()) {
                IndexedDocumentSummary summary = sgrn::orm::fromRow<IndexedDocumentSummary, kExistingSummaryQuery>(existing[0]);
                if (summary.extraction_status == "extracted") {
                    co_await db->execSqlCoro("UPDATE indexing.jobs SET status = 'completed', locked_at = NULL, completed_at = now() "
                                             "WHERE job_type = 'index_file' AND file_id = $1",
                        t_file_id);
                    IndexingEventHub::instance().publishRefresh();
                    co_return summary;
                }
            }
        }

        // 3. Upsert pending document row
        drogon::orm::Result doc_upsert =
            co_await db->execSqlCoro("INSERT INTO indexing.documents ("
                                     "  organisation, domain, file_id, full_path, blob_sha512, "
                                     "  mime_type, extension, size_bytes, original_size, extraction_status, updated_at"
                                     ") VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, 'pending', now()) "
                                     "ON CONFLICT (organisation, domain, file_id) DO UPDATE SET "
                                     "  full_path = excluded.full_path, "
                                     "  mime_type = excluded.mime_type, "
                                     "  extension = excluded.extension, "
                                     "  size_bytes = excluded.size_bytes, "
                                     "  original_size = excluded.original_size, "
                                     "  extraction_status = 'pending', "
                                     "  extraction_error = NULL, "
                                     "  updated_at = now() "
                                     "RETURNING id",
                meta.organisation, meta.domain, t_file_id, meta.full_path, stored_sha512, meta.mime_type.value_or(""), ext, meta.size_bytes,
                meta.original_size);

        const int64_t doc_id = sgrn::orm::fromRow<IdRow, "SELECT id">(doc_upsert[0]).id;

        auto mark_failed = [&](const std::string& t_err) -> drogon::Task<void> {
            co_await db->execSqlCoro(
                "UPDATE indexing.documents SET extraction_status = 'failed', extraction_error = $2, updated_at = now() "
                "WHERE id = $1",
                doc_id, t_err);
            co_await db->execSqlCoro("UPDATE indexing.jobs SET status = 'failed', locked_at = NULL, last_error = $2 "
                                     "WHERE job_type = 'index_file' AND file_id = $1",
                t_file_id, t_err);
            co_await db->execSqlCoro(
                "SELECT pg_notify('sgrn_indexing_jobs', json_build_object('file_id',$1::bigint,'status','failed','error',$2::text)::text)",
                t_file_id, t_err);
            IndexingEventHub::instance().publishRefresh();
        };

        // 4. Load object parts from S3
        drogon::orm::Result parts_res = co_await db->execSqlCoro(kObjectPartsQuery, t_file_id);
        if (parts_res.empty()) {
            co_await mark_failed("File has no stored objects");
            co_return BackendError(BackendErrorKind::Runtime, "File has no stored objects");
        }
        const std::vector<ObjectPartRow> parts = sgrn::orm::fromResult<ObjectPartRow, kObjectPartsQuery>(parts_res);

        std::string raw_bytes;
        for (const ObjectPartRow& part : parts) {
            Result<std::string, BackendError> obj = co_await p_s3->getObjectContent(part.bucket, part.key);
            if (obj.hasError()) {
                co_await mark_failed("Failed to fetch object from storage: " + obj.error().message);
                co_return obj.error();
            }
            // The upload pipeline splits one streaming zstd frame across
            // Garage objects. Reassemble the compressed stream first; each
            // object is not an independently decompressible frame.
            raw_bytes.append(*obj);
        }

        if (meta.is_encrypted) {
            if (!meta.key_id.has_value()) {
                co_await mark_failed("Encrypted file has no key_id");
                co_return BackendError(BackendErrorKind::Runtime, "Encrypted file has no key_id");
            }
            Result<std::string, BackendError> dec = decryptWithKey(raw_bytes, *meta.key_id);
            if (dec.hasError()) {
                co_await mark_failed(dec.error().message);
                co_return dec.error();
            }
            raw_bytes = std::move(dec.value());
        }

        // Encrypted uploads are a single compressed stream after decryption;
        // unencrypted single-object uploads have the same layout. Multipart
        // unencrypted uploads were already inflated one frame at a time above.
        if (parts[0].is_compressed) {
            const std::string algo = parts[0].compression_algorithm.value_or("");
            if (algo != "zstd") {
                const std::string err = "Unsupported compression algorithm for indexing: " + algo;
                co_await mark_failed(err);
                co_return BackendError(BackendErrorKind::Runtime, err);
            }
            Result<std::string> inflated =
                sgrn::utils::compression::decompressStringZstd(raw_bytes, static_cast<size_t>(meta.original_size));
            if (inflated.hasError()) {
                const std::string err = "Decompression failed: " + inflated.error();
                co_await mark_failed(err);
                co_return BackendError(BackendErrorKind::Runtime, err);
            }
            raw_bytes = std::move(inflated.value());
        }

        std::string content_sha512 = stored_sha512;
        if (content_sha512.empty()) {
            Result<storage::FileHash, BackendError> hash_res = storage::helpers::computeHashInMemory(raw_bytes);
            if (hash_res.hasValue()) {
                content_sha512 = hash_res.value().key;
            }
        }

        // 5. Run Docling extraction on worker pool
        Result<ExtractionOutput, BackendError> extract_res = co_await sgrn::utils::runInPool(&plugins::aws::S3Client::getWorkerPool(),
            [bytes = std::move(raw_bytes), filename = meta.name]() { return extractTextWithDocling(bytes, filename); });

        if (extract_res.hasError()) {
            co_await mark_failed(extract_res.error().message);
            co_return extract_res.error();
        }

        const ExtractionOutput& extracted = extract_res.value();
        Result<storage::FileHash, BackendError> text_hash_res = storage::helpers::computeHashInMemory(extracted.text);
        if (!text_hash_res.hasValue()) {
            co_await mark_failed("Failed to hash extracted content");
            co_return BackendError(BackendErrorKind::Runtime, "Failed to hash extracted content");
        }
        const std::string text_sha512 = text_hash_res.value().key;
        if (!isBlobHashKey(text_sha512)) {
            const std::string msg = "Extracted content hash is not a base64url SHA-512 key";
            co_await mark_failed(msg);
            co_return BackendError(BackendErrorKind::Runtime, msg);
        }
        // The Garage key IS the hash (see isBlobHashKey).
        const std::string& content_key = text_sha512;
        const std::string content_bucket = services::storage::currentStorageConfig().default_bucket;

        // 6. Persist content + mark document extracted
        //
        // Dedup hit: the blob already exists (possibly still under a legacy
        // 'indexing/content/' key that the cleanup job has not migrated yet).
        // Reuse it as is - no upload, no second storage.objects row - and
        // restart its garbage-collection grace period so the blob cannot be
        // collected between this check and the content link below.
        drogon::orm::Result reused_blob = co_await db->execSqlCoro(
            "UPDATE indexing.content_blobs SET created_at = now() WHERE content_sha512 = $1 RETURNING object_id", text_sha512);
        if (reused_blob.empty()) {
            Result<void, BackendError> content_put =
                co_await p_s3->uploadFromMemory(content_bucket, content_key, extracted.text, "text/plain; charset=utf-8");
            if (content_put.hasError()) {
                co_await mark_failed("Failed to store extracted content: " + content_put.error().message);
                co_return content_put.error();
            }
            drogon::orm::Result object_row = co_await db->execSqlCoro(
                "INSERT INTO storage.objects (bucket, key, sha512, size, original_size, upload_mode) "
                "VALUES ($1, $2, $3, $4, $4, 'single') ON CONFLICT (bucket, key) DO UPDATE SET sha512 = excluded.sha512 "
                "RETURNING id",
                content_bucket, content_key, text_sha512, static_cast<int64_t>(extracted.text.size()));
            const int64_t content_object_id = object_row[0]["id"].as<int64_t>();

            co_await db->execSqlCoro(
                "INSERT INTO indexing.content_blobs (content_sha512, object_id, content_text, content_tsv) VALUES ($1, "
                "$2, $3, to_tsvector('simple', unaccent($3))) "
                "ON CONFLICT (content_sha512) DO NOTHING",
                text_sha512, content_object_id, extracted.text);
        }
        co_await db->execSqlCoro("INSERT INTO indexing.content (document_id, content_sha512, text_blob_sha512, content_text, format_hint, "
                                 "extracted_at, extractor_ver) "
                                 "VALUES ($1, $2, $3, '', $4, now(), $5) "
                                 "ON CONFLICT (document_id) DO UPDATE SET "
                                 "  content_sha512 = excluded.content_sha512, "
                                 "  text_blob_sha512 = excluded.text_blob_sha512, "
                                 "  content_text = '', "
                                 "  format_hint = excluded.format_hint, "
                                 "  extracted_at = excluded.extracted_at, "
                                 "  extractor_ver = excluded.extractor_ver",
            doc_id, content_sha512, text_sha512, ext, extracted.extractor_version);

        static constexpr char kUpdatedSummaryQuery[] = "UPDATE indexing.documents "
                                                       "SET extraction_status = 'extracted', "
                                                       "    blob_sha512 = $2, "
                                                       "    extractor_version = $3, "
                                                       "    extracted_at = now(), "
                                                       "    extraction_error = NULL, "
                                                       "    semantic_status = 'pending', semantic_error = NULL, semantic_chunk_count = 0, "
                                                       "    semantic_indexed_at = NULL, "
                                                       "    updated_at = now() "
                                                       "WHERE id = $1 "
                                                       "RETURNING id, file_id, organisation, domain, full_path, extraction_status, "
                                                       "          extractor_version, extracted_at::text AS extracted_at, extraction_error, "
                                                       "          $4::bigint AS text_length, semantic_status, semantic_indexer_version, "
                                                       "          semantic_chunker, semantic_embedding_model, semantic_chunk_count, "
                                                       "          semantic_indexed_at::text AS semantic_indexed_at, semantic_error";

        // Marking the document extracted prices its index (text + tsvector + GIN
        // weight) and gates it against the owner's storage_limit together with
        // the file bytes (trg_document_index_cost / trg_document_index_usage).
        // The gate raises SQLSTATE 55P03. C++20 forbids co_await inside a
        // handler, so the handler only records it and the cleanup happens below.
        std::optional<drogon::orm::Result> updated;
        std::optional<std::string> quota_error;
        try {
            updated = co_await db->execSqlCoro(
                kUpdatedSummaryQuery, doc_id, content_sha512, extracted.extractor_version, static_cast<int64_t>(extracted.text.size()));
        } catch (const drogon::orm::SqlError& ex) {
            if (std::string_view(ex.sqlState()) != "55P03") {
                throw;
            }
            quota_error = ex.what();
        }
        if (quota_error.has_value()) {
            // Drop the content link so the blob becomes unreferenced and the
            // cleanup job reclaims it (Garage object included).
            co_await db->execSqlCoro("DELETE FROM indexing.content WHERE document_id = $1", doc_id);
            const std::string msg = "Index storage quota exceeded: " + *quota_error;
            co_await mark_failed(msg);
            co_return BackendError(BackendErrorKind::Database, msg);
        }
        co_await db->execSqlCoro("UPDATE indexing.jobs SET status = 'completed', locked_at = NULL, last_error = NULL, completed_at = now() "
                                 "WHERE job_type = 'index_file' AND file_id = $1",
            t_file_id);
        co_await db->execSqlCoro(
            "SELECT pg_notify('sgrn_indexing_jobs', json_build_object('file_id',$1::bigint,'status','completed')::text)", t_file_id);
        IndexingEventHub::instance().publishRefresh();

        co_return sgrn::orm::fromRow<IndexedDocumentSummary, kExistingSummaryQuery>((*updated)[0]);
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

drogon::Task<Result<BatchIndexResult, BackendError>> IndexingService::indexPending(
    const IndexingActor& t_actor, const IndexingScope& t_scope, int32_t t_limit) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
    CO_RETURN_ERROR_IF(db_res.hasError(), db_res.error());
    drogon::orm::DbClientPtr db = db_res.value();

    const int32_t clamped_limit = std::clamp(t_limit, 1, 500);
    const int32_t adm = effectiveAdminLevel(t_actor);
    const std::string org_filter = resolveOrgFilter(t_actor, t_scope);
    const std::string dom_filter = t_scope.domain.value_or("");
    const int64_t dir_filter = t_scope.directory_id.value_or(0);
    const std::string path_filter = t_scope.path_prefix.value_or("");
    const int64_t file_filter = t_scope.file_id.value_or(0);
    const int32_t svc_id = t_actor.automated_service_id.value_or(0);
    const HydratedSqlGrants grants = packHydratedGrants(t_actor);

    try {
        drogon::orm::Result pending_res = co_await db->execSqlCoro(kPendingIdsQuery, org_filter, dom_filter, dir_filter, path_filter,
            file_filter, adm, t_actor.organisation, t_actor.user_id, (t_actor.can_read_personal || t_actor.can_write_personal), svc_id,
            grants.admin_domain_ids_csv, grants.domains_nl, grants.subpaths_nl, clamped_limit);

        const std::vector<FileIdRow> pending_rows = sgrn::orm::fromResult<FileIdRow, kPendingIdsQuery>(pending_res);

        BatchIndexResult batch;
        for (const FileIdRow& row : pending_rows) {
            ++batch.processed;
            Result<IndexedDocumentSummary, BackendError> res = co_await indexFile(t_actor, row.file_id, true);
            if (res.hasValue()) {
                ++batch.succeeded;
                batch.documents.push_back(std::move(res.value()));
            } else {
                ++batch.failed;
                SGRN_WARN("IndexingService", "Failed to index file_id={}: {}", row.file_id, res.error().message);
            }
        }
        co_return batch;
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

drogon::Task<Result<IndexingStatusResponse, BackendError>> IndexingService::getStatus(
    const IndexingActor& t_actor, const IndexingScope& t_scope) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
    CO_RETURN_ERROR_IF(db_res.hasError(), db_res.error());
    drogon::orm::DbClientPtr db = db_res.value();

    const int32_t adm = effectiveAdminLevel(t_actor);
    const std::string org_filter = resolveOrgFilter(t_actor, t_scope);
    const std::string dom_filter = t_scope.domain.value_or("");
    const int64_t dir_filter = t_scope.directory_id.value_or(0);
    const std::string path_filter = t_scope.path_prefix.value_or("");
    const int64_t file_filter = t_scope.file_id.value_or(0);
    const int32_t svc_id = t_actor.automated_service_id.value_or(0);
    const HydratedSqlGrants grants = packHydratedGrants(t_actor);

    try {
        IndexingStatusResponse resp;

        drogon::orm::Result counts_res = co_await db->execSqlCoro(kCountsQuery, org_filter, dom_filter, dir_filter, path_filter,
            file_filter, adm, t_actor.organisation, t_actor.user_id, (t_actor.can_read_personal || t_actor.can_write_personal), svc_id,
            grants.admin_domain_ids_csv, grants.domains_nl, grants.subpaths_nl);

        if (!counts_res.empty()) {
            resp.counts = sgrn::orm::fromRow<IndexingStatusCounts, kCountsQuery>(counts_res[0]);
        }

        if (t_scope.file_id.has_value()) {
            drogon::orm::Result doc_res = co_await db->execSqlCoro(kSingleDocQuery, *t_scope.file_id);
            if (!doc_res.empty()) {
                const SingleDocRow row = sgrn::orm::fromRow<SingleDocRow, kSingleDocQuery>(doc_res[0]);
                if (t_actor.canAccessFile(row.organisation, row.domain, row.domain_id, row.full_path, row.owner_user_id,
                        row.owner_service_id, /*t_for_indexing=*/true)) {
                    resp.document = IndexedDocumentSummary{
                        .id = row.id,
                        .file_id = row.file_id,
                        .organisation = row.organisation,
                        .domain = row.domain,
                        .full_path = row.full_path,
                        .extraction_status = row.extraction_status,
                        .extractor_version = row.extractor_version,
                        .extracted_at = row.extracted_at,
                        .extraction_error = row.extraction_error,
                        .text_length = row.text_length,
                        .semantic_status = row.semantic_status,
                        .semantic_indexer_version = row.semantic_indexer_version,
                        .semantic_chunker = row.semantic_chunker,
                        .semantic_embedding_model = row.semantic_embedding_model,
                        .semantic_chunk_count = row.semantic_chunk_count,
                        .semantic_indexed_at = row.semantic_indexed_at,
                        .semantic_error = row.semantic_error,
                    };
                }
            }
        }

        co_return resp;
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

drogon::Task<Result<bool, BackendError>> IndexingService::removeDocument(const IndexingActor& t_actor, int64_t t_file_id) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
    CO_RETURN_ERROR_IF(db_res.hasError(), db_res.error());
    drogon::orm::DbClientPtr db = db_res.value();

    try {
        drogon::orm::Result check_res = co_await db->execSqlCoro(kRemoveCheckQuery, t_file_id);
        if (check_res.empty()) {
            co_return false;
        }
        const RemoveCheckRow row = sgrn::orm::fromRow<RemoveCheckRow, kRemoveCheckQuery>(check_res[0]);
        CO_RETURN_ERROR_IF(!t_actor.canAccessFile(row.organisation, row.domain, row.domain_id, row.full_path, row.owner_user_id,
                               row.owner_service_id, /*t_for_indexing=*/true, /*t_for_delete=*/true),
            BackendError(BackendErrorKind::Auth, "Access Denied: insufficient permissions to remove this indexed document"));

        drogon::orm::Result del_res = co_await db->execSqlCoro("DELETE FROM indexing.documents WHERE id = $1 RETURNING id", row.id);
        co_return !del_res.empty();
    } catch (const std::exception& ex) {
        co_return BackendError(BackendErrorKind::Database, ex.what());
    }
}

} // namespace sgrn::datastore::services::indexing
