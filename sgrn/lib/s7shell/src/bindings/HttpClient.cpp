// =============================================================================
// HttpClient.cpp — outbound HTTP/HTTPS client bindings for AngelScript scripts
//
// Wraps cpp-httplib (OpenSSL-enabled) so s7shell scripts can push telemetry to
// webhooks, REST APIs, MQTT bridges, and cloud endpoints without spawning curl.
//
//   HttpClient@ http = HttpClient("https://telemetry.example.com");
//   http.setBearer(getEnv("API_TOKEN"));
//   http.setTimeout(5000);
//   auto res = http.post("/v1/ingest", "{\"temp\": 42.5}");
//   if (res.ok()) print(res.body());
// =============================================================================

#include <sgrn/s7shell/bindings/registration.hpp>

#include <fmt/format.h>
#include <angelscript.h>
#include <cstdint>
#include <httplib.h>
#include <memory>
#include <mutex>
#include <string>

namespace sgrn::s7shell::bindings
{

using sgrn::s7shell::AngelScriptObject;

namespace
{

enum class HttpVerb { Get, Post, Put, Patch, Delete };

} // namespace

class HttpResponseWrapper : public AngelScriptObject {
public:
    HttpResponseWrapper() = default;

    HttpResponseWrapper(int t_status, std::string t_body, std::string t_error, httplib::Headers t_headers)
        : status_(t_status)
        , body_(std::move(t_body))
        , error_(std::move(t_error))
        , headers_(std::move(t_headers)) {
    }

    int status() const {
        return status_;
    }

    bool ok() const {
        return error_.empty() && status_ >= 200 && status_ < 300;
    }

    std::string body() const {
        return body_;
    }

    std::string error() const {
        return error_;
    }

    bool hasHeader(const std::string& t_name) const {
        return headers_.find(t_name) != headers_.end();
    }

    std::string header(const std::string& t_name) const {
        auto it = headers_.find(t_name);
        return it != headers_.end() ? it->second : std::string{};
    }

private:
    int status_{0};
    std::string body_;
    std::string error_;
    httplib::Headers headers_;
};

class HttpClientWrapper : public AngelScriptObject {
public:
    explicit HttpClientWrapper(const std::string& t_base_url)
        : base_url_(t_base_url)
        , client_(std::make_unique<httplib::Client>(t_base_url)) {
        client_->set_connection_timeout(10, 0);
        client_->set_read_timeout(30, 0);
        client_->set_write_timeout(30, 0);
        client_->set_follow_location(true);
        client_->enable_server_certificate_verification(true);
    }

    bool isValid() const {
        std::lock_guard<std::mutex> lock(mu_);
        return client_ && client_->is_valid();
    }

    std::string baseUrl() const {
        return base_url_;
    }

    std::string lastError() const {
        std::lock_guard<std::mutex> lock(mu_);
        return last_error_;
    }

    void setHeader(const std::string& t_name, const std::string& t_value) {
        std::lock_guard<std::mutex> lock(mu_);
        headers_.erase(t_name);
        headers_.emplace(t_name, t_value);
    }

    void removeHeader(const std::string& t_name) {
        std::lock_guard<std::mutex> lock(mu_);
        headers_.erase(t_name);
    }

    void clearHeaders() {
        std::lock_guard<std::mutex> lock(mu_);
        headers_.clear();
    }

    void setBearer(const std::string& t_token) {
        setHeader("Authorization", "Bearer " + t_token);
    }

    void setTimeout(uint32_t t_timeout_ms) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!client_)
            return;
        const time_t secs = static_cast<time_t>(t_timeout_ms / 1000u);
        const time_t usecs = static_cast<time_t>((t_timeout_ms % 1000u) * 1000u);
        client_->set_connection_timeout(secs, usecs);
        client_->set_read_timeout(secs, usecs);
        client_->set_write_timeout(secs, usecs);
    }

    void setVerifyTls(bool t_verify) {
        std::lock_guard<std::mutex> lock(mu_);
        if (client_)
            client_->enable_server_certificate_verification(t_verify);
    }

    void setCaCert(const std::string& t_ca_path) {
        std::lock_guard<std::mutex> lock(mu_);
        if (client_ && !t_ca_path.empty())
            client_->set_ca_cert_path(t_ca_path);
    }

    void setFollowRedirects(bool t_follow) {
        std::lock_guard<std::mutex> lock(mu_);
        if (client_)
            client_->set_follow_location(t_follow);
    }

    HttpResponseWrapper* get(const std::string& t_path) {
        return perform(HttpVerb::Get, t_path, {}, {});
    }

    HttpResponseWrapper* post(const std::string& t_path, const std::string& t_body, const std::string& t_content_type) {
        return perform(HttpVerb::Post, t_path, t_body, t_content_type);
    }

    HttpResponseWrapper* put(const std::string& t_path, const std::string& t_body, const std::string& t_content_type) {
        return perform(HttpVerb::Put, t_path, t_body, t_content_type);
    }

    HttpResponseWrapper* patch(const std::string& t_path, const std::string& t_body, const std::string& t_content_type) {
        return perform(HttpVerb::Patch, t_path, t_body, t_content_type);
    }

    HttpResponseWrapper* del(const std::string& t_path, const std::string& t_body, const std::string& t_content_type) {
        return perform(HttpVerb::Delete, t_path, t_body, t_content_type);
    }

