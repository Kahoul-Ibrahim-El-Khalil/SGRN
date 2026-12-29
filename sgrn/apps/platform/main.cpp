#include "types.hpp"
#include <drogon/drogon.h>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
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

std::string trim(std::string value) {
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r' || value.back() == ' ' || value.back() == '\t'))
        value.pop_back();
    std::size_t start = 0;
    while (start < value.size() && (value[start] == '\n' || value[start] == '\r' || value[start] == ' ' || value[start] == '\t'))
        ++start;
    return start > 0 ? value.substr(start) : value;
}

struct ExecResult {
    int exit_code{-1};
    std::string output;
};

ExecResult execCommand(const std::vector<std::string>& args, bool capture_output) {
    ExecResult res;
    if (args.empty())
        return res;
    int pipefd[2]{-1, -1};
    if (capture_output && ::pipe(pipefd) != 0)
        return res;
    const pid_t pid = ::fork();
    if (pid < 0) {
        if (pipefd[0] >= 0)
            ::close(pipefd[0]);
        if (pipefd[1] >= 0)
            ::close(pipefd[1]);
        return res;
    }
    if (pid == 0) {
        if (capture_output) {
            ::close(pipefd[0]);
            ::dup2(pipefd[1], STDOUT_FILENO);
            ::close(pipefd[1]);
        }
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDERR_FILENO);
            ::close(devnull);
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args)
            argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    if (capture_output) {
        ::close(pipefd[1]);
        char buffer[512];
        ssize_t n = 0;
        while ((n = ::read(pipefd[0], buffer, sizeof(buffer))) > 0)
            res.output.append(buffer, static_cast<std::size_t>(n));
        ::close(pipefd[0]);
        res.output = trim(std::move(res.output));
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) == pid && WIFEXITED(status))
        res.exit_code = WEXITSTATUS(status);
    return res;
}

std::string capture(const std::vector<std::string>& args) {
    return execCommand(args, true).output;
}

int runAction(const std::vector<std::string>& args) {
    return execCommand(args, false).exit_code;
}

std::optional<JsonValue> readJsonFile(const fs::path& path);

