#include "types.hpp"
#include <drogon/drogon.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
namespace fs = std::filesystem;
namespace platform = sgrn::platform;

using JsonValue = sgrn::json::Value;
using platform::createTypedRequest;
using platform::createTypedResponse;

std::string envOr(const char* name, std::string fallback) {
    if (const char* value = std::getenv(name); value && *value)
        return value;
    return fallback;
}

std::string targetPath(const drogon::HttpRequestPtr& request) {
    std::string path = request->path();
    if (!request->query().empty())
        path += "?" + request->query();
    return path;
}

std::string bearer(const drogon::HttpRequestPtr& request) {
    const std::string authorization = request->getHeader("Authorization");
    if (authorization.rfind("Bearer ", 0) == 0)
        return authorization.substr(7);
    const std::string cookie = request->getHeader("Cookie");
    const std::string key = "SGRN_SESSION=";
    const auto start = cookie.find(key);
    if (start == std::string::npos)
        return {};
    const auto end = cookie.find(';', start);
    return cookie.substr(start + key.size(), end == std::string::npos ? std::string::npos : end - start - key.size());
}

std::string capture(const std::string& command) {
    std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(command.c_str(), "r"), pclose);
    if (!pipe)
        return {};
    std::string output;
    char buffer[512];
    while (fgets(buffer, sizeof(buffer), pipe.get()))
        output += buffer;
    return output;
}

JsonValue& lastRestartOperation() {
    static JsonValue operation = sgrn::json::object();
    return operation;
}

std::optional<JsonValue> readJsonFile(const fs::path& path) {
    std::ifstream stream(path);
    if (!stream)
        return std::nullopt;
    const std::string content((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const auto value = sgrn::json::parseValue(content);
    return value.hasError() ? std::nullopt : std::optional<JsonValue>{value.value()};
}

std::string stringMember(const JsonValue& object, std::string_view key) {
    const auto* value = sgrn::json::find(object, key);
    return value && value->is_string() ? value->get_string() : std::string{};
}

bool writeTextFile(const fs::path& path, const std::string& content) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (error)
        return false;
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream stream(temporary, std::ios::trunc);
        if (!stream)
            return false;
        stream << content;
        if (!stream)
            return false;
    }
    fs::rename(temporary, path, error);
    if (error) {
        fs::remove(temporary);
        return false;
    }
    return true;
}

drogon::HttpResponsePtr typedJson(JsonValue body, drogon::HttpStatusCode status = drogon::k200OK) {
    return createTypedResponse(body, status);
}

struct Identity {
    bool authenticated{false};
    bool platform_admin{false};
    std::string token;
};

struct IdentityClaims {
    bool is_platform_admin{false};
    int admin_level{0};
};

struct IdentityResponse {
    IdentityClaims user;
};

drogon::Task<Identity> identify(const drogon::HttpRequestPtr& request, const std::string& datastore_url) {
    Identity identity{false, false, bearer(request)};
    if (identity.token.empty())
        co_return identity;
    try {
        auto client = drogon::HttpClient::newHttpClient(datastore_url, drogon::app().getLoop());
        auto upstream = drogon::HttpRequest::newHttpRequest();
        upstream->setMethod(drogon::Get);
        upstream->setPath("/api/v1/auth/introspect");
        upstream->addHeader("Authorization", "Bearer " + identity.token);
        auto response = co_await client->sendRequestCoro(upstream, 5.0);
        if (!response || response->statusCode() != drogon::k200OK)
            co_return identity;
        const auto parsed = sgrn::json::read<IdentityResponse>(response->body());
        if (parsed.hasError())
            co_return identity;
        const auto& claims = parsed.value().user;
        identity.authenticated = true;
        identity.platform_admin = claims.is_platform_admin || claims.admin_level >= 3;
    } catch (...) {
        identity.authenticated = false;
    }
    co_return identity;
}