private:
    HttpResponseWrapper* perform(HttpVerb t_verb, const std::string& t_path, const std::string& t_body, const std::string& t_content_type) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!client_ || !client_->is_valid()) {
            last_error_ = fmt::format("Invalid base URL: {}", base_url_);
            return new HttpResponseWrapper(0, {}, last_error_, {});
        }

        const std::string path = t_path.empty() ? "/" : t_path;
        const std::string ctype = t_content_type.empty() ? "application/json" : t_content_type;

        httplib::Result res;
        switch (t_verb) {
            case HttpVerb::Get:
                res = client_->Get(path, headers_);
                break;
            case HttpVerb::Post:
                res = client_->Post(path, headers_, t_body, ctype);
                break;
            case HttpVerb::Put:
                res = client_->Put(path, headers_, t_body, ctype);
                break;
            case HttpVerb::Patch:
                res = client_->Patch(path, headers_, t_body, ctype);
                break;
            case HttpVerb::Delete:
                res = t_body.empty() ? client_->Delete(path, headers_) : client_->Delete(path, headers_, t_body, ctype);
                break;
        }

        if (!res) {
            last_error_ = httplib::to_string(res.error());
            return new HttpResponseWrapper(0, {}, last_error_, {});
        }

        last_error_.clear();
        return new HttpResponseWrapper(res->status, res->body, {}, res->headers);
    }

    std::string base_url_;
    mutable std::mutex mu_;
    std::unique_ptr<httplib::Client> client_;
    httplib::Headers headers_;
    std::string last_error_;
};

static HttpClientWrapper* HttpClient_Factory(const std::string& t_base_url) {
    if (t_base_url.empty()) {
        if (auto* p_ctx = asGetActiveContext())
            p_ctx->SetException("HttpClient: base URL must not be empty");
        return nullptr;
    }
    auto* p_client = new HttpClientWrapper(t_base_url);
    if (!p_client->isValid()) {
        const std::string err = p_client->lastError();
        p_client->release();
        if (auto* p_ctx = asGetActiveContext())
            p_ctx->SetException(("HttpClient: invalid URL '" + t_base_url + "' (" + err + ")").c_str());
        return nullptr;
    }
    return p_client;
}

Result<void, std::string> registerHttpClientTypes(asIScriptEngine* tp_engine) {
    int r = 0;

    SGRN_AS_TYPE(tp_engine, "HttpResponse");
    SGRN_AS_REFCOUNTED(tp_engine, "HttpResponse", HttpResponseWrapper);
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpResponse", "int status() const", asMETHOD(HttpResponseWrapper, status), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("HttpResponse", "bool ok() const", asMETHOD(HttpResponseWrapper, ok), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpResponse", "string body() const", asMETHOD(HttpResponseWrapper, body), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpResponse", "string error() const", asMETHOD(HttpResponseWrapper, error), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpResponse", "bool hasHeader(const string &in) const", asMETHOD(HttpResponseWrapper, hasHeader), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpResponse", "string header(const string &in) const", asMETHOD(HttpResponseWrapper, header), asCALL_THISCALL));

    SGRN_AS_TYPE(tp_engine, "HttpClient");
    SGRN_AS_REFCOUNTED(tp_engine, "HttpClient", HttpClientWrapper);
    SGRN_AS_REG(tp_engine->RegisterObjectBehaviour(
        "HttpClient", asBEHAVE_FACTORY, "HttpClient@ f(const string &in)", asFUNCTION(HttpClient_Factory), asCALL_CDECL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpClient", "string baseUrl() const", asMETHOD(HttpClientWrapper, baseUrl), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpClient", "string lastError() const", asMETHOD(HttpClientWrapper, lastError), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "void setHeader(const string &in, const string &in)", asMETHOD(HttpClientWrapper, setHeader), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "void removeHeader(const string &in)", asMETHOD(HttpClientWrapper, removeHeader), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpClient", "void clearHeaders()", asMETHOD(HttpClientWrapper, clearHeaders), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "void setBearer(const string &in)", asMETHOD(HttpClientWrapper, setBearer), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("HttpClient", "void setTimeout(uint)", asMETHOD(HttpClientWrapper, setTimeout), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "void setVerifyTls(bool)", asMETHOD(HttpClientWrapper, setVerifyTls), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "void setCaCert(const string &in)", asMETHOD(HttpClientWrapper, setCaCert), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "void setFollowRedirects(bool)", asMETHOD(HttpClientWrapper, setFollowRedirects), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "HttpClient", "HttpResponse@ get(const string &in)", asMETHOD(HttpClientWrapper, get), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("HttpClient",
        "HttpResponse@ post(const string &in, const string &in, const string &in contentType = \"application/json\")",
        asMETHOD(HttpClientWrapper, post), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("HttpClient",
        "HttpResponse@ put(const string &in, const string &in, const string &in contentType = \"application/json\")",
        asMETHOD(HttpClientWrapper, put), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("HttpClient",
        "HttpResponse@ patch(const string &in, const string &in, const string &in contentType = \"application/json\")",
        asMETHOD(HttpClientWrapper, patch), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("HttpClient",
        "HttpResponse@ del(const string &in, const string &in body = \"\", const string &in contentType = \"application/json\")",
        asMETHOD(HttpClientWrapper, del), asCALL_THISCALL));

    return {};
}

} // namespace sgrn::s7shell::bindings
