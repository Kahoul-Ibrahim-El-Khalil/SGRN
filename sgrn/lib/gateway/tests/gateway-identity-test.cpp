// gateway-identity-test.cpp — Phase 1 Unified Identity tests for Gateway.
//
// Exercises:
//   1. LocalIdentityProvider (default): standalone local mode unchanged.
//   2. DatastoreIdentityProvider against an embedded mock datastore:
//        - valid token resolution + positive TTL cache
//        - 401 rejection + negative cache
//        - immediate cache eviction
//        - unreachable fail-safe: cached TTL honored, then `deny` vs `fallback_local`
//   3. PolicyEngine AngelScript identity rules:
//        - declarative predicates (`allowOrg`, `allowDomain`, `minAdminLevel`, `allowActorType`, `allowUserId`)
//        - AngelScript expressions reading `user.id`, `user.organisation`, `user.domain`,
//          `user.admin_level`, `user.actor_type` (`authorize()` and `.when("fn")`)
//        - invalid/unavailable tokens never fall through to IP-only rules
//   4. HttpAdapter end-to-end with Bearer tokens:
//        - allowed user reads and writes `/data/...`, denied user gets 403, bad token gets 401
//        - write path logs resolved identity into GatewayDatabase without leaking tokens
//        - `POST /api/identity/webhook` verifies HMAC-SHA256 and evicts revoked tokens
//   5. WebSocketAdapter handshake + token eviction / revalidation.

#include <sgrn/common/IdentityPort.hpp>
#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/gateway/adapters/northbound/NorthboundServer.hpp>
#include <sgrn/gateway/adapters/websocket/WebSocketAdapter.hpp>
#include <sgrn/gateway/database/GatewayDatabase.hpp>
#include <sgrn/gateway/security/DatastoreIdentityProvider.hpp>
#include <sgrn/gateway/security/PolicyEngine.hpp>
#include <sgrn/gateway/security/SecurityManager.hpp>
#include <sgrn/gateway/twin/PlcMemory.hpp>
#include <sgrn/gateway/twin/PlcState.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>
#include <sgrn/scl/types/DbSchema.hpp>
#include <sgrn/utils/hashing.hpp>

#include <httplib.h>
#include <ixwebsocket/IXWebSocket.h>
#include <json/json.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{

namespace fs = std::filesystem;
using namespace sgrn::common;
using namespace sgrn::gateway;
using namespace sgrn::gateway::adapters;
using namespace sgrn::gateway::security;

int g_failures = 0;

#define CHECK(expr)                                                                                                                        \
    do {                                                                                                                                   \
        if (!(expr)) {                                                                                                                     \
            ++g_failures;                                                                                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);                                                                    \
        }                                                                                                                                  \
    } while (0)

