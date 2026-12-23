#pragma once

#include <drogon/drogon.h>
#include <sgrn/Result.hpp>
#include <sgrn/utils/json-serialization.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace sgrn::platform
{

using JsonValue = sgrn::json::Value;

// Platform wire DTOs are deliberately concrete aggregates. Glaze reflects
// these types directly; only gateway documents use sgrn::json::Value because
// their shape is supplied by the user and cannot be described statically.
struct ErrorResponse {
    std::string detail;
};

struct LivenessResponse {
    std::string status{"ok"};
    std::string service{"platform"};
};

struct ServiceState {
    std::string service;
    std::string state;
};

struct ServiceStatusResponse {
    ServiceState prompt;
    ServiceState semantic_timer;
    ServiceState semantic_worker;
};

struct CapabilityFlag {
    bool enabled{false};
};

struct CapabilityResponse {
    CapabilityFlag prompting;
    CapabilityFlag semantic;
};

struct GatewayServiceStatus {
    ServiceState service;
    std::string config_path;
};

struct OperationStatus {
    std::string id;
    std::string state;
    std::string started_at;
    int completed{0};
    int total{0};
};

struct GatewayConfigRequest {
    JsonValue config;
};

struct GatewaySchemaRequest {
    std::string content;
};

template <typename T>
[[nodiscard]] drogon::HttpResponsePtr createTypedResponse(const T& value, drogon::HttpStatusCode status = drogon::k200OK) {
    const auto encoded = sgrn::json::write(value);
    if (encoded.hasError()) {
        auto response = drogon::HttpResponse::newHttpResponse();
        response->setStatusCode(drogon::k500InternalServerError);
        response->setContentTypeString("application/json");
        response->setBody(R"({"detail":"response serialization failed"})");
        return response;
    }
    auto response = drogon::HttpResponse::newHttpResponse();
    response->setStatusCode(status);
    response->setContentTypeString("application/json");
    response->setBody(encoded.value());
    return response;
}

template <typename T>
[[nodiscard]] sgrn::Result<T, std::string> createTypedRequest(const drogon::HttpRequestPtr& request) {
    if (!request || request->body().empty())
        return sgrn::Result<T, std::string>::Error("empty request body");
    const auto parsed = sgrn::json::read<T>(request->body());
    if (parsed.hasError())
        return sgrn::Result<T, std::string>::Error(parsed.error().what());
    return parsed.value();
}

} // namespace sgrn::platform
