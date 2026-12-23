// auth-introspect-test.cpp — Contract & unit tests for GET /api/v1/auth/introspect (Phase 1 / D2).
//
// Verifies:
//   1. Missing, malformed, unknown, expired, and evicted tokens return 401.
//   2. Valid user session returns 200 with minimal claims (id, email, organisation,
//      domain, admin_level, is_platform_admin, actor_type="user", expires_at)
//      and live AdminLevelCache resolution.
//   3. Valid automated service session returns 200 with actor_type="service",
//      admin_level=0, is_platform_admin=false.
//   4. Response never exposes password hashes, service secrets, or raw tokens.

#include <sgrn/datastore/filters/admin.hpp>
#include <sgrn/datastore/handlers/auth.hpp>
#include <sgrn/datastore/session/SessionStore.hpp>
#include <sgrn/datastore/wire/auth.hpp>

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <drogon/utils/coroutine.h>
#include <json/json.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace
{

using namespace drogon;
using sgrn::datastore::auth::SessionClaims;
using sgrn::datastore::filters::AdminLevel;
using sgrn::datastore::filters::AdminLevelCache;
using sgrn::datastore::handlers::auth::AuthApiHandler;
using sgrn::datastore::session::SessionStore;

int g_failures = 0;

#define CHECK(expr)                                                                                                                        \
    do {                                                                                                                                   \
        if (!(expr)) {                                                                                                                     \
            ++g_failures;                                                                                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);                                                                    \
        }                                                                                                                                  \
    } while (0)

Json::Value parseJson(std::string_view t_body) {
    Json::Value v;
    Json::CharReaderBuilder builder;
    std::string errors;
    const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    if (!reader->parse(t_body.data(), t_body.data() + t_body.size(), &v, &errors)) {
        ++g_failures;
        std::printf("FAIL JSON parse: %s\n", errors.c_str());
        return {};
    }
    return v;
}

HttpRequestPtr makeIntrospectReq(const std::string& t_auth_header = "") {
    HttpRequestPtr req = HttpRequest::newHttpRequest();
    req->setMethod(Get);
    req->setPath("/api/v1/auth/introspect");
    if (!t_auth_header.empty()) {
        req->addHeader("Authorization", t_auth_header);
    }
    return req;
}

void assertNoSecrets(const Json::Value& t_json) {
    CHECK(!t_json.isMember("password"));
    CHECK(!t_json.isMember("token"));
    CHECK(!t_json.isMember("token_secret"));
    CHECK(!t_json.isMember("token_secret_hash"));
    CHECK(!t_json.isMember("secret"));
}

} // namespace

