// admin-audit.cpp — Audit-log administration.
#include "admin-common.hpp"

#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/utils/json-serialization.hpp>

#include <optional>

namespace sgrn::datastore::handlers::admin
{
using namespace drogon;

namespace detail
{

// The response is deliberately separate from AuditVerificationResult: this is
// the HTTP contract, while AuditVerificationResult is the datastore result.
struct AuditVerificationResponse {
    bool is_valid{false};
    int64_t total_rows{0};
    int64_t verified_checkpoints{0};
    std::string status;
    std::string message;
    std::optional<int64_t> first_broken_seq;
    std::optional<int64_t> first_broken_id;
};

struct AuditLogEntry {
    int64_t id{0};
    std::string organisation;
    std::string actor_type;
    std::optional<int32_t> actor_id;
    std::string actor_name;
    std::string action;
    std::string target_type;
    std::string target_id;
    std::string ip;
    std::string status;
    std::string created_at;
    sgrn::json::RawJson details{"{}"};
};

struct AuditLogsResponse {
    std::vector<AuditLogEntry> audit_logs;
    int32_t limit{0};
    int32_t offset{0};
};

struct AuditPurgeResponse {
    int64_t records_purged{0};
    int32_t older_than_days{0};
    std::string message;
};

struct AuditPurgeDetails {
    int32_t older_than_days{0};
    int64_t records_purged{0};
    std::string cleared_by;
    std::string target_organisation;
    std::string status_message;
};

struct AuditVerificationDetails {
    std::string target_organisation;
    bool is_valid{false};
    int64_t total_rows{0};
    int64_t verified_checkpoints{0};
};

struct AuditOrganisationRow {
    std::string organisation;
};

struct AuditPurgeResultRow {
    int64_t purged_count{0};
    std::string status_message;
};

static constexpr char kAuditOrganisationsQuery[] = "SELECT DISTINCT organisation FROM core.audit_logs ORDER BY organisation";
static constexpr char kPurgeAuditLogsQuery[] =
    "SELECT purged_count, status_message FROM core.purge_audit_logs($1::text, ($2 || ' days')::interval)";

} // namespace detail

} // namespace sgrn::datastore::handlers::admin

namespace sgrn::datastore::handlers::admin
{

Task<HttpResponsePtr> AdminApiHandler::handleGetAuditLogs(HttpRequestPtr tsp_req) {
    try {
        const std::string org = sgrn::datastore::getSessionOrganisation(tsp_req);

        const std::string actor_type = tsp_req->getParameter("actor_type");
        const std::string action = tsp_req->getParameter("action");
        const std::string status = tsp_req->getParameter("status");
        const std::string limit_raw = tsp_req->getParameter("limit");
        const std::string offset_raw = tsp_req->getParameter("offset");

        int32_t limit = limit_raw.empty() ? 50 : std::stoi(limit_raw);
        int32_t offset = offset_raw.empty() ? 0 : std::stoi(offset_raw);

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));

        drogon::orm::DbClientPtr db = db_res.value();

        static constexpr char kQuerySelect[] =
            "SELECT id, organisation, actor_type, actor_id, actor_name, action, target_type, target_id, ip::text AS ip, "
            "status, created_at, details FROM core.audit_logs ";
        std::string query = std::string(kQuerySelect) + "WHERE organisation = $1";
        std::vector<std::string> params = {org};
        int p_idx = 2;

        if (!actor_type.empty()) {
            query += " AND actor_type = $" + std::to_string(p_idx++);
            params.push_back(actor_type);
        }
        if (!action.empty()) {
            query += " AND action = $" + std::to_string(p_idx++);
            params.push_back(action);
        }
        if (!status.empty()) {
            query += " AND status = $" + std::to_string(p_idx++);
            params.push_back(status);
        }

        const int limit_idx = p_idx++;
        const int offset_idx = p_idx++;
        query += " ORDER BY created_at DESC LIMIT $" + std::to_string(limit_idx) + " OFFSET $" + std::to_string(offset_idx);
        params.push_back(std::to_string(limit));
        params.push_back(std::to_string(offset));

        drogon::orm::Result res = co_await sgrn::datastore::core::execSqlCoroVec(db, query, params);

