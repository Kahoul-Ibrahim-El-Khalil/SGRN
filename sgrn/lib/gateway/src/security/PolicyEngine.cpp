#include <sgrn/gateway/security/PolicyEngine.hpp>

#include <fmt/core.h>
#include <sgrn/utils/strings.hpp>
#include <cstddef>
#include <fstream>
#include <mutex>
#include <scriptarray/scriptarray.h>
#include <scriptbuilder/scriptbuilder.h>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include <sgrn/utils/network.hpp>
#include <algorithm>
#ifndef _WIN32
#include <arpa/inet.h>
#endif

namespace sgrn::gateway::security
{

namespace
{
struct ScriptUserView {
    int32_t id{0};
    std::string organisation;
    std::string domain;
    int32_t admin_level{0};
    std::string actor_type;
    std::string email;
    bool authenticated{false};
    bool is_platform_admin{false};
};

struct ScriptRequestView {
    std::string protocol;
    std::string client_ip;
    int32_t db_number{-1};
    std::string field_path;
    bool is_write{false};
    std::string origin;
};

const char* protocolName(Protocol t_p) {
    switch (t_p) {
        case Protocol::S7:
            return "S7";
        case Protocol::HTTP:
            return "HTTP";
        case Protocol::WebSocket:
            return "WebSocket";
        case Protocol::Modbus:
            return "Modbus";
        case Protocol::OpcUA:
            return "OPC-UA";
        case Protocol::EthernetIP:
            return "EtherNet/IP";
    }
    return "Unknown";
}

void populateScriptViews(const RequestContext& t_ctx, ScriptUserView& t_user, ScriptRequestView& t_req) {
    if (t_ctx.identity && t_ctx.identity->authenticated) {
        t_user.id = t_ctx.identity->id;
        t_user.organisation = t_ctx.identity->organisation;
        t_user.domain = t_ctx.identity->domain;
        t_user.admin_level = t_ctx.identity->admin_level;
        t_user.actor_type = t_ctx.identity->actor_type;
        t_user.email = t_ctx.identity->email;
        t_user.authenticated = true;
        t_user.is_platform_admin = t_ctx.identity->is_platform_admin;
    } else {
        t_user.id = 0;
        t_user.organisation.clear();
        t_user.domain.clear();
        t_user.admin_level = 0;
        t_user.actor_type.clear();
        t_user.email.clear();
        t_user.authenticated = false;
        t_user.is_platform_admin = false;
    }

    t_req.protocol = protocolName(t_ctx.protocol);
    t_req.client_ip.assign(t_ctx.client_ip);
    t_req.db_number = t_ctx.db_number.has_value() ? static_cast<int32_t>(*t_ctx.db_number) : -1;
    t_req.field_path.assign(t_ctx.field_path);
    t_req.is_write = t_ctx.is_write;
    t_req.origin.assign(t_ctx.http_origin);
}

void registerIdentityTypes(asIScriptEngine* tp_engine, ScriptUserView* tp_user, ScriptRequestView* tp_req) {
    tp_engine->RegisterObjectType("UserContext", 0, asOBJ_REF | asOBJ_NOCOUNT);
    tp_engine->RegisterObjectProperty("UserContext", "const int id", offsetof(ScriptUserView, id));
    tp_engine->RegisterObjectProperty("UserContext", "const string organisation", offsetof(ScriptUserView, organisation));
    tp_engine->RegisterObjectProperty("UserContext", "const string domain", offsetof(ScriptUserView, domain));
    tp_engine->RegisterObjectProperty("UserContext", "const int admin_level", offsetof(ScriptUserView, admin_level));
    tp_engine->RegisterObjectProperty("UserContext", "const string actor_type", offsetof(ScriptUserView, actor_type));
    tp_engine->RegisterObjectProperty("UserContext", "const string email", offsetof(ScriptUserView, email));
    tp_engine->RegisterObjectProperty("UserContext", "const bool authenticated", offsetof(ScriptUserView, authenticated));
    tp_engine->RegisterObjectProperty("UserContext", "const bool is_platform_admin", offsetof(ScriptUserView, is_platform_admin));

    tp_engine->RegisterObjectType("PolicyRequest", 0, asOBJ_REF | asOBJ_NOCOUNT);
    tp_engine->RegisterObjectProperty("PolicyRequest", "const string protocol", offsetof(ScriptRequestView, protocol));
    tp_engine->RegisterObjectProperty("PolicyRequest", "const string client_ip", offsetof(ScriptRequestView, client_ip));
    tp_engine->RegisterObjectProperty("PolicyRequest", "const int db_number", offsetof(ScriptRequestView, db_number));
    tp_engine->RegisterObjectProperty("PolicyRequest", "const string field_path", offsetof(ScriptRequestView, field_path));
    tp_engine->RegisterObjectProperty("PolicyRequest", "const bool is_write", offsetof(ScriptRequestView, is_write));
    tp_engine->RegisterObjectProperty("PolicyRequest", "const string origin", offsetof(ScriptRequestView, origin));

    if (tp_user) {
        tp_engine->RegisterGlobalProperty("const UserContext user", tp_user);
    }
    if (tp_req) {
        tp_engine->RegisterGlobalProperty("const PolicyRequest req", tp_req);
    }
}
} // namespace

struct PolicyEngine::CompiledPolicy {
    RuleTable table;
    std::unique_ptr<sgrn::scripting::ScriptHost> host;
    asIScriptFunction* authorize_fn{nullptr};
    int authorize_arity{0};
    std::unordered_map<std::string, asIScriptFunction*> predicates;
    mutable ScriptUserView user_view;
    mutable ScriptRequestView req_view;
    mutable std::mutex eval_mu;