int main() {
    std::printf("[auth_introspect_test] Verifying GET /api/v1/auth/introspect contract...\n");

    AuthApiHandler handler;

    // 1. Missing Authorization header -> 401
    {
        HttpResponsePtr resp = sync_wait(handler.handleIntrospect(makeIntrospectReq()));
        CHECK(resp && resp->getStatusCode() == k401Unauthorized);
    }

    // 2. Non-Bearer / malformed token -> 401
    {
        HttpResponsePtr resp1 = sync_wait(handler.handleIntrospect(makeIntrospectReq("Basic abc")));
        CHECK(resp1 && resp1->getStatusCode() == k401Unauthorized);

        HttpResponsePtr resp2 = sync_wait(handler.handleIntrospect(makeIntrospectReq("Bearer not-a-uuid")));
        CHECK(resp2 && resp2->getStatusCode() == k401Unauthorized);
    }

    // 3. Valid user session -> 200 with minimal claims & live admin_level
    const std::string user_tok = "11111111-2222-3333-4444-555555555555";
    {
        SessionClaims claims;
        claims.user.id = 7;
        claims.user.email = "alice@acme.io";
        claims.user.organisation = "acme";
        claims.user.domain = "plant1";
        claims.user.is_platform_admin = false;
        claims.user.admin_level = 2;
        claims.actor_type = "user";
        claims.expires_at = "2099-12-31T23:59:59Z";
        claims.session_id = 42;

        AdminLevelCache::instance().setCachedLevel(7, "acme", std::nullopt, AdminLevel::ORG);
        SessionStore::instance().seedCacheForTest(user_tok, claims);

        HttpResponsePtr resp = sync_wait(handler.handleIntrospect(makeIntrospectReq("Bearer " + user_tok)));
        CHECK(resp && resp->getStatusCode() == k200OK);
        if (resp && resp->getStatusCode() == k200OK) {
            const Json::Value body = parseJson(resp->getBody());
            CHECK(body["id"].asInt() == 7);
            CHECK(body["email"].asString() == "alice@acme.io");
            CHECK(body["organisation"].asString() == "acme");
            CHECK(body["domain"].asString() == "plant1");
            CHECK(body["admin_level"].asInt() == 2);
            CHECK(body["is_platform_admin"].asBool() == false);
            CHECK(body["actor_type"].asString() == "user");
            CHECK(body["expires_at"].asString() == "2099-12-31T23:59:59Z");
            assertNoSecrets(body);
        }
    }

    // 4. Revoked / evicted token -> 401
    {
        SessionStore::instance().evictLocal(user_tok);
        HttpResponsePtr resp = sync_wait(handler.handleIntrospect(makeIntrospectReq("Bearer " + user_tok)));
        CHECK(resp && resp->getStatusCode() == k401Unauthorized);
    }

    // 5. Expired token in RAM cache -> 401
    {
        const std::string exp_tok = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
        SessionClaims claims;
        claims.user.id = 8;
        claims.user.email = "expired@acme.io";
        claims.user.organisation = "acme";
        claims.actor_type = "user";
        claims.expires_at = "2000-01-01T00:00:00Z";
        SessionStore::instance().seedCacheForTest(exp_tok, claims);

        HttpResponsePtr resp = sync_wait(handler.handleIntrospect(makeIntrospectReq("Bearer " + exp_tok)));
        CHECK(resp && resp->getStatusCode() == k401Unauthorized);
    }

    // 6. Automated service session -> 200 with actor_type="service" & admin_level=0
    {
        const std::string svc_tok = "99999999-8888-7777-6666-555555555555";
        SessionClaims claims;
        claims.user.automated_service_id = 19;
        claims.user.name = "plc-supervisor";
        claims.user.organisation = "acme";
        claims.user.domain = "plant1";
        claims.user.token = "public-service-uuid-should-not-leak";
        claims.actor_type = "automated_service";
        claims.expires_at = "2099-12-31T23:59:59Z";
        SessionStore::instance().seedCacheForTest(svc_tok, claims);

        HttpResponsePtr resp = sync_wait(handler.handleIntrospect(makeIntrospectReq("Bearer " + svc_tok)));
        CHECK(resp && resp->getStatusCode() == k200OK);
        if (resp && resp->getStatusCode() == k200OK) {
            const Json::Value body = parseJson(resp->getBody());
            CHECK(body["id"].asInt() == 19);
            CHECK(body["email"].asString() == "plc-supervisor");
            CHECK(body["organisation"].asString() == "acme");
            CHECK(body["domain"].asString() == "plant1");
            CHECK(body["admin_level"].asInt() == 0);
            CHECK(body["is_platform_admin"].asBool() == false);
            CHECK(body["actor_type"].asString() == "service");
            CHECK(body["expires_at"].asString() == "2099-12-31T23:59:59Z");
            assertNoSecrets(body);
        }
        SessionStore::instance().evictLocal(svc_tok);
    }

    if (g_failures > 0) {
        std::printf("[auth_introspect_test] %d failure(s)\n", g_failures);
    } else {
        std::printf("[auth_introspect_test] ALL CHECKS PASSED\n");
    }

    // NOTE: _Exit(), not return. Handlers touch drogon::app(), which
    // instantiates the framework singleton; its static teardown segfaults when
    // the event loop never ran (same as cross-org-auth-test.cpp).
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(g_failures == 0 ? 0 : 1);
}