        detail::AuditLogsResponse resp{
            .audit_logs = sgrn::orm::fromResult<detail::AuditLogEntry, kQuerySelect>(res),
            .limit = limit,
            .offset = offset,
        };
        co_return createTypedResponse(tsp_req, resp, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to fetch audit logs: {}", e.what());
        co_return createTypedResponse(
            BackendErrorResponse{std::string("Failed to fetch audit logs: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handlePurgeAuditLogs(HttpRequestPtr tsp_req) {
    try {
        // Platform-only: gated by PlatformAdminFilter on the route registration (see kRoutes);
        // the handler does not re-check.
        const detail::RequestContext ctx = detail::requestContext(tsp_req);
        const int32_t actor_id = ctx.actor_id;
        const std::string actor_name = ctx.actor_name;

        const std::string days_raw = tsp_req->getParameter("older_than_days");
        int32_t days = days_raw.empty() ? 90 : std::stoi(days_raw);
        if (days < 90) {
            co_return createTypedResponse(
                BackendErrorResponse{"Audit logs purge requires a minimum retention period of 90 days", k400BadRequest, "AdminApi"});
        }

        const std::string org_filter = tsp_req->getParameter("organisation");

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));

        drogon::orm::DbClientPtr db = db_res.value();

        int64_t purged_count = 0;
        std::vector<std::string> orgs_to_purge;
        if (!org_filter.empty()) {
            orgs_to_purge.push_back(org_filter);
        } else {
            drogon::orm::Result org_rows = co_await db->execSqlCoro(detail::kAuditOrganisationsQuery);
            for (const detail::AuditOrganisationRow& row :
                sgrn::orm::fromResult<detail::AuditOrganisationRow, detail::kAuditOrganisationsQuery>(org_rows)) {
                orgs_to_purge.push_back(row.organisation);
            }
        }

        std::string purge_status_msg;
        for (const std::string& target_org : orgs_to_purge) {
            drogon::orm::Result res = co_await db->execSqlCoro(detail::kPurgeAuditLogsQuery, target_org, std::to_string(days));
            if (!res.empty()) {
                const detail::AuditPurgeResultRow row =
                    sgrn::orm::fromRow<detail::AuditPurgeResultRow, detail::kPurgeAuditLogsQuery>(res[0]);
                purged_count += row.purged_count;
                if (purge_status_msg.empty()) {
                    purge_status_msg = row.status_message;
                }
            }
        }

        // Auditable Clearance: Log an immutable audit entry documenting the purge operation!
        detail::AuditPurgeDetails details{
            .older_than_days = days,
            .records_purged = purged_count,
            .cleared_by = actor_name,
            .target_organisation = org_filter.empty() ? "all" : org_filter,
            .status_message = purge_status_msg,
        };

        const std::string log_org = org_filter.empty() ? "platform" : org_filter;
        co_await sgrn::datastore::audit::AuditLogger::log(db, log_org, "user", actor_id, actor_name, "audit.purged", "audit_logs", log_org,
            tsp_req->getPeerAddr().toIp(), details, "success");

        detail::AuditPurgeResponse resp;
        resp.records_purged = purged_count;
        resp.older_than_days = days;
        resp.message = purge_status_msg.empty() ? "Audit logs purged successfully" : purge_status_msg;

        co_return createTypedResponse(tsp_req, resp, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to purge audit logs: {}", e.what());
        co_return createTypedResponse(
            BackendErrorResponse{std::string("Failed to purge audit logs: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleVerifyAuditLogs(HttpRequestPtr tsp_req) {
    try {
        const std::string session_org = sgrn::datastore::getSessionOrganisation(tsp_req);
        const bool is_platform = sgrn::datastore::isPlatformAdmin(tsp_req);

        std::string target_org = session_org;
        const std::string q_org = tsp_req->getParameter("organisation");
        if (!q_org.empty()) {
            if (!is_platform && q_org != session_org) {
                co_return createTypedResponse(
                    BackendErrorResponse{"Forbidden: cannot verify audit logs of another organisation", k403Forbidden, "AdminApi"});
            }
            target_org = q_org;
        } else if (is_platform) {
            target_org = ""; // verify all
        }

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        sgrn::datastore::audit::AuditVerificationResult verify_res =
            co_await sgrn::datastore::audit::AuditLogger::verifyChain(db, target_org);

        // Audit the verification run
        const detail::RequestContext ctx = detail::requestContext(tsp_req);
        const int32_t actor_id = ctx.actor_id;
        const std::string actor_name = ctx.actor_name;

        co_await sgrn::datastore::audit::AuditLogger::log(db, session_org, "user", actor_id, actor_name, "audit.verified", "audit_logs",
            target_org, tsp_req->getPeerAddr().toIp(),
            detail::AuditVerificationDetails{
                .target_organisation = target_org.empty() ? "all" : target_org,
                .is_valid = verify_res.is_valid,
                .total_rows = verify_res.total_rows,
                .verified_checkpoints = verify_res.verified_checkpoints,
            },
            verify_res.is_valid ? "success" : "failure");

        detail::AuditVerificationResponse resp;
        resp.is_valid = verify_res.is_valid;
        resp.total_rows = verify_res.total_rows;
        resp.verified_checkpoints = verify_res.verified_checkpoints;
        resp.status = verify_res.is_valid ? "verified" : "tampered";
        resp.message = verify_res.failure_reason;
        if (!verify_res.is_valid) {
            resp.first_broken_seq = verify_res.first_broken_seq;
            resp.first_broken_id = verify_res.first_broken_id;
        }

        co_return createTypedResponse(tsp_req, resp, verify_res.is_valid ? k200OK : k409Conflict);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to verify audit logs: {}", e.what());
        co_return createTypedResponse(
            BackendErrorResponse{std::string("Failed to verify audit logs: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

} // namespace sgrn::datastore::handlers::admin