std::string unitFor(std::string_view service) {
    static const std::unordered_map<std::string, std::string> units{{"datastore", "SGRN-datastore.service"},
        {"gateway", "SGRN-gateway.service"}, {"prompt", "SGRN-prompt.service"}, {"semantic", "SGRN-semantic-index.timer"},
        {"semantic-timer", "SGRN-semantic-index.timer"}, {"semantic-worker", "SGRN-semantic-index.service"}};
    const auto it = units.find(std::string(service));
    return it == units.end() ? std::string{} : it->second;
}

drogon::Task<drogon::HttpResponsePtr> nativeControl(const drogon::HttpRequestPtr& request, const std::string& datastore_url) {
    const std::string path = request->path();
    const bool service_read = request->method() == drogon::Get && path == "/api/v1/services";
    const bool health = request->method() == drogon::Get && path == "/health";
    const bool platform_health = request->method() == drogon::Get && path == "/api/v1/health";
    const bool status = request->method() == drogon::Get && path == "/api/v1/status";
    const bool service_logs = request->method() == drogon::Get && path.rfind("/api/v1/services/", 0) == 0 && path.ends_with("/logs");
    const bool capabilities = request->method() == drogon::Get && path == "/api/v1/capabilities";
    const bool gateway_status = request->method() == drogon::Get && path == "/api/v1/gateway";
    const bool gateway_config_read = request->method() == drogon::Get && path == "/api/v1/gateway/config";
    const bool gateway_config_write = request->method() == drogon::Put && path == "/api/v1/gateway/config";
    const bool gateway_schema_read = request->method() == drogon::Get && path == "/api/v1/gateway/schema";
    const bool gateway_schema_write = request->method() == drogon::Put && path == "/api/v1/gateway/schema";
    const bool gateway_config_rollback = request->method() == drogon::Post && path == "/api/v1/gateway/config/rollback";
    const bool gateway_schema_rollback = request->method() == drogon::Post && path == "/api/v1/gateway/schema/rollback";
    const bool restart_apis = request->method() == drogon::Post && path == "/api/v1/restart-apis";
    const bool operation_status = request->method() == drogon::Get && path.rfind("/api/v1/operations/", 0) == 0;
    const bool gateway_action = request->method() == drogon::Post && path.rfind("/api/v1/gateway/", 0) == 0;
    const bool service_action = request->method() == drogon::Post && path.rfind("/api/v1/services/", 0) == 0;
    const bool profile_action = request->method() == drogon::Post && path.rfind("/api/v1/profiles/", 0) == 0;
    if (!health && !platform_health && !status && !service_read && !service_logs && !capabilities && !gateway_status &&
        !gateway_config_read && !gateway_config_write && !gateway_schema_read && !gateway_schema_write && !gateway_config_rollback &&
        !gateway_schema_rollback && !restart_apis && !operation_status && !gateway_action && !service_action && !profile_action)
        co_return nullptr;

    if (health) {
        co_return createTypedResponse(platform::LivenessResponse{});
    }

    const Identity identity = co_await identify(request, datastore_url);
    if (!identity.authenticated) {
        JsonValue body = sgrn::json::object();
        body["detail"] = "invalid or missing identity";
        co_return typedJson(std::move(body), drogon::k401Unauthorized);
    }
    if ((gateway_action || service_action || profile_action || service_logs || gateway_config_read || gateway_config_write ||
            gateway_schema_read || gateway_schema_write || gateway_config_rollback || gateway_schema_rollback || restart_apis) &&
        !identity.platform_admin) {
        JsonValue body = sgrn::json::object();
        body["detail"] = "platform administrator permission required";
        co_return typedJson(std::move(body), drogon::k403Forbidden);
    }

    if (service_read) {
        JsonValue result = sgrn::json::object();
        for (const auto& name : {"prompt", "semantic-timer", "semantic-worker"}) {
            const std::string unit = unitFor(name);
            const std::string state = capture("systemctl show " + unit + " --property=ActiveState,SubState --value --no-pager 2>/dev/null");
            result[name]["service"] = unit;
            result[name]["state"] = state;
        }
        co_return typedJson(std::move(result));
    }
    if (service_logs) {
        const std::string prefix = "/api/v1/services/";
        const std::string service = path.substr(prefix.size(), path.size() - prefix.size() - std::string("/logs").size());
        const std::string unit = unitFor(service);
        if (unit.empty()) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "unsupported service";
            co_return typedJson(std::move(body), drogon::k404NotFound);
        }
        int lines = 100;
        try {
            lines = std::stoi(request->getParameter("lines"));
        } catch (...) {
        }
        lines = std::max(1, std::min(lines, 500));
        JsonValue result = sgrn::json::object();
        result["service"] = service;
        result["unit"] = unit;
        result["lines"] = lines;
        result["log"] = capture("journalctl -u " + unit + " -n " + std::to_string(lines) + " --no-pager -o short-iso 2>/dev/null");
        co_return typedJson(std::move(result));
    }
    if (platform_health) {
        JsonValue result = sgrn::json::object();
        result["status"] = "ok";
        result["services"]["platform"]["state"] = "healthy";
        result["services"]["datastore"]["state"] =
            capture("systemctl is-active SGRN-datastore.service 2>/dev/null").find("active") != std::string::npos ? "healthy"
                                                                                                                  : "unavailable";
        result["services"]["gateway"]["state"] =
            capture("systemctl is-active SGRN-gateway.service 2>/dev/null").find("active") != std::string::npos ? "healthy" : "unavailable";
        result["services"]["prompt"]["state"] =
            capture("systemctl is-active SGRN-prompt.service 2>/dev/null").find("active") != std::string::npos ? "healthy" : "unavailable";
        co_return typedJson(std::move(result));
    }
    if (status) {
        JsonValue result = sgrn::json::object();
        result["status"] = "ok";
        result["services"]["datastore"]["state"] = capture("systemctl is-active SGRN-datastore.service 2>/dev/null");
        result["services"]["gateway"]["state"] = capture("systemctl is-active SGRN-gateway.service 2>/dev/null");
        result["services"]["prompt"]["state"] = capture("systemctl is-active SGRN-prompt.service 2>/dev/null");
        result["services"]["semantic"]["state"] = capture("systemctl is-active SGRN-semantic-index.timer 2>/dev/null");
        result["configuration"]["datastore_url"] = datastore_url;
        result["configuration"]["gateway_url"] = envOr("SGRN_PLATFORM_GATEWAY_URL", "http://127.0.0.1:8000");
        result["configuration"]["prompt_url"] = envOr("SGRN_PLATFORM_PROMPT_URL", "http://127.0.0.1:8099");
        co_return typedJson(std::move(result));
    }
    if (operation_status) {
        const std::string id = path.substr(std::string("/api/v1/operations/").size());
        const JsonValue& operation = lastRestartOperation();
        if (operation.empty() || stringMember(operation, "id") != id) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "operation not found";
            co_return typedJson(std::move(body), drogon::k404NotFound);
        }
        co_return typedJson(operation);
    }
    if (restart_apis) {
        const std::string id = std::to_string(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        JsonValue operation = sgrn::json::object();
        operation["id"] = id;
        operation["state"] = "running";
        operation["started_at"] = id;
        JsonValue restarted = sgrn::json::array();
        for (const auto& unit : {"SGRN-datastore.service", "SGRN-gateway.service", "SGRN-prompt.service"}) {
            const bool ok = std::system((std::string("sudo -n systemctl restart ") + unit).c_str()) == 0;
            sgrn::json::append(restarted, sgrn::json::string(unit));
            if (!ok)
                operation["state"] = "failed";
        }
        if (!sgrn::json::contains(operation, "state") || stringMember(operation, "state") == "running")
            operation["state"] = "completed";
        operation["completed"] = stringMember(operation, "state") == "completed" ? 3 : 0;
        operation["total"] = 3;
        lastRestartOperation() = operation;
        JsonValue result = sgrn::json::object();
        result["operation"] = operation;
        result["restarted"] = restarted;
        result["note"] = "The platform control plane remains running to report completion.";
        co_return typedJson(std::move(result), drogon::k202Accepted);
    }
    if (capabilities) {
        const std::string timer = capture("systemctl is-active SGRN-semantic-index.timer 2>/dev/null");
        const std::string worker = capture("systemctl is-active SGRN-semantic-index.service 2>/dev/null");
        JsonValue result = sgrn::json::object();
        result["prompting"]["enabled"] = capture("systemctl is-active SGRN-prompt.service 2>/dev/null").find("active") != std::string::npos;
        result["semantic"]["enabled"] = timer.find("active") != std::string::npos || worker.find("active") != std::string::npos;
        result["semantic"]["timer"]["state"] = timer;
        result["semantic"]["worker"]["state"] = worker;
        co_return typedJson(std::move(result));
    }
    if (gateway_status) {
        JsonValue result = sgrn::json::object();
        result["service"]["service"] = "SGRN-gateway.service";
        result["service"]["state"] = capture("systemctl is-active SGRN-gateway.service 2>/dev/null");
        result["config_path"] = envOr("SGRN_PLATFORM_GATEWAY_CONFIG_PATH", "");
        co_return typedJson(std::move(result));
    }
    if (gateway_config_read || gateway_config_write || gateway_schema_read || gateway_schema_write || gateway_config_rollback ||
        gateway_schema_rollback) {
        const fs::path config_path = envOr("SGRN_PLATFORM_GATEWAY_CONFIG_PATH", "");
        if (config_path.empty()) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "gateway configuration path is not configured";
            co_return typedJson(std::move(body), drogon::k503ServiceUnavailable);
        }
        if (gateway_config_rollback || gateway_schema_rollback) {
            fs::path target = config_path;
            if (gateway_schema_rollback) {
                const auto config = readJsonFile(config_path);
                const std::string schema_key =
                    stringMember(*config, "schema").empty() ? stringMember(*config, "schema_file") : stringMember(*config, "schema");
                target = schema_key.empty()                   ? fs::path{}
                         : fs::path(schema_key).is_absolute() ? fs::path(schema_key)
                                                              : config_path.parent_path() / schema_key;
            }
            const auto backup = target.string() + ".bak";
            std::error_code error;
            fs::copy_file(backup, target, fs::copy_options::overwrite_existing, error);
            if (error) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "no gateway backup is available";
                co_return typedJson(std::move(body), drogon::k404NotFound);
            }
            JsonValue result = sgrn::json::object();
            result["restored"] = true;
            result["path"] = target.string();
            result["requires_restart"] = true;
            co_return typedJson(std::move(result));
        }
        if (gateway_config_read || gateway_config_write) {
            if (gateway_config_read) {
                const auto config = readJsonFile(config_path);
                if (!config) {
                    JsonValue body = sgrn::json::object();
                    body["detail"] = "gateway configuration does not exist or is invalid";
                    co_return typedJson(std::move(body), drogon::k422UnprocessableEntity);
                }
                JsonValue result = sgrn::json::object();
                result["path"] = config_path.string();
                result["config"] = *config;
                co_return typedJson(std::move(result));
            }
            const auto payload = createTypedRequest<platform::GatewayConfigRequest>(request);
            if (payload.hasError() || !payload.value().config.is_object()) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "payload.config must be an object";
                co_return typedJson(std::move(body), drogon::k400BadRequest);
            }
            const auto encoded = sgrn::json::writePretty(payload.value().config);
            if (encoded.hasError()) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "payload.config could not be serialized";
                co_return typedJson(std::move(body), drogon::k400BadRequest);
            }
            const std::string content = encoded.value();
            const bool existed = fs::exists(config_path);
            if (existed)
                fs::copy_file(config_path, config_path.string() + ".bak", fs::copy_options::overwrite_existing);
            if (!writeTextFile(config_path, content)) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "could not save gateway configuration";
                co_return typedJson(std::move(body), drogon::k500InternalServerError);
            }
            JsonValue result = sgrn::json::object();
            result["saved"] = true;
            result["path"] = config_path.string();
            result["requires_restart"] = true;
            co_return typedJson(std::move(result));
        }
        const auto config = readJsonFile(config_path);
        const std::string schema_key = !config                                         ? std::string{}
                                       : !stringMember(*config, "schema").empty()      ? stringMember(*config, "schema")
                                       : !stringMember(*config, "schema_file").empty() ? stringMember(*config, "schema_file")
                                                                                       : stringMember(*config, "symbols_dir");
        const fs::path schema_path = schema_key.empty()                   ? fs::path{}
                                     : fs::path(schema_key).is_absolute() ? fs::path(schema_key)
                                                                          : config_path.parent_path() / schema_key;
        if (schema_path.empty() || !fs::is_regular_file(schema_path)) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "configured gateway schema does not exist";
            co_return typedJson(std::move(body), drogon::k404NotFound);
        }
        if (gateway_schema_read) {
            std::ifstream stream(schema_path);
            std::string content((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            JsonValue result = sgrn::json::object();
            result["path"] = schema_path.string();
            result["content"] = content;
            co_return typedJson(std::move(result));
        }
        const auto payload = createTypedRequest<platform::GatewaySchemaRequest>(request);
        if (payload.hasError() || payload.value().content.empty()) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "payload.content must be a non-empty schema string";
            co_return typedJson(std::move(body), drogon::k400BadRequest);
        }
        fs::copy_file(schema_path, schema_path.string() + ".bak", fs::copy_options::overwrite_existing);
        if (!writeTextFile(schema_path, payload.value().content)) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "could not save gateway schema";
            co_return typedJson(std::move(body), drogon::k500InternalServerError);
        }
        JsonValue result = sgrn::json::object();
        result["saved"] = true;
        result["path"] = schema_path.string();
        result["requires_restart"] = true;
        co_return typedJson(std::move(result));
    }

    std::string service;
    std::string action;
    if (gateway_action) {
        service = "gateway";
        action = path.substr(std::string("/api/v1/gateway/").size());
    } else if (service_action) {
        const auto start = std::string("/api/v1/services/").size();
        const auto slash = path.find('/', start);
        service = path.substr(start, slash - start);
        action = path.substr(slash + 1);
        if (service == "semantic" && action == "run")
            service = "semantic-worker", action = "start";
    } else {
        const std::string profile = path.substr(std::string("/api/v1/profiles/").size());
        const std::vector<std::pair<std::string, std::string>> actions =
            profile == "core"        ? std::vector<std::pair<std::string, std::string>>{{"prompt", "stop"}, {"semantic", "disable"}}
            : profile == "assistant" ? std::vector<std::pair<std::string, std::string>>{{"prompt", "start"}, {"semantic", "disable"}}
            : profile == "full"      ? std::vector<std::pair<std::string, std::string>>{{"prompt", "start"}, {"semantic", "enable"}}
                                     : std::vector<std::pair<std::string, std::string>>{};
        if (actions.empty()) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "unsupported operating profile";
            co_return typedJson(std::move(body), drogon::k404NotFound);
        }
        JsonValue applied = sgrn::json::array();
        for (const auto& [profile_service, profile_action] : actions) {
            const std::string unit = unitFor(profile_service);
            const std::string command = profile_action == "enable"    ? "sudo -n systemctl enable --now "
                                        : profile_action == "disable" ? "sudo -n systemctl disable --now "
                                                                      : std::string("sudo -n systemctl ") + profile_action + " ";
            const int rc = std::system((command + unit).c_str());
            JsonValue item = sgrn::json::object();
            item["service"] = unit;
            item["action"] = profile_action;
            item["ok"] = rc == 0;
            sgrn::json::append(applied, std::move(item));
        }
        JsonValue result = sgrn::json::object();
        result["profile"] = profile;
        result["applied"] = std::move(applied);
        co_return typedJson(std::move(result));
    }
    const std::string unit = unitFor(service);
    if (unit.empty() ||
        (action != "start" && action != "stop" && action != "restart" && action != "enable" && action != "disable" && action != "reload")) {
        JsonValue body = sgrn::json::object();
        body["detail"] = "unsupported service action";
        co_return typedJson(std::move(body), drogon::k404NotFound);
    }
    const std::string command = action == "enable"    ? "sudo -n systemctl enable --now "
                                : action == "disable" ? "sudo -n systemctl disable --now "
                                                      : std::string("sudo -n systemctl ") + action + " ";
    const int rc = std::system((command + unit).c_str());
    JsonValue result = sgrn::json::object();
    result["action"] = action;
    result["service"] = unit;
    result["ok"] = rc == 0;
    co_return typedJson(std::move(result), rc == 0 ? drogon::k200OK : drogon::k503ServiceUnavailable);
}