JsonValue readDeploymentJournal() {
    JsonValue out = sgrn::json::object();
    const fs::path path = envOr("SGRN_DEPLOYMENT_JOURNAL_PATH", "/var/lib/sgrn/deployment.journal");
    if (!fs::is_regular_file(path)) {
        out["state"] = "unknown";
        return out;
    }
    if (auto parsed = readJsonFile(path); parsed && parsed->is_object())
        return *parsed;
    std::ifstream stream(path);
    JsonValue values = sgrn::json::object();
    std::string line;
    std::string state = "unknown";
    while (std::getline(stream, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string val = trim(line.substr(eq + 1));
        if (key == "state")
            state = val;
        else if (!key.empty())
            values[key] = val;
    }
    out["state"] = state;
    out["values"] = std::move(values);
    return out;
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

drogon::Task<Identity> identify(const drogon::HttpRequestPtr& request, const std::string& datastore_url) {
    Identity identity{false, false, bearer(request)};
    CO_RETURN_IF(identity.token.empty(), identity);
    try {
        auto client = drogon::HttpClient::newHttpClient(datastore_url, drogon::app().getLoop());
        auto upstream = drogon::HttpRequest::newHttpRequest();
        upstream->setMethod(drogon::Get);
        upstream->setPath("/api/v1/auth/introspect");
        upstream->addHeader("Authorization", "Bearer " + identity.token);
        auto response = co_await client->sendRequestCoro(upstream, 5.0);
        if (!response || response->statusCode() != drogon::k200OK) {
            std::cerr << "[platform] introspect failed: status=" << (response ? static_cast<int>(response->statusCode()) : -1) << "\n";
            co_return identity;
        }
        const auto parsed = sgrn::json::parseValue(std::string(response->body()));
        if (parsed.hasError()) {
            std::cerr << "[platform] introspect JSON parse failed: " << parsed.error().message << "\n";
            co_return identity;
        }
        const JsonValue& root = parsed.value();
        const JsonValue* nested = sgrn::json::find(root, "user");
        const JsonValue& claims = (nested && nested->is_object()) ? *nested : root;
        const JsonValue* is_plat = sgrn::json::find(claims, "is_platform_admin");
        const JsonValue* level = sgrn::json::find(claims, "admin_level");
        const bool is_admin_flag = is_plat && is_plat->is_boolean() && is_plat->get_boolean();
        int admin_level = 0;
        if (level && level->is_number()) {
            admin_level = static_cast<int>(level->as<double>());
        }
        identity.authenticated = true;
        identity.platform_admin = is_admin_flag || admin_level >= 3;
    } catch (const std::exception& e) {
        std::cerr << "[platform] introspect exception: " << e.what() << "\n";
        identity.authenticated = false;
    }
    co_return identity;
}

std::string unitFor(std::string_view service) {
    static const std::unordered_map<std::string, std::string> units{
        {"datastore", "SGRN-datastore.service"},
        {"gateway", "SGRN-gateway.service"},
        {"prompt", "SGRN-prompt.service"},
        {"semantic", "SGRN-semantic-index.timer"},
        {"semantic-timer", "SGRN-semantic-index.timer"},
        {"semantic-worker", "SGRN-semantic-index.service"},
        {"postgres", "SGRN-postgres.service"},
        {"garage", "SGRN-garage.service"},
        {"nginx", "SGRN-nginx.service"},
        {"ollama", "ollama.service"},
    };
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
    const bool gateway_policy_read = request->method() == drogon::Get && path == "/api/v1/gateway/policy";
    const bool gateway_policy_write = request->method() == drogon::Put && path == "/api/v1/gateway/policy";
    const bool gateway_config_rollback = request->method() == drogon::Post && path == "/api/v1/gateway/config/rollback";
    const bool gateway_schema_rollback = request->method() == drogon::Post && path == "/api/v1/gateway/schema/rollback";
    const bool gateway_policy_rollback = request->method() == drogon::Post && path == "/api/v1/gateway/policy/rollback";
    const bool platform_config_write = request->method() == drogon::Put && path == "/api/v1/config";
    const bool llm_load = request->method() == drogon::Post && path == "/api/v1/llm/load";
    const bool restart_apis = request->method() == drogon::Post && path == "/api/v1/restart-apis";
    const bool operation_status = request->method() == drogon::Get && path.rfind("/api/v1/operations/", 0) == 0;
    const bool gateway_action = request->method() == drogon::Post && path.rfind("/api/v1/gateway/", 0) == 0;
    const bool service_action = request->method() == drogon::Post && path.rfind("/api/v1/services/", 0) == 0;
    const bool profile_action = request->method() == drogon::Post && path.rfind("/api/v1/profiles/", 0) == 0;
    if (!health && !platform_health && !status && !service_read && !service_logs && !capabilities && !gateway_status &&
        !gateway_config_read && !gateway_config_write && !gateway_schema_read && !gateway_schema_write && !gateway_policy_read &&
        !gateway_policy_write && !gateway_config_rollback && !gateway_schema_rollback && !gateway_policy_rollback &&
        !platform_config_write && !llm_load && !restart_apis && !operation_status && !gateway_action && !service_action && !profile_action)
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
            gateway_schema_read || gateway_schema_write || gateway_policy_read || gateway_policy_write || gateway_config_rollback ||
            gateway_schema_rollback || gateway_policy_rollback || platform_config_write || llm_load || restart_apis) &&
        !identity.platform_admin) {
        JsonValue body = sgrn::json::object();
        body["detail"] = "platform administrator permission required";
        co_return typedJson(std::move(body), drogon::k403Forbidden);
    }

    if (service_read) {
        JsonValue result = sgrn::json::object();
        for (const auto& name : {"prompt", "semantic-timer", "semantic-worker"}) {
            const std::string unit = unitFor(name);
            const std::string state = capture({"systemctl", "show", unit, "--property=ActiveState,SubState", "--value", "--no-pager"});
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
        result["log"] = capture({"journalctl", "-u", unit, "-n", std::to_string(lines), "--no-pager", "-o", "short-iso"});
        co_return typedJson(std::move(result));
    }
    if (platform_health) {
        JsonValue result = sgrn::json::object();
        result["status"] = "ok";
        result["services"]["platform"]["state"] = "healthy";
        result["services"]["datastore"]["state"] =
            capture({"systemctl", "is-active", "SGRN-datastore.service"}) == "active" ? "healthy" : "unavailable";
        result["services"]["gateway"]["state"] =
            capture({"systemctl", "is-active", "SGRN-gateway.service"}) == "active" ? "healthy" : "unavailable";
        result["services"]["prompt"]["state"] =
            capture({"systemctl", "is-active", "SGRN-prompt.service"}) == "active" ? "healthy" : "unavailable";
        co_return typedJson(std::move(result));
    }
    if (status) {
        auto svcState = [](const std::string& unit) {
            const std::string raw = capture({"systemctl", "is-active", unit});
            if (raw == "active")
                return std::string("healthy");
            return raw.empty() ? std::string("down") : raw;
        };
        auto pgState = [&svcState]() {
            const std::string sgrn_pg = svcState("SGRN-postgres.service");
            if (sgrn_pg == "healthy")
                return sgrn_pg;
            const std::string sys_pg = svcState("postgresql.service");
            return sys_pg == "healthy" ? sys_pg : sgrn_pg;
        };
        const std::pair<const char*, std::pair<const char*, bool>> units[] = {
            {"datastore", {"SGRN-datastore.service", true}},
            {"gateway", {"SGRN-gateway.service", true}},
            {"prompt", {"SGRN-prompt.service", false}},
            {"semantic", {"SGRN-semantic-index.timer", false}},
            {"postgres", {"SGRN-postgres.service", false}},
            {"garage", {"SGRN-garage.service", false}},
            {"nginx", {"SGRN-nginx.service", false}},
            {"ollama", {"ollama.service", false}},
        };
        JsonValue services = sgrn::json::array();
        bool all_ok = true;
        for (const auto& [name, entry] : units) {
            const std::string state = std::string(name) == "postgres" ? pgState() : svcState(entry.first);
            if (entry.second && state != "healthy")
                all_ok = false;
            JsonValue item = sgrn::json::object();
            item["name"] = name;
            item["state"] = state;
            sgrn::json::append(services, std::move(item));
        }
        const std::string prompt_url = envOr("SGRN_PLATFORM_PROMPT_URL", "http://127.0.0.1:8099");
        JsonValue result = sgrn::json::object();
        result["status"] = all_ok ? "ok" : "degraded";
        result["checked_at"] = static_cast<int64_t>(
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        result["services"] = std::move(services);
        try {
            auto prompt_client = drogon::HttpClient::newHttpClient(prompt_url, drogon::app().getLoop());
            auto prompt_req = drogon::HttpRequest::newHttpRequest();
            prompt_req->setMethod(drogon::Get);
            prompt_req->setPath("/v1/status");
            prompt_req->addHeader("Authorization", "Bearer " + identity.token);
            auto prompt_resp = co_await prompt_client->sendRequestCoro(prompt_req, 2.0);
            if (prompt_resp && prompt_resp->statusCode() == drogon::k200OK) {
                const auto parsed = sgrn::json::parseValue(std::string(prompt_resp->body()));
                if (!parsed.hasError()) {
                    if (const auto* llm = sgrn::json::find(parsed.value(), "llm"))
                        result["llm"] = *llm;
                }
            }
        } catch (...) {
            // Optional: prompt service may be stopped under the 'core' profile.
        }
        result["deployment"] = readDeploymentJournal();
        result["configuration"]["datastore_url"] = datastore_url;
        result["configuration"]["gateway_url"] = envOr("SGRN_PLATFORM_GATEWAY_URL", "http://127.0.0.1:8000");
        result["configuration"]["prompt_url"] = prompt_url;
        co_return typedJson(std::move(result));
    }
    if (platform_config_write || llm_load) {
        const std::string prompt_url = envOr("SGRN_PLATFORM_PROMPT_URL", "http://127.0.0.1:8099");
        const std::string prompt_path = llm_load ? "/v1/llm/load" : "/v1/config";
        try {
            auto client = drogon::HttpClient::newHttpClient(prompt_url, drogon::app().getLoop());
            auto req = drogon::HttpRequest::newHttpRequest();
            req->setMethod(llm_load ? drogon::Post : drogon::Put);
            req->setPath(prompt_path);
            req->addHeader("Authorization", "Bearer " + identity.token);
            req->addHeader("Content-Type", "application/json");
            if (!request->body().empty()) {
                req->setBody(std::string(request->body()));
            }
            auto resp = co_await client->sendRequestCoro(req, llm_load ? 120.0 : 10.0);
            if (!resp) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "prompt service did not respond";
                co_return typedJson(std::move(body), drogon::k502BadGateway);
            }
            auto out = drogon::HttpResponse::newHttpResponse();
            out->setStatusCode(resp->statusCode());
            const std::string ct = resp->getHeader("Content-Type");
            out->setContentTypeString(ct.empty() ? "application/json" : ct);
            out->setBody(std::string(resp->body()));
            co_return out;
        } catch (const std::exception& e) {
            JsonValue body = sgrn::json::object();
            body["detail"] = std::string("prompt service unavailable: ") + e.what();
            co_return typedJson(std::move(body), drogon::k502BadGateway);
        }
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
            const bool ok = runAction({"sudo", "-n", "systemctl", "restart", unit}) == 0;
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
        const std::string timer = capture({"systemctl", "is-active", "SGRN-semantic-index.timer"});
        const std::string worker = capture({"systemctl", "is-active", "SGRN-semantic-index.service"});
        JsonValue result = sgrn::json::object();
        result["prompting"]["enabled"] = capture({"systemctl", "is-active", "SGRN-prompt.service"}) == "active";
        result["semantic"]["enabled"] = timer == "active" || worker == "active";
        result["semantic"]["timer"]["state"] = timer;
        result["semantic"]["worker"]["state"] = worker;
        co_return typedJson(std::move(result));
    }
    if (gateway_status) {
        JsonValue result = sgrn::json::object();
        result["service"]["service"] = "SGRN-gateway.service";
        result["service"]["state"] = capture({"systemctl", "is-active", "SGRN-gateway.service"});
        result["config_path"] = envOr("SGRN_PLATFORM_GATEWAY_CONFIG_PATH", "");
        co_return typedJson(std::move(result));
    }
    if (gateway_config_read || gateway_config_write || gateway_schema_read || gateway_schema_write || gateway_policy_read ||
        gateway_policy_write || gateway_config_rollback || gateway_schema_rollback || gateway_policy_rollback) {
        const fs::path config_path = envOr("SGRN_PLATFORM_GATEWAY_CONFIG_PATH", "");
        if (config_path.empty()) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "gateway configuration path is not configured";
            co_return typedJson(std::move(body), drogon::k503ServiceUnavailable);
        }
        auto resolveConfiguredFile = [&](const std::initializer_list<const char*> keys) -> fs::path {
            const auto config = readJsonFile(config_path);
            if (!config)
                return {};
            std::string value;
            for (const char* key : keys) {
                value = stringMember(*config, key);
                if (!value.empty())
                    break;
            }
            return value.empty() ? fs::path{} : fs::path(value).is_absolute() ? fs::path(value) : config_path.parent_path() / value;
        };
        if (gateway_policy_read || gateway_policy_write || gateway_policy_rollback) {
            const fs::path policy_path = resolveConfiguredFile({"security_script", "policy", "policy_file"});
            if (policy_path.empty() || (!gateway_policy_write && !fs::is_regular_file(policy_path))) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "configured gateway security policy script does not exist";
                co_return typedJson(std::move(body), drogon::k404NotFound);
            }
            if (gateway_policy_rollback) {
                const auto backup = policy_path.string() + ".bak";
                std::error_code error;
                fs::copy_file(backup, policy_path, fs::copy_options::overwrite_existing, error);
                if (error) {
                    JsonValue body = sgrn::json::object();
                    body["detail"] = "no gateway policy backup is available";
                    co_return typedJson(std::move(body), drogon::k404NotFound);
                }
                const bool reloaded = runAction({"sudo", "-n", "systemctl", "reload", "SGRN-gateway.service"}) == 0;
                JsonValue result = sgrn::json::object();
                result["restored"] = true;
                result["reloaded"] = reloaded;
                result["path"] = policy_path.string();
                result["requires_restart"] = !reloaded;
                co_return typedJson(std::move(result));
            }
            if (gateway_policy_read) {
                std::ifstream stream(policy_path);
                std::string content((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
                JsonValue result = sgrn::json::object();
                result["path"] = policy_path.string();
                result["content"] = content;
                co_return typedJson(std::move(result));
            }
            const auto payload = createTypedRequest<platform::GatewaySchemaRequest>(request);
            if (payload.hasError()) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "payload.content must be a string";
                co_return typedJson(std::move(body), drogon::k400BadRequest);
            }
            if (fs::exists(policy_path)) {
                std::error_code backup_error;
                fs::copy_file(policy_path, policy_path.string() + ".bak", fs::copy_options::overwrite_existing, backup_error);
                if (backup_error) {
                    JsonValue body = sgrn::json::object();
                    body["detail"] = "could not back up gateway policy";
                    co_return typedJson(std::move(body), drogon::k500InternalServerError);
                }
            }
            if (!writeTextFile(policy_path, payload.value().content)) {
                JsonValue body = sgrn::json::object();
                body["detail"] = "could not save gateway policy";
                co_return typedJson(std::move(body), drogon::k500InternalServerError);
            }
            const bool reloaded = runAction({"sudo", "-n", "systemctl", "reload", "SGRN-gateway.service"}) == 0;
            JsonValue result = sgrn::json::object();
            result["saved"] = true;
            result["reloaded"] = reloaded;
            result["path"] = policy_path.string();
            result["requires_restart"] = !reloaded;
            co_return typedJson(std::move(result));
        }
        if (gateway_config_rollback || gateway_schema_rollback) {
            fs::path target = config_path;
            if (gateway_schema_rollback) {
                const auto config = readJsonFile(config_path);
                if (!config) {
                    JsonValue body = sgrn::json::object();
                    body["detail"] = "gateway configuration does not exist or is invalid";
                    co_return typedJson(std::move(body), drogon::k422UnprocessableEntity);
                }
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
            if (existed) {
                std::error_code backup_error;
                fs::copy_file(config_path, config_path.string() + ".bak", fs::copy_options::overwrite_existing, backup_error);
                if (backup_error) {
                    JsonValue body = sgrn::json::object();
                    body["detail"] = "could not back up gateway configuration";
                    co_return typedJson(std::move(body), drogon::k500InternalServerError);
                }
            }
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
        std::error_code backup_error;
        fs::copy_file(schema_path, schema_path.string() + ".bak", fs::copy_options::overwrite_existing, backup_error);
        if (backup_error) {
            JsonValue body = sgrn::json::object();
            body["detail"] = "could not back up gateway schema";
            co_return typedJson(std::move(body), drogon::k500InternalServerError);
        }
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
        for (const auto& [profile_service, svc_action] : actions) {
            const std::string unit = unitFor(profile_service);
            std::vector<std::string> cmd = {"sudo", "-n", "systemctl"};
            if (svc_action == "enable" || svc_action == "disable") {
                cmd.push_back(svc_action);
                cmd.push_back("--now");
            } else {
                cmd.push_back(svc_action);
            }
            cmd.push_back(unit);
            const int rc = runAction(cmd);
            JsonValue item = sgrn::json::object();
            item["service"] = unit;
            item["action"] = svc_action;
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
    std::vector<std::string> cmd = {"sudo", "-n", "systemctl"};
    if (action == "enable" || action == "disable") {
        cmd.push_back(action);
        cmd.push_back("--now");
    } else {
        cmd.push_back(action);
    }
    cmd.push_back(unit);
    const int rc = runAction(cmd);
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
    drogon::app().setUploadPath(envOr("SGRN_PLATFORM_UPLOAD_DIR", "/tmp/sgrn-platform-uploads"));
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
