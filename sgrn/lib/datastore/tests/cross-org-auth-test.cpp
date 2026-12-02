/*sgrn/lib/datastore/tests/cross-org-auth-test.cpp*/
#include <sgrn/datastore/filters/admin.hpp>
#include <sgrn/datastore/filters/types.hpp>
#include <sgrn/datastore/handlers/admin.hpp>
#include <sgrn/datastore/handlers/storage-admin.hpp>
#include <sgrn/datastore/utils/helpers.hpp>
#include <sgrn/datastore/wire/auth.hpp>

#include <drogon/HttpAppFramework.h>
#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <drogon/drogon.h>
#include <drogon/orm/DbClient.h>
#include <json/json.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{

using namespace drogon;
using sgrn::datastore::filters::AdminLevel;
using sgrn::datastore::filters::AdminLevelCache;
using sgrn::datastore::filters::PlatformAdminFilter;
int g_failures = 0;

#define CHECK(expr)                                                                                                                        \
    do {                                                                                                                                   \
        if (!(expr)) {                                                                                                                     \
            ++g_failures;                                                                                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);                                                                    \
        }                                                                                                                                  \
    } while (0)

HttpRequestPtr makeRequest(HttpMethod t_method, const std::string& t_path, const std::string& t_email, const std::string& t_org,
    int t_user_id = 1, const Json::Value& t_body = Json::Value::null) {
    HttpRequestPtr req;
    if (!t_body.isNull()) {
        req = HttpRequest::newHttpJsonRequest(t_body);
    } else {
        req = HttpRequest::newHttpRequest();
    }
    req->setMethod(t_method);
    req->setPath(t_path);

    sgrn::datastore::auth::SessionClaims claims;
    claims.user.id = t_user_id;
    claims.user.email = t_email;
    claims.user.organisation = t_org;
    claims.user.role = {"admin", 0};
    req->attributes()->insert("session_claims", std::move(claims));
    req->attributes()->insert("user_role_code", sgrn::datastore::filters::UserRoleEnum::ADMIN);
    return req;
}

void testPlatformAdminHelper() {
    std::printf("Testing isPlatformAdmin helper...\n");

    // Default tenant admin: not a platform admin
    const HttpRequestPtr req_a = makeRequest(Get, "/api/v1/admin/users", "admin@orga.com", "OrgA");
    CHECK(!sgrn::datastore::isPlatformAdmin(req_a));
    CHECK(sgrn::datastore::getSessionOrganisation(req_a) == "OrgA");

    const HttpRequestPtr req_b = makeRequest(Get, "/api/v1/admin/users", "admin@orgb.com", "OrgB");
    CHECK(!sgrn::datastore::isPlatformAdmin(req_b));
    CHECK(sgrn::datastore::getSessionOrganisation(req_b) == "OrgB");

    // Environment variable configuration for system admin
    ::setenv("SGRN_SYSTEM_ADMIN_EMAILS", "sysadmin@sgrn.local,super@platform.gov", 1);
    const HttpRequestPtr req_sys = makeRequest(Get, "/api/v1/admin/system/config", "sysadmin@sgrn.local", "PlatformOrg");
    CHECK(sgrn::datastore::isPlatformAdmin(req_sys));

    const HttpRequestPtr req_super = makeRequest(Get, "/api/v1/admin/system/config", "super@platform.gov", "PlatformOrg");
    CHECK(sgrn::datastore::isPlatformAdmin(req_super));

    const HttpRequestPtr req_other = makeRequest(Get, "/api/v1/admin/system/config", "other@platform.gov", "PlatformOrg");
    CHECK(!sgrn::datastore::isPlatformAdmin(req_other));
}

// Platform-only routes are gated by PlatformAdminFilter on the route registration;
// the handlers do not re-check. Drive the real filter (resolved level comes from
// AdminLevelCache, so no DB is needed). Returns the rejection status, or 0 if it passed.
int runPlatformFilter(const HttpRequestPtr& t_req, bool& t_passed) {
    PlatformAdminFilter filter;
    HttpResponsePtr rejected;
    t_passed = false;
    filter.doFilter(t_req, [&](const HttpResponsePtr& t_resp) { rejected = t_resp; }, [&] { t_passed = true; });
    return rejected ? static_cast<int>(rejected->getStatusCode()) : 0;
}

void testStorageAdminPlatformGating() {
    std::printf("Testing platform-only route gating through PlatformAdminFilter...\n");

    ::setenv("SGRN_SYSTEM_ADMIN_EMAILS", "sysadmin@sgrn.local,super@platform.gov", 1);
    AdminLevelCache::instance().setCachedLevel(1, "OrgA", std::nullopt, AdminLevel::NONE);

    struct Route {
        HttpMethod method;
        const char* path;
    };
    const Route routes[] = {
        {Get, "/api/v1/admin/system/config"},
        {Put, "/api/v1/admin/system/config"},
        {Post, "/api/v1/admin/storage/orphans/purge"},
        {Delete, "/api/v1/admin/audit-logs"},
    };

    for (const Route& route : routes) {
        // Tenant admin -> rejected with 403 before reaching the handler.
        bool passed = false;
        drogon::HttpRequestPtr req_tenant = makeRequest(route.method, route.path, "admin@orga.com", "OrgA");
        CHECK(runPlatformFilter(req_tenant, passed) == k403Forbidden);
        CHECK(!passed);

        // Configured platform admin -> passes the filter.
        drogon::HttpRequestPtr req_platform = makeRequest(route.method, route.path, "sysadmin@sgrn.local", "PlatformOrg");
        CHECK(runPlatformFilter(req_platform, passed) == 0);
        CHECK(passed);
    }
}

