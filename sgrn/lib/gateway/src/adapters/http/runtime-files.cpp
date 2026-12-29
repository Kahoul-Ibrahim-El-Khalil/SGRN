/*sgrn/lib/gateway/src/adapters/http/runtime-files.cpp*/
#include <fmt/core.h>
#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>
#include <sgrn/utils/json-dom.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>

namespace sgrn::gateway::adapters
{

namespace
{
bool isLoopbackIp(const std::string& t_ip) {
    return t_ip == "127.0.0.1" || t_ip == "::1" || t_ip == "::ffff:127.0.0.1";
}

bool checkRuntimeFileWriteAccess(const http::HttpRequest& t_req, http::HttpResponse& t_res,
    const std::shared_ptr<::sgrn::gateway::SecurityManager>& tsp_sec,
    const std::function<const sgrn::common::IdentityLookup*(const http::HttpRequest&)>& t_resolve, const char* t_action) {
    if (tsp_sec && tsp_sec->identityProvider()) {
        const auto* lookup = t_resolve(t_req);
        const bool authed = lookup && lookup->identity.has_value() && lookup->identity->authenticated;
        if (!authed) {
            t_res.status = 401;
            t_res.set_content(fmt::format(R"({{"error":"authentication required to {} gateway files"}})", t_action), "application/json");
            return false;
        }
        const auto& id = *lookup->identity;
        if (!id.is_platform_admin && id.admin_level < 3) {
            t_res.status = 403;
            t_res.set_content(R"({"error":"platform administrator permission required"})", "application/json");
            return false;
        }
        return true;
    }
    if (!isLoopbackIp(t_req.remote_ip)) {
        t_res.status = 403;
        t_res.set_content(fmt::format(R"({{"error":"standalone runtime {}s are restricted to localhost"}})", t_action), "application/json");
        return false;
    }
    return true;
}

std::string readIfRegularFile(const std::string& t_path) {
    if (t_path.empty() || !std::filesystem::is_regular_file(t_path))
        return {};
    std::ifstream stream(t_path);
    return std::string((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
}
} // namespace

void HttpAdapter::handleGetRuntimeFiles(const http::HttpRequest&, http::HttpResponse& t_res) {
    sgrn::json::Value out = sgrn::json::object();
    out["config_path"] = config_path_;
    out["schema_path"] = schema_path_;
    out["policy_path"] = policy_path_;
    out["config"] = readIfRegularFile(config_path_);
    out["schema"] = readIfRegularFile(schema_path_);
    out["policy"] = readIfRegularFile(policy_path_);
    const auto encoded = sgrn::json::write(out);
    if (encoded.hasError()) {
        t_res.status = 500;
        t_res.set_content(R"({"error":"failed to serialize runtime files"})", "application/json");
        return;
    }
    t_res.set_content(encoded.value(), "application/json");
}

void HttpAdapter::handlePutRuntimeFile(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    const auto parsed = sgrn::json::parseValue(t_req.body);
    if (parsed.hasError() || !parsed.value().is_object()) {
        t_res.status = 400;
        t_res.set_content(R"({"error":"request body must be a JSON object"})", "application/json");
        return;
    }
    const auto* kind_val = sgrn::json::find(parsed.value(), "kind");
    const auto* content_val = sgrn::json::find(parsed.value(), "content");
    if (!kind_val || !kind_val->is_string() || !content_val || !content_val->is_string()) {
        t_res.status = 400;
        t_res.set_content(R"({"error":"body must contain string fields 'kind' and 'content'"})", "application/json");
        return;
    }
    const std::string kind = kind_val->get_string();
    const std::string content = content_val->get_string();
    const std::string target = kind == "config" ? config_path_ : kind == "schema" ? schema_path_ : kind == "policy" ? policy_path_ : "";
    if (target.empty()) {
        t_res.status = 404;
        t_res.set_content(fmt::format(R"({{"error":"no active file registered for kind '{}'"}})", kind), "application/json");
        return;
    }
    auto resolve = [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); };
    if (const auto local = resolveGatewayLocalUser(t_req)) {
        if (local->role != "admin") {
            t_res.status = 403;
            t_res.set_content(R"({"error":"gateway admin role required to edit files"})", "application/json");
            return;
        }
    } else if (!checkRuntimeFileWriteAccess(t_req, t_res, security_manager_, resolve, "edit")) {
        return;
    }

    // Validate before touching disk so a typo cannot break the running gateway.
    if (kind == "config") {
        const auto cfg = sgrn::json::parseValue(content);
        if (cfg.hasError() || !cfg.value().is_object()) {
            t_res.status = 400;
            t_res.set_content(R"({"error":"invalid gateway config JSON: expected an object"})", "application/json");
            return;
        }
    } else if (kind == "schema" || kind == "policy") {
        const std::string tmp_path = target + ".validate.tmp";
        {
            std::ofstream tmp(tmp_path, std::ios::trunc);
            if (!tmp) {
                t_res.status = 500;
                t_res.set_content(R"({"error":"could not create temporary validation file"})", "application/json");
                return;
            }
            tmp << content;
        }
        std::string validation_error;
        if (kind == "schema") {
            const auto res = sgrn::scl::PlcSchemaStore::loadFromFile(tmp_path);
            if (res.hasError())
                validation_error = fmt::format("schema validation failed: {}", toString(res.error()));
        } else {
            sgrn::gateway::SecurityManager dry_run;
            const auto res = dry_run.loadPolicyScript(tmp_path);
            if (res.hasError())
                validation_error = "policy validation failed: " + res.error();
        }
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        if (!validation_error.empty()) {
            t_res.status = 422;
            sgrn::json::Value err = sgrn::json::object();
            err["error"] = validation_error;
            t_res.set_content(sgrn::json::write(err).value_or(R"({"error":"validation failed"})"), "application/json");
            return;
        }
    }

    std::error_code ec;
    if (std::filesystem::is_regular_file(target)) {
        std::filesystem::copy_file(target, target + ".bak", std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            t_res.status = 500;
            t_res.set_content(fmt::format(R"({{"error":"could not back up {} file"}})", kind), "application/json");
            return;
        }
    }
    const std::string tmp_write = target + ".tmp";
    {
        std::ofstream out(tmp_write, std::ios::trunc);
        if (!out) {
            t_res.status = 500;
            t_res.set_content(fmt::format(R"({{"error":"could not open {} temp file for writing"}})", kind), "application/json");
            return;
        }
        out << content;
    }
    std::filesystem::rename(tmp_write, target, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp_write, rm_ec);
        t_res.status = 500;
        t_res.set_content(fmt::format(R"({{"error":"could not write {} file"}})", kind), "application/json");
        return;
    }

