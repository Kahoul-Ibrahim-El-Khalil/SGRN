// storage-admin-garage-proxy.cpp — Platform-admin-gated reverse proxy to Garage's embedded admin UI (port 3903).
#include "storage-admin-internal.hpp"

#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>

namespace sgrn::datastore::handlers::storage_admin
{

namespace
{

void replaceAll(std::string& t_str, std::string_view t_from, std::string_view t_to) {
    if (t_from.empty())
        return;
    size_t pos = 0;
    while ((pos = t_str.find(t_from, pos)) != std::string::npos) {
        t_str.replace(pos, t_from.size(), t_to);
        pos += t_to.size();
    }
}

std::string rewriteGarageBasePaths(std::string t_body) {
    constexpr std::string_view kPrefix = "/api/v1/admin/garage";
    replaceAll(t_body, "\"/ui/", std::string("\"") + std::string(kPrefix) + "/ui/");
    replaceAll(t_body, "'/ui/", std::string("'") + std::string(kPrefix) + "/ui/");
    replaceAll(t_body, "\"/v1/", std::string("\"") + std::string(kPrefix) + "/v1/");
    replaceAll(t_body, "'/v1/", std::string("'") + std::string(kPrefix) + "/v1/");
    replaceAll(t_body, "\"/v2/", std::string("\"") + std::string(kPrefix) + "/v2/");
    replaceAll(t_body, "'/v2/", std::string("'") + std::string(kPrefix) + "/v2/");
    return t_body;
}

} // namespace

drogon::Task<drogon::HttpResponsePtr> StorageAdminHandler::handleGarageProxy(drogon::HttpRequestPtr tsp_req, std::string t_subpath) {
    if (t_subpath.empty() || t_subpath == "/") {
        drogon::HttpResponsePtr redir = drogon::HttpResponse::newRedirectionResponse("/api/v1/admin/garage/ui/");
        co_return redir;
    }

    const char* env_url = std::getenv("GARAGE_ADMIN_URL");
    const std::string base_url = (env_url && *env_url) ? std::string(env_url) : "http://127.0.0.1:3903";
    const char* env_token = std::getenv("GARAGE_ADMIN_TOKEN");
    const std::string admin_token = (env_token && *env_token) ? std::string(env_token) : "";

    thread_local std::unordered_map<std::string, drogon::HttpClientPtr> t_garage_clients;
    drogon::HttpClientPtr& client = t_garage_clients[base_url];
    if (!client) {
        client = drogon::HttpClient::newHttpClient(base_url, drogon::app().getLoop());
    }
    drogon::HttpRequestPtr up_req = drogon::HttpRequest::newHttpRequest();
    up_req->setMethod(tsp_req->method());

    std::string target_path = t_subpath;
    if (!tsp_req->query().empty()) {
        target_path += "?" + tsp_req->query();
    }
    up_req->setPath(target_path);

    if (!tsp_req->body().empty()) {
        up_req->setBody(std::string(tsp_req->body()));
        const std::string& ct = tsp_req->getHeader("Content-Type");
        if (!ct.empty()) {
            up_req->addHeader("Content-Type", ct);
        }
    }

    // Inject GARAGE_ADMIN_TOKEN strictly on the server-side upstream hop;
    // never forward the browser's SGRN session Cookie/Authorization to Garage.
    if (!admin_token.empty()) {
        up_req->addHeader("Authorization", "Bearer " + admin_token);
    }

    try {
        drogon::HttpResponsePtr up_resp = co_await client->sendRequestCoro(up_req, 15.0);
        if (!up_resp) {
            co_return createTypedResponse(
                BackendErrorResponse{"Garage admin upstream unreachable", drogon::k502BadGateway, "StorageAdmin"});
        }

        drogon::HttpResponsePtr resp = drogon::HttpResponse::newHttpResponse();
        resp->setStatusCode(up_resp->statusCode());

        const std::string ct = up_resp->getHeader("Content-Type");
        if (!ct.empty()) {
            resp->setContentTypeString(ct);
        }

        std::string body(up_resp->body());
        if (ct.find("text/html") != std::string::npos || ct.find("javascript") != std::string::npos ||
            ct.find("text/css") != std::string::npos) {
            body = rewriteGarageBasePaths(std::move(body));
        }
        resp->setBody(std::move(body));
        co_return resp;
    } catch (const std::exception& ex) {
        co_return createTypedResponse(
            BackendErrorResponse{std::string("Garage admin proxy error: ") + ex.what(), drogon::k502BadGateway, "StorageAdmin"});
    }
}

void StorageAdminHandler::registerGarageProxy() {
    drogon::app().registerHandlerViaRegex("^/api/v1/admin/garage(/.*)?$",
        [this](const drogon::HttpRequestPtr& tsp_req, std::function<void(const drogon::HttpResponsePtr&)>&& t_cb, std::string t_subpath) {
            drogon::async_run([this, tsp_req, cb = std::move(t_cb), sub = std::move(t_subpath)]() mutable -> drogon::Task<void> {
                drogon::HttpResponsePtr resp = co_await handleGarageProxy(tsp_req, std::move(sub));
                cb(resp);
            });
        },
        {drogon::Get, drogon::Post, drogon::Put, drogon::Patch, drogon::Delete, drogon::Options, "sgrn::datastore::filters::UserAuthFilter",
            "sgrn::datastore::filters::PlatformAdminFilter"});
}

} // namespace sgrn::datastore::handlers::storage_admin