drogon::Task<drogon::HttpResponsePtr> proxyRequest(const drogon::HttpRequestPtr& request, const std::string& upstream) {
    try {
        auto client = drogon::HttpClient::newHttpClient(upstream, drogon::app().getLoop());
        auto forwarded = drogon::HttpRequest::newHttpRequest();
        forwarded->setMethod(request->method());
        forwarded->setPath(targetPath(request));
        forwarded->setBody(std::string(request->body()));
        for (const auto& name : {"Authorization", "Cookie", "Content-Type", "Accept", "X-CSRF-Token"}) {
            const std::string value = request->getHeader(name);
            if (!value.empty())
                forwarded->addHeader(name, value);
        }
        auto response = co_await client->sendRequestCoro(forwarded, 30.0);
        if (!response)
            co_return drogon::HttpResponse::newHttpResponse();
        auto result = drogon::HttpResponse::newHttpResponse();
        result->setStatusCode(response->statusCode());
        const std::string content_type = response->getHeader("Content-Type");
        if (!content_type.empty())
            result->setContentTypeString(content_type);
        result->setBody(std::string(response->body()));
        co_return result;
    } catch (const std::exception& error) {
        JsonValue body = sgrn::json::object();
        body["error"] = "platform control service unavailable";
        body["detail"] = error.what();
        co_return typedJson(std::move(body), drogon::k502BadGateway);
    }
}
} // namespace