    bool reloaded = false;
    if (kind == "policy" && security_manager_)
        reloaded = !security_manager_->loadPolicyScript(target).hasError();

    sgrn::json::Value out = sgrn::json::object();
    out["saved"] = true;
    out["path"] = target;
    out["reloaded"] = reloaded;
    out["requires_restart"] = (kind != "policy") || !reloaded;
    t_res.set_content(sgrn::json::write(out).value_or(R"({"saved":true})"), "application/json");
}

void HttpAdapter::handleRollbackRuntimeFile(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    const auto parsed = sgrn::json::parseValue(t_req.body);
    const auto* kind_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "kind");
    if (!kind_val || !kind_val->is_string()) {
        t_res.status = 400;
        t_res.set_content(R"({"error":"body must contain string field 'kind'"})", "application/json");
        return;
    }
    const std::string kind = kind_val->get_string();
    const std::string target = kind == "config" ? config_path_ : kind == "schema" ? schema_path_ : kind == "policy" ? policy_path_ : "";
    if (target.empty()) {
        t_res.status = 404;
        t_res.set_content(fmt::format(R"({{"error":"no active file registered for kind '{}'"}})", kind), "application/json");
        return;
    }
    auto resolve = [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); };
    if (const auto local = resolveGatewayLocalUser(t_req)) {
        if (local->role != "admin") {
            t_res.status = 403;
            t_res.set_content(R"({"error":"gateway admin role required to rollback files"})", "application/json");
            return;
        }
    } else if (!checkRuntimeFileWriteAccess(t_req, t_res, security_manager_, resolve, "rollback")) {
        return;
    }

    std::error_code ec;
    std::filesystem::copy_file(target + ".bak", target, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        t_res.status = 404;
        t_res.set_content(fmt::format(R"({{"error":"no backup available for {}"}})", kind), "application/json");
        return;
    }
    bool reloaded = false;
    if (kind == "policy" && security_manager_)
        reloaded = !security_manager_->loadPolicyScript(target).hasError();

    sgrn::json::Value out = sgrn::json::object();
    out["restored"] = true;
    out["path"] = target;
    out["reloaded"] = reloaded;
    out["requires_restart"] = (kind != "policy") || !reloaded;
    t_res.set_content(sgrn::json::write(out).value_or(R"({"restored":true})"), "application/json");
}

} // namespace sgrn::gateway::adapters