    bool callBoolFn(asIScriptFunction* tp_fn, int t_arity, const RequestContext& t_ctx) const {
        if (!host || !host->getEngine() || !tp_fn) {
            return false;
        }
        std::lock_guard<std::mutex> lk(eval_mu);
        populateScriptViews(t_ctx, user_view, req_view);
        asIScriptContext* p_ctx = host->getEngine()->CreateContext();
        if (!p_ctx) {
            return false;
        }
        p_ctx->Prepare(tp_fn);
        if (t_arity >= 1) {
            p_ctx->SetArgObject(0, &user_view);
        }
        if (t_arity >= 2) {
            p_ctx->SetArgObject(1, &req_view);
        }
        const int rc = p_ctx->Execute();
        const bool ok = (rc == asEXECUTION_FINISHED) && (p_ctx->GetReturnByte() != 0);
        if (rc == asEXECUTION_EXCEPTION) {
            fmt::print(stderr, "[policy] Exception in AS policy rule: {}\n", p_ctx->GetExceptionString());
        }
        p_ctx->Release();
        return ok;
    }
};

// ── RuleTable ────────────────────────────────────────────────────────────────

void RuleTable::addRule(Rule t_r) {
    // Compute specificity score: higher = evaluated first
    int spec = 0;
    for (auto& t_c : t_r.allow_cidrs) {
        uint32_t m = t_c.mask;
        while (m) {
            spec += (m & 1);
            m >>= 1;
        } // popcount
    }
    if (!t_r.any_db)
        spec += 10;
    if (!t_r.allow_origins.empty())
        spec += 5;
    spec += static_cast<int>(t_r.require_headers.size()) * 3;
    if (!t_r.allow_session_names.empty())
        spec += 4;
    spec += static_cast<int>(t_r.field_rules.size()) * 20; // field rules are very specific
    if (t_r.require_auth)
        spec += 2;
    if (t_r.require_user_id.has_value())
        spec += 15;
    if (!t_r.allow_organisations.empty())
        spec += 8;
    if (!t_r.allow_domains.empty())
        spec += 8;
    if (t_r.min_admin_level.has_value())
        spec += 6;
    if (!t_r.allow_actor_types.empty())
        spec += 5;
    if (!t_r.as_predicate.empty())
        spec += 12;
    t_r.specificity = spec;

    // Insert in descending specificity order (stable: same-spec keeps insertion order)
    auto& bucket = rules_by_protocol_[static_cast<size_t>(t_r.protocol)];
    auto it = std::lower_bound(
        bucket.begin(), bucket.end(), t_r, [](const Rule& t_a, const Rule& t_b) { return t_a.specificity > t_b.specificity; });
    bucket.insert(it, std::move(t_r));
}

void RuleTable::clear() {
    for (auto& bucket : rules_by_protocol_) {
        bucket.clear();
    }
}

bool RuleTable::authorize(const RequestContext& t_ctx, const PredicateEvalFn& t_eval) const {
    if (t_ctx.identity_status == sgrn::common::IdentityStatus::Invalid ||
        t_ctx.identity_status == sgrn::common::IdentityStatus::Unavailable) {
        return false;
    }

    const auto& bucket = rules_by_protocol_[static_cast<size_t>(t_ctx.protocol)];
    if (bucket.empty())
        return !configured_protocols_.count(t_ctx.protocol);

    // Parsed lazily: many deployments have no CIDR-restricted rules, and the
    // parse is pure overhead for them.
    std::optional<sgrn::utils::network::NetworkResult<uint32_t>> client_ipv4;
    const bool has_identity = (t_ctx.identity != nullptr && t_ctx.identity->authenticated);

    for (const auto& rule : bucket) {
        // IP/CIDR
        if (!rule.allow_cidrs.empty()) {
            if (!client_ipv4)
                client_ipv4.emplace(parseIpv4Strict(t_ctx.client_ip));
            if (client_ipv4->hasError())
                continue;
            const bool ok = std::any_of(
                rule.allow_cidrs.begin(), rule.allow_cidrs.end(), [&](const auto& t_c) { return t_c.match(client_ipv4->value()); });
            if (!ok)
                continue;
        }

        // DB (S7/Modbus/EIP/HTTP)
        if (!rule.any_db) {
            if (!t_ctx.db_number.has_value())
                continue;
            if (std::find(rule.allow_db_numbers.begin(), rule.allow_db_numbers.end(), *t_ctx.db_number) == rule.allow_db_numbers.end())
                continue;
        }

        // Origin (HTTP/WS)
        if (!rule.allow_origins.empty() &&
            std::find(rule.allow_origins.begin(), rule.allow_origins.end(), t_ctx.http_origin) == rule.allow_origins.end())
            continue;

        // Required headers — AND semantics
        if (!rule.require_headers.empty()) {
            const bool ok = std::all_of(rule.require_headers.begin(), rule.require_headers.end(), [&](const std::string& t_hdr) {
                return std::find(t_ctx.present_headers.begin(), t_ctx.present_headers.end(), t_hdr) != t_ctx.present_headers.end();
            });
            if (!ok)
                continue;
        }

        // OPC-UA session name
        if (!rule.allow_session_names.empty() && std::find(rule.allow_session_names.begin(), rule.allow_session_names.end(),
                                                     t_ctx.opc_session_name) == rule.allow_session_names.end())
            continue;

        // Identity predicates (Phase 1 Unified Identity)
        if (rule.require_auth && !has_identity)
            continue;
        if (rule.require_user_id.has_value() && (!has_identity || t_ctx.identity->id != *rule.require_user_id))
            continue;
        if (!rule.allow_organisations.empty() &&
            (!has_identity || std::find(rule.allow_organisations.begin(), rule.allow_organisations.end(), t_ctx.identity->organisation) ==
                                  rule.allow_organisations.end()))
            continue;
        if (!rule.allow_domains.empty() && (!has_identity || std::find(rule.allow_domains.begin(), rule.allow_domains.end(),
                                                                 t_ctx.identity->domain) == rule.allow_domains.end()))
            continue;
        if (rule.min_admin_level.has_value() && (!has_identity || t_ctx.identity->admin_level < *rule.min_admin_level))
            continue;
        if (!rule.allow_actor_types.empty() && (!has_identity || std::find(rule.allow_actor_types.begin(), rule.allow_actor_types.end(),
                                                                     t_ctx.identity->actor_type) == rule.allow_actor_types.end()))
            continue;

        // Field rules (Part 2)
        if (!rule.field_rules.empty()) {
            if (t_ctx.field_path.empty()) {
                // Request is whole-DB, but rule specifies field-level restrictions -> deny
                continue;
            }
            const bool field_ok = std::any_of(rule.field_rules.begin(), rule.field_rules.end(), [&](const Rule::FieldRule& t_fr) {
                return sgrn::utils::strings::fieldPathMatches(t_fr.field_pattern, t_ctx.field_path) &&
                       (t_ctx.is_write ? t_fr.allow_write : t_fr.allow_read);
            });
            if (!field_ok)
                continue; // no matching field rule found or operation not allowed
        }

        // Optional per-request AngelScript predicate (.when("fn"))
        if (!rule.as_predicate.empty()) {
            if (!t_eval || !t_eval(rule.as_predicate, t_ctx))
                continue;
        }

        return rule.allow; // first match wins
    }

    // Configured protocols that did not match any rule return false (deny-by-default)
    return !configured_protocols_.count(t_ctx.protocol);
}

// ── PolicyBuilder ─────────────────────────────────────────────────────────────

PolicyBuilder* PolicyBuilder::allowIp(const std::string& t_ip) {
    auto m = parseIp(t_ip);
    if (m)
        pending_.allow_cidrs.push_back(*m);
    else
        fmt::print(stderr, "[policy] Invalid IP '{}' — skipped\n", t_ip);
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowCidr(const std::string& t_cidr) {
    auto m = parseCidr(t_cidr);
    if (m)
        pending_.allow_cidrs.push_back(*m);
    else
        fmt::print(stderr, "[policy] Invalid CIDR '{}' — skipped\n", t_cidr);
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowDb(int t_db_number) {
    pending_.allow_db_numbers.push_back(static_cast<uint16_t>(t_db_number));
    pending_.any_db = false;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowDbArray(CScriptArray* tp_dbs) {
    if (tp_dbs) {
        for (asUINT i = 0; i < tp_dbs->GetSize(); i++) {
            int t_db_number = *static_cast<int*>(tp_dbs->At(i));
            pending_.allow_db_numbers.push_back(static_cast<uint16_t>(t_db_number));
        }
        pending_.any_db = false;
        tp_dbs->Release();
    }
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowOrigin(const std::string& t_origin) {
    pending_.allow_origins.push_back(t_origin);
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::requireHeader(const std::string& t_header_name) {
    pending_.require_headers.push_back(t_header_name);
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowSession(const std::string& t_session_name) {
    pending_.allow_session_names.push_back(t_session_name);
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowField(const std::string& t_pattern) {
    pending_.field_rules.push_back({t_pattern, true, true});
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowFieldArray(CScriptArray* tp_patterns) {
    if (tp_patterns) {
        for (asUINT i = 0; i < tp_patterns->GetSize(); i++) {
            std::string* p_p = static_cast<std::string*>(tp_patterns->At(i));
            pending_.field_rules.push_back({*p_p, true, true});
        }
        tp_patterns->Release();
    }
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowFieldRead(const std::string& t_pattern) {
    pending_.field_rules.push_back({t_pattern, true, false});
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowFieldReadArray(CScriptArray* tp_patterns) {
    if (tp_patterns) {
        for (asUINT i = 0; i < tp_patterns->GetSize(); i++) {
            std::string* p_p = static_cast<std::string*>(tp_patterns->At(i));
            pending_.field_rules.push_back({*p_p, true, false});
        }
        tp_patterns->Release();
    }
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::denyFieldWrite(const std::string& t_pattern) {
    pending_.field_rules.push_back({t_pattern, true, false});
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::denyFieldWriteArray(CScriptArray* tp_patterns) {
    if (tp_patterns) {
        for (asUINT i = 0; i < tp_patterns->GetSize(); i++) {
            std::string* p_p = static_cast<std::string*>(tp_patterns->At(i));
            pending_.field_rules.push_back({*p_p, true, false});
        }
        tp_patterns->Release();
    }
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::requireAuth() {
    pending_.require_auth = true;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowUserId(int t_user_id) {
    pending_.require_user_id = static_cast<int32_t>(t_user_id);
    pending_.require_auth = true;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowOrg(const std::string& t_org) {
    pending_.allow_organisations.push_back(t_org);
    pending_.require_auth = true;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowDomain(const std::string& t_domain) {
    pending_.allow_domains.push_back(t_domain);
    pending_.require_auth = true;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::minAdminLevel(int t_level) {
    pending_.min_admin_level = static_cast<int32_t>(t_level);
    pending_.require_auth = true;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::allowActorType(const std::string& t_actor_type) {
    pending_.allow_actor_types.push_back(t_actor_type);
    pending_.require_auth = true;
    addRef();
    return this;
}

PolicyBuilder* PolicyBuilder::when(const std::string& t_fn_name) {
    pending_.as_predicate = t_fn_name;
    addRef();
    return this;
}

void PolicyBuilder::commit(bool t_allow_action) {
    pending_.allow = t_allow_action;
    table_->addRule(pending_);
    pending_ = Rule{};             // reset for potential re-use
    pending_.protocol = protocol_; // preserve protocol for chaining
}

// ── AS factory helpers ────────────────────────────────────────────────────────
// File-scope staging pointer — set/cleared by PolicyEngine::loadScript().
// This is safe because loadScript() always runs single-threaded at boot/reload.

static RuleTable* p_g_staging_table = nullptr;

static PolicyBuilder* factory_make(Protocol t_proto) {
    if (p_g_staging_table)
        p_g_staging_table->markProtocolConfigured(t_proto);
    auto* p_b = new PolicyBuilder(p_g_staging_table, t_proto);
    return p_b;
}

static PolicyBuilder* factory_s7() {
    return factory_make(Protocol::S7);
}
static PolicyBuilder* factory_http() {
    return factory_make(Protocol::HTTP);
}
static PolicyBuilder* factory_ws() {
    return factory_make(Protocol::WebSocket);
}
static PolicyBuilder* factory_modbus() {
    return factory_make(Protocol::Modbus);
}
static PolicyBuilder* factory_opcua() {
    return factory_make(Protocol::OpcUA);
}
static PolicyBuilder* factory_eip() {
    return factory_make(Protocol::EthernetIP);
}

// ── allow() / deny() thunk wrappers ─────────────────────────────────────────
// AS can't distinguish overloads by argument value; we expose two named methods.
static void pb_allow(PolicyBuilder* tp_pb) {
    tp_pb->commit(true);
}
static void pb_deny(PolicyBuilder* tp_pb) {
    tp_pb->commit(false);
}

// ── Binding registration ──────────────────────────────────────────────────────

void registerPolicyBindings(sgrn::scripting::ScriptHost& t_host, RuleTable* tp_staging_table) {
    p_g_staging_table = tp_staging_table;
    asIScriptEngine* p_engine = t_host.getEngine();

    p_engine->RegisterObjectType("PolicyBuilder", 0, asOBJ_REF);
    p_engine->RegisterObjectBehaviour("PolicyBuilder", asBEHAVE_ADDREF, "void f()", asMETHOD(PolicyBuilder, addRef), asCALL_THISCALL);
    p_engine->RegisterObjectBehaviour("PolicyBuilder", asBEHAVE_RELEASE, "void f()", asMETHOD(PolicyBuilder, release), asCALL_THISCALL);

    // Fluent builder methods — return PolicyBuilder@ for chaining
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowIp(const string &in)", asMETHOD(PolicyBuilder, allowIp), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowCidr(const string &in)", asMETHOD(PolicyBuilder, allowCidr), asCALL_THISCALL);
    p_engine->RegisterObjectMethod("PolicyBuilder", "PolicyBuilder@ allowDb(int)", asMETHOD(PolicyBuilder, allowDb), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowDb(array<int>@)", asMETHOD(PolicyBuilder, allowDbArray), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowOrigin(const string &in)", asMETHOD(PolicyBuilder, allowOrigin), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ requireHeader(const string &in)", asMETHOD(PolicyBuilder, requireHeader), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowSession(const string &in)", asMETHOD(PolicyBuilder, allowSession), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowField(const string &in)", asMETHOD(PolicyBuilder, allowField), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowField(array<string>@)", asMETHOD(PolicyBuilder, allowFieldArray), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowFieldRead(const string &in)", asMETHOD(PolicyBuilder, allowFieldRead), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowFieldRead(array<string>@)", asMETHOD(PolicyBuilder, allowFieldReadArray), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ denyFieldWrite(const string &in)", asMETHOD(PolicyBuilder, denyFieldWrite), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ denyFieldWrite(array<string>@)", asMETHOD(PolicyBuilder, denyFieldWriteArray), asCALL_THISCALL);
    p_engine->RegisterObjectMethod("PolicyBuilder", "PolicyBuilder@ requireAuth()", asMETHOD(PolicyBuilder, requireAuth), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowUserId(int)", asMETHOD(PolicyBuilder, allowUserId), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowOrg(const string &in)", asMETHOD(PolicyBuilder, allowOrg), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowOrganisation(const string &in)", asMETHOD(PolicyBuilder, allowOrg), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowDomain(const string &in)", asMETHOD(PolicyBuilder, allowDomain), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ minAdminLevel(int)", asMETHOD(PolicyBuilder, minAdminLevel), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ allowActorType(const string &in)", asMETHOD(PolicyBuilder, allowActorType), asCALL_THISCALL);
    p_engine->RegisterObjectMethod(
        "PolicyBuilder", "PolicyBuilder@ when(const string &in)", asMETHOD(PolicyBuilder, when), asCALL_THISCALL);
    p_engine->RegisterObjectMethod("PolicyBuilder", "void allow()", asFUNCTION(pb_allow), asCALL_CDECL_OBJFIRST);
    p_engine->RegisterObjectMethod("PolicyBuilder", "void deny()", asFUNCTION(pb_deny), asCALL_CDECL_OBJFIRST);

    // Protocol factory globals
    p_engine->RegisterGlobalFunction("PolicyBuilder@ s7()", asFUNCTION(factory_s7), asCALL_CDECL);
    p_engine->RegisterGlobalFunction("PolicyBuilder@ http()", asFUNCTION(factory_http), asCALL_CDECL);
    p_engine->RegisterGlobalFunction("PolicyBuilder@ ws()", asFUNCTION(factory_ws), asCALL_CDECL);
    p_engine->RegisterGlobalFunction("PolicyBuilder@ modbus()", asFUNCTION(factory_modbus), asCALL_CDECL);
    p_engine->RegisterGlobalFunction("PolicyBuilder@ opcua()", asFUNCTION(factory_opcua), asCALL_CDECL);
    p_engine->RegisterGlobalFunction("PolicyBuilder@ eip()", asFUNCTION(factory_eip), asCALL_CDECL);
}

// ── PolicyEngine ──────────────────────────────────────────────────────────────

PolicyEngine::PolicyEngine()
    : active_policy_(std::make_shared<CompiledPolicy>()) {
}

sgrn::Result<void> PolicyEngine::loadScript(const std::string& t_path) {
    std::ifstream ifs(t_path);
    RETURN_ERROR_IF(!ifs.is_open(), fmt::format("Cannot open policy script '{}'", t_path));
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return loadScriptFromString(content, t_path);
}

sgrn::Result<void> PolicyEngine::loadScriptFromString(const std::string& t_code, const std::string& t_section) {
    // Staging: compile + execute script into a fresh CompiledPolicy.
    // On any failure, active_policy_ stays unchanged (hot-reload safety).
    auto staging = std::make_shared<CompiledPolicy>();
    staging->host = std::make_unique<sgrn::scripting::ScriptHost>();
    asIScriptEngine* p_engine = staging->host->getEngine();
    RETURN_ERROR_IF(!p_engine, "Failed to initialize AngelScript engine");

    registerIdentityTypes(p_engine, &staging->user_view, &staging->req_view);
    registerPolicyBindings(*staging->host, &staging->table);

    CScriptBuilder builder;
    RETURN_ERROR_IF(builder.StartNewModule(p_engine, "main") < 0, "Failed to create AngelScript module for policy");
    RETURN_ERROR_IF(builder.AddSectionFromMemory(t_section.c_str(), t_code.c_str()) < 0, "Failed to add policy script section");
    RETURN_ERROR_IF(builder.BuildModule() < 0, fmt::format("Policy script compilation failed for '{}'", t_section));

    asIScriptModule* p_mod = p_engine->GetModule("main");
    RETURN_ERROR_IF(!p_mod, "No compiled module");

    // Check optional per-request authorize(...) callback signatures.
    if (asIScriptFunction* fn = p_mod->GetFunctionByDecl("bool authorize(const UserContext &in, const PolicyRequest &in)")) {
        staging->authorize_fn = fn;
        staging->authorize_arity = 2;
    } else if (asIScriptFunction* fn1 = p_mod->GetFunctionByDecl("bool authorize(const UserContext &in)")) {
        staging->authorize_fn = fn1;
        staging->authorize_arity = 1;
    } else if (asIScriptFunction* fn0 = p_mod->GetFunctionByDecl("bool authorize()")) {
        staging->authorize_fn = fn0;
        staging->authorize_arity = 0;
    }

    // Script must export void setup() (or void main()), or bool authorize(...)
    asIScriptFunction* p_fn = p_mod->GetFunctionByDecl("void setup()");
    if (!p_fn)
        p_fn = p_mod->GetFunctionByDecl("void main()");
    RETURN_ERROR_IF(!p_fn && !staging->authorize_fn, "security.as must define 'void setup()' (or 'void main()' or 'bool authorize(...)')");

    if (p_fn) {
        asIScriptContext* p_ctx = p_engine->CreateContext();
        p_ctx->Prepare(p_fn);
        const int rc = p_ctx->Execute();
        if (rc == asEXECUTION_EXCEPTION) {
            std::string err = fmt::format("[policy] Exception in setup(): {}", p_ctx->GetExceptionString());
            p_ctx->Release();
            p_g_staging_table = nullptr;
            return ::sgrn::Error(err);
        }
        p_ctx->Release();
    }
    p_g_staging_table = nullptr;

    // Resolve any `.when("fn")` AngelScript predicates referenced by rules.
    const asUINT fn_count = p_mod->GetFunctionCount();
    for (asUINT i = 0; i < fn_count; ++i) {
        asIScriptFunction* fn = p_mod->GetFunctionByIndex(i);
        if (!fn)
            continue;
        if (fn->GetParamCount() == 0 && fn->GetReturnTypeId() == asTYPEID_BOOL) {
            staging->predicates[fn->GetName()] = fn;
        }
    }

    // Atomic swap — readers see either old or new policy, never a partial state
    active_policy_.store(std::static_pointer_cast<const CompiledPolicy>(staging));

    fmt::print(
        "[policy] Loaded {} rules from '{}'{}\n", staging->table.size(), t_section, staging->authorize_fn ? " (+ authorize hook)" : "");
    return {};
}

bool PolicyEngine::authorize(const RequestContext& t_ctx) const {
    if (t_ctx.identity_status == sgrn::common::IdentityStatus::Invalid ||
        t_ctx.identity_status == sgrn::common::IdentityStatus::Unavailable) {
        return false;
    }

    std::shared_ptr<const CompiledPolicy> policy = active_policy_.load();
    if (!policy) {
        return false;
    }

    if (policy->authorize_fn && policy->table.size() == 0) {
        return policy->callBoolFn(policy->authorize_fn, policy->authorize_arity, t_ctx);
    }

    RuleTable::PredicateEvalFn eval_fn;
    if (!policy->predicates.empty()) {
        eval_fn = [&policy](const std::string& t_fn_name, const RequestContext& t_rctx) -> bool {
            const auto it = policy->predicates.find(t_fn_name);
            if (it == policy->predicates.end()) {
                return false;
            }
            return policy->callBoolFn(it->second, 0, t_rctx);
        };
    }

    const bool table_ok = policy->table.authorize(t_ctx, eval_fn);
    if (!table_ok) {
        return false;
    }
    if (policy->authorize_fn) {
        return policy->callBoolFn(policy->authorize_fn, policy->authorize_arity, t_ctx);
    }
    return true;
}

std::size_t PolicyEngine::ruleCount() const {
    std::shared_ptr<const CompiledPolicy> policy = active_policy_.load();
    return policy ? policy->table.size() : 0;
}

std::string PolicyEngine::policyToJson() const {
    std::shared_ptr<const CompiledPolicy> policy = active_policy_.load();
    if (!policy)
        return "{\"rules\":[]}";
    return policy->table.toJson();
}

// Helper: convert a CidrMatcher back to "x.x.x.x/n" string.
static std::string cidrToString(const CidrMatcher& t_c) {
    // Count prefix length from mask
    int bits = 0;
    uint32_t m = t_c.mask;
    while (m) {
        bits += (m & 1);
        m >>= 1;
    }
    struct in_addr t_a{};
    t_a.s_addr = htonl(t_c.network);
    char buf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &t_a, buf, sizeof(buf));
    if (bits == 32)
        return buf; // bare IP
    return fmt::format("{}/{}", buf, bits);
}

std::string RuleTable::toJson() const {
    std::string out;
    out.reserve(512);
    out += "{\"rules\":[";
    bool first_rule = true;

    for (const auto& bucket : rules_by_protocol_) {
        for (const auto& t_r : bucket) {
            if (!first_rule)
                out += ',';
            first_rule = false;
            out += '{';
            out += fmt::format("\"protocol\":\"{}\",", protocolName(t_r.protocol));
            out += fmt::format("\"action\":\"{}\",", t_r.allow ? "ALLOW" : "DENY");
            out += fmt::format("\"specificity\":{},", t_r.specificity);

            // CIDRs
            out += "\"cidrs\":[";
            bool first = true;
            for (const auto& t_c : t_r.allow_cidrs) {
                if (!first)
                    out += ',';
                first = false;
                out += '"';
                out += cidrToString(t_c);
                out += '"';
            }
            out += "],";

            // DBs
            out += "\"dbs\":[";
            first = true;
            for (auto db : t_r.allow_db_numbers) {
                if (!first)
                    out += ',';
                first = false;
                out += std::to_string(db);
            }
            out += "],";

            out += fmt::format("\"any_db\":{},", t_r.any_db ? "true" : "false");

            // Origins
            out += "\"origins\":[";
            first = true;
            for (const auto& o : t_r.allow_origins) {
                if (!first)
                    out += ',';
                first = false;
                out += '"';
                out += o;
                out += '"';
            }
            out += "],";

            // Required headers
            out += "\"headers\":[";
            first = true;
            for (const auto& h : t_r.require_headers) {
                if (!first)
                    out += ',';
                first = false;
                out += '"';
                out += h;
                out += '"';
            }
            out += "],";

            // Session names (OPC-UA)
            out += "\"sessions\":[";
            first = true;
            for (const auto& s : t_r.allow_session_names) {
                if (!first)
                    out += ',';
                first = false;
                out += '"';
                out += s;
                out += '"';
            }
            out += "],";

            // Field Rules
            out += "\"fields\":[";
            first = true;
            for (const auto& f : t_r.field_rules) {
                if (!first)
                    out += ',';
                first = false;
                out += fmt::format("{{\"pattern\":\"{}\",\"read\":{},\"write\":{}}}", f.field_pattern, f.allow_read ? "true" : "false",
                    f.allow_write ? "true" : "false");
            }
            out += "]";

            out += '}';
        }
    }
    out += "]";
    out += fmt::format(",\"total\":{}", this->size());
    out += '}';
    return out;
}

} // namespace sgrn::gateway::security