Json::Value parseJson(const std::string& t_body) {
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

int pickLoopbackPort() {
    httplib::Server tmp;
    const int p = tmp.bind_to_any_port("127.0.0.1");
    tmp.stop();
    return p;
}

void testLocalIdentityAndIpRules() {
    std::printf("[1] Testing LocalIdentityProvider + unchanged IP rules...\n");
    LocalIdentityProvider local;
    CHECK(local.providerName() == "local");
    const IdentityLookup anon = local.resolve("any-token");
    CHECK(anon.status == IdentityStatus::Anonymous);
    CHECK(!anon.identity.has_value());

    SecurityManager sec;
    auto r = sec.loadPolicyScriptFromString(R"(
        void setup() {
            http().allowIp("127.0.0.1").allowDb(1).allow();
        }
    )");
    CHECK(!r.hasError());
    CHECK(sec.authorizeHttp("127.0.0.1", "", {}, 1));
    CHECK(!sec.authorizeHttp("10.0.0.99", "", {}, 1));
}

void testDatastoreIdentityProviderCachingAndFailSafe() {
    std::printf("[2] Testing DatastoreIdentityProvider caching, negative cache, eviction, and fail-safe...\n");
    httplib::Server ds;
    std::atomic<int> hits{0};
    std::atomic<bool> fail_503{false};

    ds.Get("/api/v1/auth/introspect", [&](const httplib::Request& req, httplib::Response& res) {
        hits.fetch_add(1, std::memory_order_relaxed);
        if (fail_503.load(std::memory_order_acquire)) {
            res.status = 503;
            res.set_content(R"({"error":"down"})", "application/json");
            return;
        }
        const std::string auth = req.get_header_value("Authorization");
        if (auth == "Bearer tok-alice") {
            res.status = 200;
            res.set_content(
                R"({"id":7,"email":"alice@acme","organisation":"acme","domain":"plant1","admin_level":2,"is_platform_admin":false,"actor_type":"user","expires_at":"2099-12-31T23:59:59Z"})",
                "application/json");
            return;
        }
        res.status = 401;
        res.set_content(R"({"error":"invalid"})", "application/json");
    });

    const int port = ds.bind_to_any_port("127.0.0.1");
    CHECK(port > 0);
    std::thread srv_thread([&]() { ds.listen_after_bind(); });
    while (!ds.is_running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    config::IdentityConfig cfg;
    cfg.provider = "datastore";
    cfg.datastore_url = "http://127.0.0.1:" + std::to_string(port);
    cfg.cache_ttl_s = 1;
    cfg.negative_cache_ttl_s = 1;
    cfg.unreachable_policy = "deny";

    DatastoreIdentityProvider provider(cfg);

    // Valid token -> resolved + cached
    const auto r1 = provider.resolve("tok-alice");
    CHECK(r1.status == IdentityStatus::Authenticated);
    CHECK(r1.identity.has_value());
    CHECK(r1.identity->id == 7);
    CHECK(r1.identity->organisation == "acme");
    CHECK(r1.identity->domain == "plant1");
    CHECK(r1.identity->admin_level == 2);
    CHECK(r1.identity->actor_type == "user");
    CHECK(hits.load() == 1);

    // Cached hit
    const auto r2 = provider.resolve("tok-alice");
    CHECK(r2.status == IdentityStatus::Authenticated);
    CHECK(hits.load() == 1);

    // Unreachable while cache still valid -> still Authenticated from TTL cache
    fail_503.store(true);
    const auto r_cached_outage = provider.resolve("tok-alice");
    CHECK(r_cached_outage.status == IdentityStatus::Authenticated);

    // After TTL expiry + unreachable -> deny (Unavailable)
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    const auto r_expired_deny = provider.resolve("tok-alice");
    CHECK(r_expired_deny.status == IdentityStatus::Unavailable);

    // fallback_local mode -> Anonymous after TTL expiry when unreachable
    config::IdentityConfig fb_cfg = cfg;
    fb_cfg.unreachable_policy = "fallback_local";
    DatastoreIdentityProvider fb_provider(fb_cfg);
    CHECK(fb_provider.resolve("tok-alice").status == IdentityStatus::Anonymous);

    // Restore upstream -> negative cache for bad token + eviction
    fail_503.store(false);
    const int hits_before_bad = hits.load();
    CHECK(provider.resolve("tok-bad").status == IdentityStatus::Invalid);
    CHECK(provider.resolve("tok-bad").status == IdentityStatus::Invalid);
    CHECK(hits.load() == hits_before_bad + 1); // negative cache hit

    CHECK(provider.resolve("tok-alice").status == IdentityStatus::Authenticated);
    provider.evict("tok-alice");
    CHECK(provider.resolve("tok-alice").status == IdentityStatus::Invalid);

    ds.stop();
    if (srv_thread.joinable()) {
        srv_thread.join();
    }
}

void testPolicyEngineAngelScriptIdentity() {
    std::printf("[3] Testing PolicyEngine AngelScript user.* rules...\n");
    PolicyEngine engine;
    auto loaded = engine.loadScriptFromString(R"(
        void setup() {
            http().allowFieldRead("Inlet/*").when("is_acme_reader").allow();
            http().allowField("Inlet/*").when("is_acme_admin").allow();
            ws().allowOrg("acme").allow();
        }

        bool is_acme_reader() {
            return user.authenticated && user.organisation == "acme" && user.domain == "plant1";
        }

        bool is_acme_admin() {
            return user.authenticated && user.organisation == "acme" && user.admin_level >= 2 && user.actor_type == "user";
        }
    )");
    CHECK(!loaded.hasError());

    ResolvedIdentity reader{.id = 11,
        .email = "op@acme",
        .organisation = "acme",
        .domain = "plant1",
        .admin_level = 0,
        .actor_type = "user",
        .authenticated = true};
    ResolvedIdentity admin{.id = 7,
        .email = "adm@acme",
        .organisation = "acme",
        .domain = "plant1",
        .admin_level = 2,
        .actor_type = "user",
        .authenticated = true};
    ResolvedIdentity outsider{.id = 99,
        .email = "x@other",
        .organisation = "other",
        .domain = "plant1",
        .admin_level = 3,
        .actor_type = "user",
        .authenticated = true};

    RequestContext ctx;
    ctx.protocol = Protocol::HTTP;
    ctx.client_ip = "127.0.0.1";
    ctx.db_number = 1;
    ctx.field_path = "Inlet/pressure";

    // Reader can read, cannot write
    ctx.identity = &reader;
    ctx.identity_status = IdentityStatus::Authenticated;
    ctx.is_write = false;
    CHECK(engine.authorize(ctx));
    ctx.is_write = true;
    CHECK(!engine.authorize(ctx));

    // Admin can write
    ctx.identity = &admin;
    CHECK(engine.authorize(ctx));

    // Other org denied
    ctx.identity = &outsider;
    ctx.is_write = false;
    CHECK(!engine.authorize(ctx));

    // Invalid status denied even if rule is permissive
    PolicyEngine open_engine;
    CHECK(!open_engine.loadScriptFromString("void setup() { http().allow(); }").hasError());
    ctx.identity = nullptr;
    ctx.identity_status = IdentityStatus::Invalid;
    CHECK(!open_engine.authorize(ctx));
    ctx.identity_status = IdentityStatus::Unavailable;
    CHECK(!open_engine.authorize(ctx));
}

void testHttpAndWebSocketIntegration() {
    std::printf("[4] Testing HttpAdapter + WebSocketAdapter + Webhook revocation + Write logging...\n");

    // Mock datastore introspect server
    httplib::Server ds;
    std::atomic<bool> alice_revoked{false};
    ds.Get("/api/v1/auth/introspect", [&](const httplib::Request& req, httplib::Response& res) {
        const std::string auth = req.get_header_value("Authorization");
        if (auth == "Bearer tok-alice" && !alice_revoked.load()) {
            res.status = 200;
            res.set_content(
                R"({"id":7,"email":"alice@acme","organisation":"acme","domain":"plant1","admin_level":2,"is_platform_admin":false,"actor_type":"user","expires_at":"2099-12-31T23:59:59Z"})",
                "application/json");
            return;
        }
        if (auth == "Bearer tok-bob") {
            res.status = 200;
            res.set_content(
                R"({"id":8,"email":"bob@other","organisation":"other","domain":"plant1","admin_level":0,"is_platform_admin":false,"actor_type":"user","expires_at":"2099-12-31T23:59:59Z"})",
                "application/json");
            return;
        }
        res.status = 401;
        res.set_content(R"({"error":"unauthorized"})", "application/json");
    });

    const int ds_port = ds.bind_to_any_port("127.0.0.1");
    CHECK(ds_port > 0);
    std::thread ds_thread([&]() { ds.listen_after_bind(); });
    while (!ds.is_running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    // Build minimal in-memory twin (DB1: pressure Real)
    sgrn::scl::PlcSchemaStore registry;
    sgrn::scl::DbSchema schema;
    schema.db_number = 1;
    schema.db_name = "Process";
    schema.size_bytes = 8;
    schema.endianness = s7codec::Endian::Big;
    {
        sgrn::scl::DbField f;
        f.name = "pressure";
        f.type = sgrn::scl::DataType::Real;
        f.offset = 0;
        f.endianness = s7codec::Endian::Big;
        f.init_value = "12.5";
        schema.fields.push_back(f);
    }
    CHECK(!registry.addDb(std::move(schema)).hasError());

    twin::PlcState state;
    twin::PlcMemory memory;
    memory.attachState(state);
    CHECK(!memory.loadRegistry(registry).hasError());

    const fs::path tmp_dir = fs::temp_directory_path() / "sgrn_gateway_identity_test";
    fs::remove_all(tmp_dir);
    fs::create_directories(tmp_dir);
    auto db = std::make_shared<database::GatewayDatabase>();
    CHECK(!db->initialize(tmp_dir.string()).hasError());

    const std::string webhook_secret = "test-webhook-secret";
    config::IdentityConfig id_cfg;
    id_cfg.provider = "datastore";
    id_cfg.datastore_url = "http://127.0.0.1:" + std::to_string(ds_port);
    id_cfg.cache_ttl_s = 60;
    id_cfg.negative_cache_ttl_s = 5;

    auto sec = std::make_shared<SecurityManager>();
    sec->setIdentityProvider(std::make_shared<DatastoreIdentityProvider>(id_cfg));
    CHECK(
        !sec->loadPolicyScriptFromString(R"(
        void setup() {
            http().allowOrg("acme").minAdminLevel(2).allowField("*").allow();
            ws().allowOrg("acme").allow();
        }
    )")
            .hasError());

    northbound::NorthboundServer nb;
    HttpAdapter http;
    http.configure(registry, memory, db, sec, nullptr);
    http.setWebhookSecret(webhook_secret);

    websocket::WebSocketAdapter ws;
    ws.configure(sec, &registry, [&]() { return memory.getDigitalTwinJsonString(); }, {}, {});
    http.setTokenRevokedCallback([&](const std::string& tok) { ws.evictToken(tok); });

    http.registerRoutes(nb.app());
    ws.registerRoutes(nb.app());

    const int gw_port = pickLoopbackPort();
    CHECK(gw_port > 0);
    CHECK(!nb.start("127.0.0.1", static_cast<uint16_t>(gw_port)).hasError());

    httplib::Client cli("127.0.0.1", gw_port);
    cli.set_connection_timeout(2);
    cli.set_read_timeout(2);

    // /api/identity/me for Alice
    {
        auto res = cli.Get("/api/identity/me", httplib::Headers{{"Authorization", "Bearer tok-alice"}});
        CHECK(res && res->status == 200);
        if (res && res->status == 200) {
            const Json::Value me = parseJson(res->body);
            CHECK(me["provider"].asString() == "datastore");
            CHECK(me["authenticated"].asBool() == true);
            CHECK(me["id"].asInt() == 7);
            CHECK(me["organisation"].asString() == "acme");
        }
    }

    // Alice reads & writes /data/Process/pressure
    {
        auto r_get = cli.Get("/data/Process/pressure", httplib::Headers{{"Authorization", "Bearer tok-alice"}});
        CHECK(r_get && r_get->status == 200);

        auto r_post =
            cli.Post("/data/Process/pressure", httplib::Headers{{"Authorization", "Bearer tok-alice"}}, "42.25", "application/json");
        CHECK(r_post && r_post->status == 200);
    }

    // Verify write log recorded actor=user:7(alice@acme,...) and never logged tok-alice
    {
        auto hist = db->exportHistoricalDataToJson();
        CHECK(!hist.hasError());
        CHECK(hist.value().find("actor=user:7(alice@acme,org=acme,admin=2)") != std::string::npos);
        CHECK(hist.value().find("tok-alice") == std::string::npos);
    }

    // Bob (other org) gets 403; bad token gets 401; missing token gets 403
    {
        auto r_bob = cli.Get("/data/Process/pressure", httplib::Headers{{"Authorization", "Bearer tok-bob"}});
        CHECK(r_bob && r_bob->status == 403);

        auto r_bad = cli.Get("/data/Process/pressure", httplib::Headers{{"Authorization", "Bearer bad-token"}});
        CHECK(r_bad && r_bad->status == 401);

        auto r_anon = cli.Get("/data/Process/pressure");
        CHECK(r_anon && r_anon->status == 403);
    }

    // WebSocket handshake: invalid token rejected, valid token connected
    {
        ix::WebSocket ws_bad;
        ws_bad.setUrl("ws://127.0.0.1:" + std::to_string(gw_port) + "/ws");
        ws_bad.setExtraHeaders({{"Authorization", "Bearer bad-token"}});
        std::atomic<bool> bad_err{false};
        std::atomic<bool> bad_open{false};
        ws_bad.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg) {
            if (msg->type == ix::WebSocketMessageType::Open)
                bad_open.store(true);
            else if (msg->type == ix::WebSocketMessageType::Error)
                bad_err.store(true);
        });
        ws_bad.start();
        for (int i = 0; i < 40 && !bad_err.load() && !bad_open.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        CHECK(!bad_open.load());
        ws_bad.stop();

        ix::WebSocket ws_ok;
        ws_ok.setUrl("ws://127.0.0.1:" + std::to_string(gw_port) + "/ws");
        ws_ok.setExtraHeaders({{"Authorization", "Bearer tok-alice"}});
        std::atomic<bool> ok_open{false};
        std::atomic<bool> ok_closed{false};
        ws_ok.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg) {
            if (msg->type == ix::WebSocketMessageType::Open)
                ok_open.store(true);
            else if (msg->type == ix::WebSocketMessageType::Close)
                ok_closed.store(true);
        });
        ws_ok.start();
        for (int i = 0; i < 40 && !ok_open.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        CHECK(ok_open.load());

        // Webhook with bad signature -> 401
        const std::string hook_body = R"({"event":"user.signout","timestamp":"2026-12-15T12:00:00Z","data":{"token":"tok-alice"}})";
        auto bad_hook =
            cli.Post("/api/identity/webhook", httplib::Headers{{"X-SGRN-Signature", "deadbeef"}}, hook_body, "application/json");
        CHECK(bad_hook && bad_hook->status == 401);

        // Webhook with valid HMAC-SHA256 -> 200, evicts cached token + closes WS
        alice_revoked.store(true);
        const auto sig = sgrn::utils::computeHmacSha256(webhook_secret, hook_body, sgrn::utils::HashEncoding::hex);
        CHECK(sig.hasValue());
        auto good_hook =
            cli.Post("/api/identity/webhook", httplib::Headers{{"X-SGRN-Signature", sig.value()}}, hook_body, "application/json");
        CHECK(good_hook && good_hook->status == 200);

        for (int i = 0; i < 40 && !ok_closed.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        CHECK(ok_closed.load());
        ws_ok.stop();

        // Next HTTP request with Alice's evicted token is immediately denied (401)
        auto after_evict = cli.Get("/data/Process/pressure", httplib::Headers{{"Authorization", "Bearer tok-alice"}});
        CHECK(after_evict && after_evict->status == 401);
    }

    ws.stop();
    nb.stop();
    ds.stop();
    if (ds_thread.joinable()) {
        ds_thread.join();
    }
    fs::remove_all(tmp_dir);
}

} // namespace

int main() {
    testLocalIdentityAndIpRules();
    testDatastoreIdentityProviderCachingAndFailSafe();
    testPolicyEngineAngelScriptIdentity();
    testHttpAndWebSocketIntegration();

    if (g_failures > 0) {
        std::printf("[gateway_identity_test] %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("[gateway_identity_test] ALL CHECKS PASSED\n");
    return 0;
}
