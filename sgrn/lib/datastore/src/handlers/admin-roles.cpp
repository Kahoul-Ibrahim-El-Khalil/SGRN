// admin-roles.cpp — Role administration.
#include "admin-common.hpp"

#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/utils/json-serialization.hpp>

namespace sgrn::datastore::handlers::admin
{
using namespace drogon;

namespace detail
{
struct CreateRoleRequest {
    std::string name;
    std::string description;
    sgrn::json::RawJson permissions{"[]"};
};

struct UpdateRoleRequest {
    std::optional<std::string> description;
    std::optional<sgrn::json::RawJson> permissions;
};

struct RoleTargetRequest {
    int32_t role_id{0};
    std::optional<int32_t> user_id;
    std::optional<int32_t> automated_service_id;
};

struct SuccessMessageResponse {
    std::string message;
};

struct RoleCreatedResponse {
    int32_t role_id{0};
    std::string message;
};

struct RoleAssignmentEntry {
    int32_t role_id{0};
    std::string role_name;
    std::string target_type;
    int32_t target_id{0};
    std::string target_label;
};

struct RoleAssignmentRow {
    int32_t role_id{0};
    std::string role_name;
    std::optional<int32_t> user_id;
    std::optional<int32_t> automated_service_id;
    std::optional<std::string> user_email;
    std::optional<std::string> service_name;
};

struct RoleAssignmentsResponse {
    std::vector<RoleAssignmentEntry> assignments;
    std::size_t count{0};
};

struct RoleListEntry {
    int32_t id{0};
    std::string name;
    std::string description;
    bool is_system{false};
    std::string created_at;
    std::string updated_at;
    sgrn::json::RawJson permissions{"[]"};
};

struct RoleListResponse {
    std::vector<RoleListEntry> roles;
};
} // namespace detail
using namespace detail;

Task<HttpResponsePtr> AdminApiHandler::handleGetRoles(HttpRequestPtr tsp_req) {
    try {
        const detail::RequestContext context = detail::requestContext(tsp_req);

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        sgrn::datastore::services::admin::AdminRepository repository(db);
        Result<std::vector<sgrn::datastore::services::admin::RoleRecord>, BackendError> res =
            co_await repository.listRoles(context.organisation);
        CO_RETURN_IF(res.hasError(), createTypedResponse(BackendErrorResponse{AdminApiError::DbError}));

        RoleListResponse resp;
        resp.roles.reserve(res.value().size());
        for (const sgrn::datastore::services::admin::RoleRecord& row : res.value()) {
            const std::string& raw_perms = row.permissions;
            Json::CharReaderBuilder builder;
            Json::Value perms_json;
            std::string errs;
            const std::unique_ptr<Json::CharReader> up_reader(builder.newCharReader());
            const bool valid = up_reader->parse(raw_perms.data(), raw_perms.data() + raw_perms.size(), &perms_json, &errs);
            resp.roles.push_back({row.id, row.name, row.description, row.system, row.created_at, row.updated_at,
                valid ? sgrn::json::RawJson(raw_perms) : sgrn::json::RawJson("[]")});
        }
        co_return createTypedResponse(tsp_req, resp, k200OK);
    } catch (const std::exception& e) {
        co_return createTypedResponse(BackendErrorResponse{std::string("Failed to get roles: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleCreateRole(HttpRequestPtr tsp_req) {
    try {
        const detail::RequestContext context = detail::requestContext(tsp_req);

        Result<CreateRoleRequest, std::string> req_res = parseTypedRequest<CreateRoleRequest>(tsp_req);
        CO_RETURN_IF(req_res.hasError() || req_res->name.empty(),
            createTypedResponse(BackendErrorResponse{"Role 'name' string is required", k400BadRequest, "AdminApi"}));

        const CreateRoleRequest& req = req_res.value();
        const std::string& name = req.name;
        const std::string& desc = req.description;
        const std::string& perms_str = req.permissions.str;

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        sgrn::datastore::services::admin::AdminRepository repository(db);
        Result<int32_t, BackendError> res = co_await repository.createRole(context.organisation, name, desc, perms_str);
        CO_RETURN_IF(res.hasError(), createTypedResponse(BackendErrorResponse{AdminApiError::DbError}));

        const int32_t role_id = res.value();

        co_await sgrn::datastore::audit::AuditLogger::log(db, context.organisation, "user", context.actor_id, context.actor_name,
            "role.created", "role", std::to_string(role_id), tsp_req->getPeerAddr().toIp(), req, "success");

        co_return createTypedResponse(tsp_req, RoleCreatedResponse{role_id, "Custom role created successfully"}, k201Created);
    } catch (const std::exception& e) {
        co_return createTypedResponse(BackendErrorResponse{std::string("Failed to create role: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleUpdateRole(HttpRequestPtr tsp_req, std::string t_id) {
    try {
        const int32_t role_id = std::stoi(t_id);
        const detail::RequestContext context = detail::requestContext(tsp_req);

        Result<UpdateRoleRequest, std::string> req_res = parseTypedRequest<UpdateRoleRequest>(tsp_req);
        CO_RETURN_IF(req_res.hasError(), createTypedResponse(BackendErrorResponse{AdminApiError::InvalidPayload}));
        const UpdateRoleRequest& req = req_res.value();

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        std::optional<std::string> description = req.description;
        std::optional<std::string> permissions;
        if (req.permissions.has_value()) {
            permissions = req.permissions->str;
        }

        sgrn::datastore::services::admin::AdminRepository repository(db);
        Result<bool, BackendError> res = co_await repository.updateRole(role_id, context.organisation, description, permissions);
        CO_RETURN_IF(res.hasError() || !res.value(),
            createTypedResponse(BackendErrorResponse{"Role not found or is a protected system role", k400BadRequest, "AdminApi"}));

        co_await sgrn::datastore::audit::AuditLogger::log(db, context.organisation, "user", context.actor_id, context.actor_name,
            "role.updated", "role", std::to_string(role_id), tsp_req->getPeerAddr().toIp(), req, "success");

        co_return createTypedResponse(tsp_req, SuccessMessageResponse{"Role updated successfully"}, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to update role: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{std::string("Failed to update role: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleDeleteRole(HttpRequestPtr tsp_req, std::string t_id) {
    try {
        const int32_t role_id = std::stoi(t_id);
        const detail::RequestContext context = detail::requestContext(tsp_req);

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        sgrn::datastore::services::admin::AdminRepository repository(db);
        Result<bool, BackendError> res = co_await repository.deleteRole(role_id, context.organisation);
        CO_RETURN_IF(res.hasError() || !res.value(),
            createTypedResponse(BackendErrorResponse{"Role not found or is a protected system role", k400BadRequest, "AdminApi"}));

        co_await sgrn::datastore::audit::AuditLogger::log(db, context.organisation, "user", context.actor_id, context.actor_name,
            "role.deleted", "role", std::to_string(role_id), tsp_req->getPeerAddr().toIp(), sgrn::json::RawJson("{}"), "success");

        co_return createTypedResponse(tsp_req, SuccessMessageResponse{"Role deleted successfully"}, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to delete role: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{std::string("Failed to delete role: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleAssignRole(HttpRequestPtr tsp_req) {
    try {
        const detail::RequestContext context = detail::requestContext(tsp_req);
        const std::string& org = context.organisation;
        const bool is_platform = sgrn::datastore::isPlatformAdmin(tsp_req);
        const int32_t actor_id = context.actor_id;
        const std::string& actor_name = context.actor_name;

        Result<RoleTargetRequest, std::string> req_res = parseTypedRequest<RoleTargetRequest>(tsp_req);
        CO_RETURN_IF(req_res.hasError() || req_res->role_id <= 0,
            createTypedResponse(BackendErrorResponse{"'role_id' is required", k400BadRequest, "AdminApi"}));

        const RoleTargetRequest& req = req_res.value();
        const int32_t role_id = req.role_id;
        const std::optional<int32_t>& user_id = req.user_id;
        const std::optional<int32_t>& service_id = req.automated_service_id;

        if (!user_id.has_value() && !service_id.has_value()) {
            co_return createTypedResponse(
                BackendErrorResponse{"Specify either 'user_id' or 'automated_service_id'", k400BadRequest, "AdminApi"});
        }

        // Escalation guard: self-grant is strictly forbidden (checked before DB dependency)
        if (user_id.has_value() && *user_id == actor_id) {
            Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
            if (!db_res.hasError()) {
                co_await sgrn::datastore::audit::AuditLogger::log(db_res.value(), org, "user", actor_id, actor_name,
                    "role.assign_rejected_self_grant", "user", std::to_string(*user_id), tsp_req->getPeerAddr().toIp(), req, "failed");
            }
            co_return createTypedResponse(
                BackendErrorResponse{"Forbidden: cannot assign roles to yourself (self-grant prohibited)", k403Forbidden, "AdminApi"});
        }

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();
        sgrn::datastore::services::admin::AdminRepository repository(db);
        const sgrn::datastore::services::admin::RoleTarget target{user_id, service_id};

        if (!is_platform) {
            Result<sgrn::datastore::services::admin::RoleAccess, BackendError> role_hit = co_await repository.roleAccess(role_id);
            if (role_hit.hasError() || role_hit.value().organisation != org) {
                co_return createTypedResponse(BackendErrorResponse{"Role not found in caller's organisation", k404NotFound, "AdminApi"});
            }
            if (role_hit.value().system) {
                co_await sgrn::datastore::audit::AuditLogger::log(db, org, "user", actor_id, actor_name, "role.assign_rejected_above_level",
                    "role", std::to_string(role_id), tsp_req->getPeerAddr().toIp(), req, "failed");
                co_return createTypedResponse(
                    BackendErrorResponse{"Forbidden: cannot assign system roles (above level)", k403Forbidden, "AdminApi"});
            }
            if (user_id.has_value()) {
                Result<sgrn::datastore::services::admin::SubjectOrganisation, BackendError> u_hit =
                    co_await repository.userOrganisation(*user_id);
                if (u_hit.hasError() || u_hit.value().organisation != org) {
                    co_return createTypedResponse(
                        BackendErrorResponse{"User not found in caller's organisation", k404NotFound, "AdminApi"});
                }
            }
            if (service_id.has_value()) {
                Result<sgrn::datastore::services::admin::SubjectOrganisation, BackendError> s_hit =
                    co_await repository.serviceOrganisation(*service_id);
                if (s_hit.hasError() || s_hit.value().organisation != org) {
                    co_return createTypedResponse(
                        BackendErrorResponse{"Automated service not found in caller's organisation", k404NotFound, "AdminApi"});
                }
            }
        }

        Result<void, BackendError> assigned = co_await repository.assignRole(target, role_id);
        CO_RETURN_IF(assigned.hasError(), createTypedResponse(BackendErrorResponse{AdminApiError::DbError}));

        co_await sgrn::datastore::audit::AuditLogger::log(db, org, "user", actor_id, actor_name, "role.assigned",
            user_id.has_value() ? "user" : "automated_service",
            user_id.has_value() ? std::to_string(*user_id) : std::to_string(*service_id), tsp_req->getPeerAddr().toIp(), req, "success");

        if (user_id.has_value()) {
            sgrn::datastore::filters::AdminLevelCache::instance().invalidateUser(*user_id);
        }

        co_return createTypedResponse(tsp_req, SuccessMessageResponse{"Role assigned successfully"}, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to assign role: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{std::string("Failed to assign role: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleRevokeRole(HttpRequestPtr tsp_req) {
    try {
        const detail::RequestContext context = detail::requestContext(tsp_req);
        const std::string& org = context.organisation;
        const bool is_platform = sgrn::datastore::isPlatformAdmin(tsp_req);
        const int32_t actor_id = context.actor_id;
        const std::string& actor_name = context.actor_name;

        Result<RoleTargetRequest, std::string> req_res = parseTypedRequest<RoleTargetRequest>(tsp_req);
        CO_RETURN_IF(req_res.hasError() || req_res->role_id <= 0,
            createTypedResponse(BackendErrorResponse{"'role_id' is required", k400BadRequest, "AdminApi"}));

        const RoleTargetRequest& req = req_res.value();
        const int32_t role_id = req.role_id;
        const std::optional<int32_t>& user_id = req.user_id;
        const std::optional<int32_t>& service_id = req.automated_service_id;

        if (!user_id.has_value() && !service_id.has_value()) {
            co_return createTypedResponse(
                BackendErrorResponse{"Specify either 'user_id' or 'automated_service_id'", k400BadRequest, "AdminApi"});
        }

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();
        sgrn::datastore::services::admin::AdminRepository repository(db);
        const sgrn::datastore::services::admin::RoleTarget target{user_id, service_id};

        // Escalation guard: protect the last active platform administrator
        if (user_id.has_value()) {
            Result<bool, BackendError> last_admin = co_await repository.isLastPlatformAdmin(*user_id);
            if (!last_admin.hasError() && last_admin.value()) {
                co_await sgrn::datastore::audit::AuditLogger::log(db, org, "user", actor_id, actor_name, "role.revoke_rejected_last_admin",
                    "user", std::to_string(*user_id), tsp_req->getPeerAddr().toIp(), req, "failed");
                co_return createTypedResponse(BackendErrorResponse{
                    "Forbidden: cannot revoke role from the last active platform administrator", k403Forbidden, "AdminApi"});
            }
        }

        if (!is_platform) {
            Result<sgrn::datastore::services::admin::RoleAccess, BackendError> role_hit = co_await repository.roleAccess(role_id);
            if (role_hit.hasError() || role_hit.value().organisation != org) {
                co_return createTypedResponse(BackendErrorResponse{"Role not found in caller's organisation", k404NotFound, "AdminApi"});
            }
            if (role_hit.value().system) {
                co_await sgrn::datastore::audit::AuditLogger::log(db, org, "user", actor_id, actor_name, "role.revoke_rejected_above_level",
                    "role", std::to_string(role_id), tsp_req->getPeerAddr().toIp(), req, "failed");
                co_return createTypedResponse(
                    BackendErrorResponse{"Forbidden: cannot revoke system roles (above level)", k403Forbidden, "AdminApi"});
            }
            if (user_id.has_value()) {
                Result<sgrn::datastore::services::admin::SubjectOrganisation, BackendError> u_hit =
                    co_await repository.userOrganisation(*user_id);
                if (u_hit.hasError() || u_hit.value().organisation != org) {
                    co_return createTypedResponse(
                        BackendErrorResponse{"User not found in caller's organisation", k404NotFound, "AdminApi"});
                }
            }
            if (service_id.has_value()) {
                Result<sgrn::datastore::services::admin::SubjectOrganisation, BackendError> s_hit =
                    co_await repository.serviceOrganisation(*service_id);
                if (s_hit.hasError() || s_hit.value().organisation != org) {
                    co_return createTypedResponse(
                        BackendErrorResponse{"Automated service not found in caller's organisation", k404NotFound, "AdminApi"});
                }
            }
        }

        Result<void, BackendError> revoked = co_await repository.revokeRole(target, role_id);
        CO_RETURN_IF(revoked.hasError(), createTypedResponse(BackendErrorResponse{AdminApiError::DbError}));

        co_await sgrn::datastore::audit::AuditLogger::log(db, org, "user", actor_id, actor_name, "role.revoked",
            user_id.has_value() ? "user" : "automated_service",
            user_id.has_value() ? std::to_string(*user_id) : std::to_string(*service_id), tsp_req->getPeerAddr().toIp(), req, "success");

        if (user_id.has_value()) {
            sgrn::datastore::filters::AdminLevelCache::instance().invalidateUser(*user_id);
        }

        co_return createTypedResponse(tsp_req, SuccessMessageResponse{"Role revoked successfully"}, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to revoke role: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{std::string("Failed to revoke role: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

// GET /api/v1/admin/roles/assignments — who currently holds which role.
// Org-scoped: role org gates the row set, and targets of a foreign org are
// filtered out (defense in depth; assignment writes already enforce this).
Task<HttpResponsePtr> AdminApiHandler::handleListRoleAssignments(HttpRequestPtr tsp_req) {
    try {
        const detail::RequestContext context = detail::requestContext(tsp_req);

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        CO_RETURN_IF(db_res.hasError(), createTypedResponse(BackendErrorResponse{db_res.error()}));
        drogon::orm::DbClientPtr db = db_res.value();

        static constexpr char kRoleAssignmentsQuery[] = "SELECT ur.role_id, r.name AS role_name, ur.user_id, ur.automated_service_id, "
                                                        "       u.email AS user_email, a.name AS service_name "
                                                        "FROM core.user_roles ur "
                                                        "JOIN core.roles r ON r.id = ur.role_id "
                                                        "LEFT JOIN core.users u ON u.id = ur.user_id "
                                                        "LEFT JOIN core.automated_services a ON a.id = ur.automated_service_id "
                                                        "WHERE r.organisation = $1 "
                                                        "  AND (ur.user_id IS NULL OR u.organisation = $1) "
                                                        "  AND (ur.automated_service_id IS NULL OR a.organisation = $1) "
                                                        "ORDER BY ur.role_id, ur.user_id NULLS LAST, ur.automated_service_id NULLS LAST";
        drogon::orm::Result res = co_await sgrn::datastore::core::execSqlCoroVec(db, kRoleAssignmentsQuery, {context.organisation});

        const std::vector<detail::RoleAssignmentRow> rows = sgrn::orm::fromResult<detail::RoleAssignmentRow, kRoleAssignmentsQuery>(res);
        std::vector<RoleAssignmentEntry> assignments;
        assignments.reserve(rows.size());
        for (const detail::RoleAssignmentRow& row : rows) {
            RoleAssignmentEntry item;
            item.role_id = row.role_id;
            item.role_name = row.role_name;
            if (!row.user_id.has_value()) {
                item.target_type = "automated_service";
                item.target_id = row.automated_service_id.value();
                item.target_label = row.service_name.value();
            } else {
                item.target_type = "user";
                item.target_id = *row.user_id;
                item.target_label = row.user_email.value();
            }
            assignments.push_back(std::move(item));
        }

        co_return createTypedResponse(tsp_req, RoleAssignmentsResponse{std::move(assignments), rows.size()}, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to list role assignments: {}", e.what());
        co_return createTypedResponse(
            BackendErrorResponse{std::string("Failed to list role assignments: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

} // namespace sgrn::datastore::handlers::admin
