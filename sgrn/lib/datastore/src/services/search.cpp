#include <sgrn/datastore/services/search.hpp>

#include <sgrn/datastore/core/db.hpp>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/debug.hpp>

#include <algorithm>
#include <string>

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

// Full-text search (`content_tsv @@ websearch_to_tsquery`).
// Shares the 6-branch ACL predicate with kSearchTrigramQuery:
//   $8 (admin_level): >=3 platform, >=2 org, 1 domain-admin ($13 CSV domain IDs),
//   or personal owner ($10/$11), service owner ($12), or paired newline-delimited
//   (domain, allowed_subpath) grants ($14/$15) unpacked via unnest().
// The coalesce subqueries cross-check d.organisation/d.domain against live ownership.
static constexpr char kSearchFtsQuery[] =
    "WITH q AS (SELECT websearch_to_tsquery('simple', unaccent($2::text)) AS tsq) "
    "SELECT d.id AS document_id, d.file_id, d.organisation, d.domain, d.full_path, "
    "       d.mime_type, d.extension, d.original_size, "
    "       ts_rank_cd(b.content_tsv, q.tsq)::float8 AS rank, "
    "       ts_headline('simple', b.content_text, q.tsq, 'StartSel=«,StopSel=»,MaxFragments=2,MaxWords=30,MinWords=10') AS "
    "snippet, "
    "       d.extracted_at::text AS extracted_at, "
    "       count(*) OVER()::bigint AS total_hits "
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
    "       d.mime_type, d.extension, d.original_size, "
    "       similarity(left(b.content_text, 65536), $2)::float8 AS rank, "
    "       left(b.content_text, 280) AS snippet, "
    "       d.extracted_at::text AS extracted_at, "
    "       count(*) OVER()::bigint AS total_hits "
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

static constexpr char kGetDocumentContentQuery[] =
    "SELECT d.id AS document_id, d.file_id, "
    "       coalesce(u.organisation, a.organisation, dom.organisation) AS organisation, "
    "       coalesce(dom.name, f.domain, u.domain, 'default') AS domain, f.domain_id, f.full_path, "
    "       f.user_id AS owner_user_id, f.automated_service_id AS owner_service_id, "
    "       d.mime_type, d.extension, c.format_hint, d.extractor_version, "
    "       d.extracted_at::text AS extracted_at, left(b.content_text, 1048576) AS content_text "
    "FROM indexing.documents d "
    "JOIN indexing.content c ON c.document_id = d.id "
    "JOIN indexing.content_blobs b ON b.content_sha512 = c.text_blob_sha512 "
    "JOIN storage.files f ON f.id = d.file_id "
    "LEFT JOIN core.users u ON u.id = f.user_id "
    "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
    "LEFT JOIN core.domains dom ON dom.id = f.domain_id "
    "WHERE d.file_id = $1 AND d.extraction_status = 'extracted'";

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
    const std::string mode = (t_query.mode == "trigram") ? "trigram" : "fts";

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

        if (mode == "trigram") {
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

Task<Result<IndexedDocumentContent, BackendError>> SearchService::getDocumentContent(const SearchActor& t_actor, int64_t t_file_id) {
    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_IF_ERROR_PROPAGATE(db_res);

    drogon::orm::DbClientPtr db = db_res.value();

    try {
        drogon::orm::Result rows = co_await db->execSqlCoro(kGetDocumentContentQuery, t_file_id);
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

} // namespace sgrn::datastore::services::search