int main() {
    const std::string host = envOr("SGRN_PLATFORM_HOST", "127.0.0.1");
    const uint16_t port = static_cast<uint16_t>(std::stoul(envOr("SGRN_PLATFORM_PORT", "8098")));
    const std::string upstream = envOr("SGRN_PLATFORM_CONTROL_URL", "http://127.0.0.1:8097");
    const std::string datastore_url = envOr("SGRN_PLATFORM_DATASTORE_URL", "http://127.0.0.1:5000");
    drogon::app().setDocumentRoot(envOr("SGRN_PLATFORM_DASHBOARD_DIR", "dashboard"));
    drogon::app().registerHandlerViaRegex("^/(api/v1|health)(/.*)?$",
        [upstream, datastore_url](const drogon::HttpRequestPtr& request, std::function<void(const drogon::HttpResponsePtr&)>&& callback) {
            drogon::async_run([request, callback = std::move(callback), upstream, datastore_url]() mutable -> drogon::Task<void> {
                if (auto native = co_await nativeControl(request, datastore_url); native) {
                    callback(std::move(native));
                    co_return;
                }
                callback(co_await proxyRequest(request, upstream));
            });
        },
        {drogon::Get, drogon::Post, drogon::Put, drogon::Patch, drogon::Delete, drogon::Options});
    drogon::app().addListener(host, port).run();
    return 0;
}