void testAuditLogsPurgeGating() {
    std::printf("Testing DELETE /admin/audit-logs retention floor...\n");

    sgrn::datastore::handlers::admin::AdminApiHandler handler;

    // Platform admin attempting purge with retention < 90 days -> 400 Bad Request
    const HttpRequestPtr req_plat_short = makeRequest(Delete, "/api/v1/admin/audit-logs", "sysadmin@sgrn.local", "PlatformOrg");
    req_plat_short->setParameter("older_than_days", "30");
    const HttpResponsePtr resp_plat_short = sync_wait(handler.handlePurgeAuditLogs(req_plat_short));
    CHECK(resp_plat_short->getStatusCode() == k400BadRequest);
}

void testPermissionsCrossOrgFilterGating() {
    std::printf("Testing GET /admin/permissions foreign organisation parameter rejection...\n");

    sgrn::datastore::handlers::admin::AdminApiHandler handler;

    // Admin A passes organisation=OrgB -> rejected with 403 Forbidden
    const HttpRequestPtr req_cross_org = makeRequest(Get, "/api/v1/admin/permissions", "admin@orga.com", "OrgA");
    req_cross_org->setParameter("organisation", "OrgB");
    const HttpResponsePtr resp_cross = sync_wait(handler.handleListPermissions(req_cross_org));
    CHECK(resp_cross->getStatusCode() == k403Forbidden);
}

void testUserRegistrationCrossOrgGating() {
    std::printf("Testing POST /admin/users/register cross-org body rejection...\n");

    sgrn::datastore::handlers::admin::AdminApiHandler handler;

    // Admin A sends registration with organisation=OrgB in payload
    Json::Value reg_json;
    reg_json["first_name"] = "Alice";
    reg_json["family_name"] = "Smith";
    reg_json["email"] = "alice@orgb.com";
    reg_json["password"] = "SecretPassword123!";
    reg_json["organisation"] = "OrgB";
    const HttpRequestPtr req_reg = makeRequest(Post, "/api/v1/admin/users/register", "admin@orga.com", "OrgA", 1, reg_json);

    const HttpResponsePtr resp_reg = sync_wait(handler.handleRegisterUser(req_reg));
    CHECK(resp_reg->getStatusCode() == k403Forbidden);
}

void testGetUsersCrossOrgParamGating() {
    std::printf("Testing GET /admin/users foreign organisation parameter rejection...\n");

    sgrn::datastore::handlers::admin::AdminApiHandler handler;

    // Admin A passes ?organisation=OrgB -> rejected with 403 Forbidden
    const HttpRequestPtr req_users = makeRequest(Get, "/api/v1/admin/users", "admin@orga.com", "OrgA");
    req_users->setParameter("organisation", "OrgB");

    const HttpResponsePtr resp_users = sync_wait(handler.handleGetUsers(req_users));
    CHECK(resp_users->getStatusCode() == k403Forbidden);
}

void testStorageAdminUpdateQuotaCrossOrgGating() {
    std::printf("Testing PUT /admin/quotas foreign organisation quota tampering rejection...\n");

    sgrn::datastore::handlers::storage_admin::StorageAdminHandler handler;

    // Admin A attempts to update OrgB quota
    Json::Value q_json;
    q_json["kind"] = "organisation";
    q_json["name"] = "OrgB";
    q_json["storage_limit_bytes"] = 1048576;
    const HttpRequestPtr req_quota = makeRequest(Put, "/api/v1/admin/quotas", "admin@orga.com", "OrgA", 1, q_json);

    const HttpResponsePtr resp_quota = sync_wait(handler.handleUpdateQuota(req_quota));
    CHECK(resp_quota->getStatusCode() == k403Forbidden);
}

} // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;

    std::printf("============================================================\n");
    std::printf("Running cross_org_auth_test...\n");
    std::printf("============================================================\n");

    testPlatformAdminHelper();
    testStorageAdminPlatformGating();
    testAuditLogsPurgeGating();
    testPermissionsCrossOrgFilterGating();
    testUserRegistrationCrossOrgGating();
    testGetUsersCrossOrgParamGating();
    testStorageAdminUpdateQuotaCrossOrgGating();

    if (g_failures == 0) {
        std::printf("cross_org_auth_test: ALL CHECKS PASSED\n");
    } else {
        std::fprintf(stderr, "cross_org_auth_test: %d FAILURE(S)\n", g_failures);
    }

    // NOTE: _exit(), not return. Handlers touch drogon::app().getDbClient(),
    // which instantiates the framework singleton; its static teardown segfaults
    // when the event loop never ran. Flush first so no output is lost, then
    // bypass static destructors with the exit code (same as crud-binds-test.cpp).
    std::fflush(stdout);
    std::fflush(stderr);
    _exit(g_failures == 0 ? 0 : 1);
}
