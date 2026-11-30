#include "client-json.hpp"
#include "client-utils.hpp"
#include <sgrn/datastore/client/Client.hpp>
#include <sgrn/datastore/client/StorageClient.hpp>
#include <sgrn/datastore/client/Types.hpp>

#include <sgrn/datastore/wire/auth.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <sgrn/utils/glaze.hpp>
#include <sgrn/utils/mime.hpp>
#include <sgrn/utils/strings.hpp>

#include <algorithm>
#include <cctype>

#include <fmt/chrono.h>
#include <fmt/format.h>
#include <stdexcept>
#include <string>

#include <filesystem>
#include <fstream>

namespace sgrn::datastore::client
{

static constexpr std::string_view kSignInServicePath = "/api/v1/auth/automated-service/signin";
static constexpr std::string_view kSignInUserPath = "/api/v1/auth/user/signin";

DatastoreClient::DatastoreClient(DatastoreClientConfig t_config)
    : config_(std::move(t_config)) {

    http_client_ = std::make_unique<httplib::Client>(config_.backend_url);
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
    http_client_->enable_server_certificate_verification(false);
#endif

    http_client_->set_connection_timeout(std::chrono::seconds(static_cast<long>(config_.storage_timeout_s)));
    http_client_->set_read_timeout(std::chrono::seconds(static_cast<long>(config_.storage_timeout_s)));
    http_client_->set_write_timeout(std::chrono::seconds(static_cast<long>(config_.storage_timeout_s)));
    http_client_->set_keep_alive(true);

    storage_client_ = std::make_unique<StorageClient>(*this);

    if (config_.auth_mode == AuthMode::SessionToken) {
        signInSessionToken();
    } else {
        signIn();
    }

    pool_ = std::make_unique<sgrn::utils::DynamicThreadPool>(2);

    SGRN_INFO("DatastoreClient", "Initialized with backend: {}", config_.backend_url);
}

DatastoreClient::~DatastoreClient() {
    pool_.reset();
}

StorageClient& DatastoreClient::storage() {
    return *storage_client_;
}

// ─── Asynchronous API ────────────────────────────────────────────────────────

void DatastoreClient::uploadFileAsync(const std::string& t_remote_path, const std::string& t_local_path) {
    Task task;
    task.type = TaskType::UploadFile;
    task.identifier = t_remote_path;

    std::ifstream ifs(t_local_path, std::ios::binary);
    if (!ifs) {
        SGRN_ERROR("DatastoreClient", "Failed to open local file for async upload: {}", t_local_path);
        return;
    }
    std::string t_bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    task.data = std::move(t_bytes);

    pool_->post([this, t = std::move(task)] { processTask(t); });
}

// ─── Background Worker ──────────────────────────────────────────────────────

void DatastoreClient::processTask(const Task& t_task) {
    try {
        if (t_task.type == TaskType::UploadFile) {
            doUpload(t_task.identifier, t_task.data);
        }
    } catch (const std::exception& e) {
        SGRN_WARN("DatastoreClient", "Task failed: {}", e.what());
    }
}

// ─── Synchronous Operations (Helpers) ────────────────────────────────────────

sgrn::json::Value DatastoreClient::query(const std::string& t_table, const std::string& t_params) {
    // The table becomes a path segment: accept identifier characters only so a
    // caller cannot inject "../" or extra segments. Empty/invalid -> "files".
    const auto is_ident = [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; };
    const bool valid = !t_table.empty() && std::all_of(t_table.begin(), t_table.end(), is_ident);
    const std::string table = valid ? t_table : std::string{"files"};
    const std::string endpoint = "/api/v1/postgrest/automated-service/storage/" + table;

    std::string url = endpoint + (t_params.empty() ? "" : "?" + t_params);
    return makeRequest("GET", std::move(url));
}

namespace
{

using detail::httpErrorText;
using detail::urlEncodeQueryValue;
using detail::writeCompact;

std::vector<IdNamePair> parseIdNamePairs(const sgrn::json::Value& t_val) {
    std::vector<IdNamePair> out;
    if (!t_val.is_array())
        return out;
    for (const auto& e : t_val.get_array()) {
        if (!e.is_object())
            continue;
        IdNamePair p;
        if (e.contains("id")) {
            const auto& id = e.at("id");
            if (id.is_string())
                p.id = id.get_string();
            else if (id.is_number())
                p.id = std::to_string(id.as<int64_t>());
        }
        if (e.contains("name") && e.at("name").is_string())
            p.name = e.at("name").get_string();
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace

std::vector<IdNamePair> DatastoreClient::listOrganisations() {
    auto r = tryListOrganisations();
    return r.hasError() ? std::vector<IdNamePair>{} : r.value();
}

sgrn::Result<std::vector<IdNamePair>, std::string> DatastoreClient::tryListOrganisations() {
    auto doc = makeRequest("GET", "/api/v1/query/organisations");
    RETURN_ERROR_IF(doc.is_null(), "list organisations failed: empty response");
    return parseIdNamePairs(doc);
}

std::vector<IdNamePair> DatastoreClient::listDomains() {
    auto r = tryListDomains();
    return r.hasError() ? std::vector<IdNamePair>{} : r.value();
}

sgrn::Result<std::vector<IdNamePair>, std::string> DatastoreClient::tryListDomains() {
    auto doc = makeRequest("GET", "/api/v1/domains");
    RETURN_ERROR_IF(doc.is_null(), "list domains failed: empty response (check session)");
    return parseIdNamePairs(doc);
}

namespace
{

std::string strField(const sgrn::json::Value& t_obj, std::string_view t_key) {
    return (t_obj.is_object() && t_obj.contains(t_key) && t_obj.at(t_key).is_string()) ? t_obj.at(t_key).get_string() : std::string{};
}

// Integer-or-string id tolerant parse (generated CRUD rows stringify ids).
int64_t parseIntField(const sgrn::json::Value& t_val) {
    if (t_val.is_number())
        return t_val.as<int64_t>();
    if (t_val.is_string()) {
        try {
            size_t pos = 0;
            const long long v = std::stoll(t_val.get_string(), &pos);
            if (pos == t_val.get_string().size())
                return static_cast<int64_t>(v);
        } catch (...) {
        }
    }
    return 0;
}

sgrn::Result<sgrn::json::Value, std::string> postJson(DatastoreClient& t_client, const std::string& t_endpoint, const std::string& t_body) {
    auto doc = t_client.makeRequest("POST", t_endpoint, t_body);
    RETURN_ERROR_IF(doc.is_null(), "request failed: empty response from " + t_endpoint);
    return doc;
}

bool responseOk(const sgrn::json::Value& t_doc) {
    return t_doc.is_object() && (!t_doc.contains("success") || (t_doc.at("success").is_boolean() && t_doc.at("success").get_boolean())) &&
           !t_doc.contains("error");
}

std::string responseMessage(const sgrn::json::Value& t_doc, const std::string& t_fallback) {
    if (t_doc.is_object()) {
        if (t_doc.contains("message") && t_doc.at("message").is_string())
            return t_doc.at("message").get_string();
        if (t_doc.contains("error") && t_doc.at("error").is_string())
            return t_doc.at("error").get_string();
    }
    return t_fallback;
}

} // namespace

sgrn::Result<std::vector<IdNamePair>, std::string> DatastoreClient::tryListStatuses(const std::string& t_organisation) {
    auto doc = makeRequest("GET", "/api/v1/query/statuses?organisation=" + urlEncodeQueryValue(t_organisation));
    RETURN_ERROR_IF(doc.is_null(), "list statuses failed: empty response");
    return parseIdNamePairs(doc);
}

sgrn::Result<std::vector<AdminUserEntry>, std::string> DatastoreClient::tryListUsers() {
    auto doc = makeRequest("GET", "/api/v1/admin/users");
    RETURN_ERROR_IF(doc.is_null(), "list users failed: empty response (admin only?)");
    RETURN_ERROR_IF(!doc.is_array(), "list users failed: unexpected response shape");
    std::vector<AdminUserEntry> out;
    for (const auto& e : doc.get_array()) {
        if (!e.is_object())
            continue;
        AdminUserEntry u;
        u.id = e.contains("id") && e.at("id").is_number() ? e.at("id").as<int64_t>() : 0;
        u.email = strField(e, "email");
        u.first_name = strField(e, "first_name");
        u.family_name = strField(e, "family_name");
        u.domain = strField(e, "domain");
        u.status = strField(e, "status");
        out.push_back(std::move(u));
    }
    return out;
}

sgrn::Result<std::string, std::string> DatastoreClient::registerUser(const NewUser& t_user) {
    detail::NewUserJson body;
    body.first_name = t_user.first_name;
    body.family_name = t_user.family_name;
    body.email = t_user.email;
    body.password = t_user.password;
    body.phone_number = t_user.phone_number;
    body.organisation = t_user.organisation;
    body.status = t_user.status;
    body.domain = t_user.domain;
    auto r = postJson(*this, "/api/v1/admin/users/register", sgrn::json::write(body).value_or(std::string{}));
    IF_ERROR_PROPAGATE(r);
    RETURN_ERROR_IF(!responseOk(r.value()), responseMessage(r.value(), "registration failed"));
    return responseMessage(r.value(), "registered");
}

sgrn::Result<std::vector<ServiceEntry>, std::string> DatastoreClient::tryListServices() {
    auto doc = makeRequest("GET", "/api/v1/automated-services");
    RETURN_ERROR_IF(doc.is_null(), "list services failed: empty response (admin only?)");
    RETURN_ERROR_IF(!doc.is_array(), "list services failed: unexpected response shape");
    std::vector<ServiceEntry> out;
    for (const auto& e : doc.get_array()) {
        if (!e.is_object())
            continue;
        // Generated CRUD rows carry every value as a string and expose no
        // computed columns: accept numeric-or-string ids and derive
        // is_active from status here.
        ServiceEntry s;
        s.id = e.contains("id") ? parseIntField(e.at("id")) : 0;
        s.name = strField(e, "name");
        s.token = strField(e, "token");
        s.is_active = strField(e, "status") == "active";
        s.domain = strField(e, "domain");
        s.created_at = strField(e, "created_at");
        out.push_back(std::move(s));
    }
    return out;
}

sgrn::Result<ServiceCredentials, std::string> DatastoreClient::registerService(const NewService& t_service) {
    detail::ServiceRegistrationJson body;
    body.name = t_service.name;
    body.organisation = t_service.organisation;
    body.domain = t_service.domain;
    if (!t_service.kind.empty()) {
        body.metadata.kind = t_service.kind;
    }
    auto r = postJson(*this, "/api/v1/admin/automated-services/register", sgrn::json::writeOmitNull(body).value_or(std::string{}));
    IF_ERROR_PROPAGATE(r);
    RETURN_ERROR_IF(!responseOk(r.value()), responseMessage(r.value(), "registration failed"));
    ServiceCredentials creds;
    creds.message = responseMessage(r.value(), "registered");
    creds.token = strField(r.value(), "token");
    creds.token_secret = strField(r.value(), "token_secret");
    return creds;
}

sgrn::Result<ServiceCredentials, std::string> DatastoreClient::rotateServiceToken(int64_t t_service_id) {
    detail::RotateServiceTokenJson body;
    body.automated_service_id = t_service_id;
    auto r = postJson(*this, "/api/v1/admin/automated-services/rotate-token", sgrn::json::write(body).value_or(std::string{}));
    IF_ERROR_PROPAGATE(r);
    RETURN_ERROR_IF(!responseOk(r.value()), responseMessage(r.value(), "rotation failed"));
    ServiceCredentials creds;
    creds.message = responseMessage(r.value(), "rotated");
    creds.token = strField(r.value(), "token");
    creds.token_secret = strField(r.value(), "token_secret");
    return creds;
}

bool DatastoreClient::signOut() {
    const std::string path =
        (config_.auth_mode == AuthMode::UserPassword) ? "/api/v1/auth/user/signout" : "/api/v1/auth/automated-service/signout";
    auto doc = makeRequest("POST", path);
    if (doc.is_null())
        return false;
    clearSessionToken();
    return true;
}

sgrn::Result<std::string, std::string> DatastoreClient::updatePassword(
    const std::string& t_old_password, const std::string& t_new_password) {
    detail::PasswordUpdateJson body;
    body.old_password = t_old_password;
    body.new_password = t_new_password;
    auto r = postJson(*this, "/api/v1/auth/user/password", sgrn::json::write(body).value_or(std::string{}));
    IF_ERROR_PROPAGATE(r);
    RETURN_ERROR_IF(!responseOk(r.value()), responseMessage(r.value(), "password update failed"));
    return responseMessage(r.value(), "password updated");
}

sgrn::Result<std::string, std::string> DatastoreClient::userInfoJson() {
    auto doc = makeRequest("GET", "/api/v1/query/user/info");
    RETURN_ERROR_IF(doc.is_null(), "user info failed: empty response");
    return writeCompact(doc);
}

sgrn::Result<std::string, std::string> DatastoreClient::storageStatsJson() {
    auto doc = makeRequest("GET", "/api/v1/storage/stats");

    RETURN_ERROR_IF(doc.is_null(), "stats failed: empty response");

    return writeCompact(doc);
}

sgrn::Result<std::string, std::string> DatastoreClient::storageConstraintsJson() {
    auto doc = makeRequest("GET", "/api/v1/storage/info");
    RETURN_ERROR_IF(doc.is_null(), "constraints failed: empty response");
    return writeCompact(doc);
}

sgrn::Result<std::string, std::string> DatastoreClient::storageAdminOverviewJson(uint32_t t_max_pages) {
    auto doc = makeRequest("GET", "/api/v1/admin/storage/overview?max_pages=" + std::to_string(t_max_pages));
    RETURN_ERROR_IF(doc.is_null(), "storage overview failed: empty response");
    return writeCompact(doc);
}

sgrn::Result<std::string, std::string> DatastoreClient::storageAdminOrphansJson(
    const std::string& t_bucket, const std::string& t_prefix, uint32_t t_limit, uint32_t t_max_pages) {
    std::string url = "/api/v1/admin/storage/orphans?limit=" + std::to_string(t_limit) + "&max_pages=" + std::to_string(t_max_pages);
    if (!t_bucket.empty())
        url += "&bucket=" + urlEncodeQueryValue(t_bucket);
    if (!t_prefix.empty())
        url += "&prefix=" + urlEncodeQueryValue(t_prefix);
    auto doc = makeRequest("GET", url);
    RETURN_ERROR_IF(doc.is_null(), "storage orphans failed: empty response");
    return writeCompact(doc);
}

sgrn::Result<std::string, std::string> DatastoreClient::storageAdminPurgeOrphansJson(
    const std::string& t_bucket, const std::vector<std::string>& t_keys, const std::string& t_prefix, bool t_dry_run, uint32_t t_limit) {
    detail::PurgeOrphansJson body;
    if (!t_bucket.empty())
        body.bucket = t_bucket;
    if (!t_keys.empty())
        body.keys = t_keys;
    if (!t_prefix.empty())
        body.prefix = t_prefix;
    body.dry_run = t_dry_run;
    body.limit = t_limit;
    auto doc = makeRequest("POST", "/api/v1/admin/storage/orphans/purge", sgrn::json::writeOmitNull(body).value_or(std::string{}));
    RETURN_ERROR_IF(doc.is_null(), "storage purge failed: empty response");
    return writeCompact(doc);
}

sgrn::Result<std::string, std::string> DatastoreClient::storageAdminSearchJson(
    const std::string& t_bucket, const std::string& t_key, const std::string& t_prefix, uint32_t t_limit) {
    std::string url = "/api/v1/admin/storage/search?limit=" + std::to_string(t_limit);
    if (!t_bucket.empty())
        url += "&bucket=" + urlEncodeQueryValue(t_bucket);
    if (!t_key.empty())
        url += "&key=" + urlEncodeQueryValue(t_key);
    else if (!t_prefix.empty())
        url += "&prefix=" + urlEncodeQueryValue(t_prefix);
    auto doc = makeRequest("GET", url);
    RETURN_ERROR_IF(doc.is_null(), "storage search failed: empty response");
    return writeCompact(doc);
}

namespace
{

// Parse a raw admin-storage JSON body into a dynamic value.
sgrn::Result<sgrn::json::Value, std::string> parseAdminStorageJson(sgrn::Result<std::string, std::string> t_raw, const char* t_what) {
    IF_ERROR_PROPAGATE(t_raw);
    auto parsed = sgrn::json::parseValue(t_raw.value());
    RETURN_ERROR_IF(parsed.hasError(), std::string(t_what) + ": invalid JSON response");
    return parsed.value();
}

} // namespace

sgrn::Result<std::vector<StorageBucketCensus>, std::string> DatastoreClient::tryStorageAdminOverview(uint32_t t_max_pages) {
    auto w_res = makeTypedRequest<sgrn::datastore::storage::StorageOverview>(
        "GET", "/api/v1/admin/storage/overview?max_pages=" + std::to_string(t_max_pages));
    IF_ERROR_PROPAGATE(w_res);
    return std::move(w_res).value().buckets;
}

sgrn::Result<StorageOrphansReport, std::string> DatastoreClient::tryStorageAdminOrphans(
    const std::string& t_bucket, const std::string& t_prefix, uint32_t t_limit, uint32_t t_max_pages) {
    std::string url = "/api/v1/admin/storage/orphans?limit=" + std::to_string(t_limit) + "&max_pages=" + std::to_string(t_max_pages);
    if (!t_bucket.empty())
        url += "&bucket=" + urlEncodeQueryValue(t_bucket);
    if (!t_prefix.empty())
        url += "&prefix=" + urlEncodeQueryValue(t_prefix);
    return makeTypedRequest<StorageOrphansReport>("GET", url);
}

// Purge: dry-run and real responses have different shapes.
// dry run : {"would_delete":[{"key":..}], "would_delete_count":N, "skipped":[{key,reason}]}
// real    : {"deleted":["k"], "errors":[<S3 error objects>], "skipped":[...]}
// The old mirror expected would_delete as strings and errors as strings, so every
// dry run (and every purge with S3 errors) failed with "unexpected response shape".
sgrn::Result<StoragePurgeResult, std::string> DatastoreClient::tryStorageAdminPurge(
    const std::string& t_bucket, const std::vector<std::string>& t_keys, const std::string& t_prefix, bool t_dry_run, uint32_t t_limit) {
    auto doc_res = parseAdminStorageJson(storageAdminPurgeOrphansJson(t_bucket, t_keys, t_prefix, t_dry_run, t_limit), "storage purge");
    IF_ERROR_PROPAGATE(doc_res);
    const sgrn::json::Value& doc = doc_res.value();

    const bool is_dry_run_shape = doc.is_object() && doc.contains("would_delete");
    if (is_dry_run_shape) {
        auto w_res = sgrn::json::readFromValue<detail::PurgeDryRunJson>(doc);
        RETURN_ERROR_IF(w_res.hasError(), "storage purge: unexpected dry-run response shape");
        return detail::purgeResultFromJson(w_res.value());
    }
    auto w_res = sgrn::json::readFromValue<detail::PurgeResponseJson>(doc);
    RETURN_ERROR_IF(w_res.hasError(), "storage purge: unexpected response shape");
    return detail::purgeResultFromJson(w_res.value());
}

bool DatastoreClient::signIn() {
    switch (config_.auth_mode) {
        case AuthMode::AutomatedService:
            return signInAutomatedService();
        case AuthMode::UserPassword:
            return signInUser();
        case AuthMode::SessionToken:
            return signInSessionToken();
        default:
            return false;
    }
}

bool DatastoreClient::signInAutomatedService() {
    auto public_token = sgrn::datastore::client::detail::effectivePublicToken(config_);
    auto private_token = sgrn::datastore::client::detail::effectivePrivateToken(config_);

    if (public_token.empty() || private_token.empty())
        return false;

    sgrn::datastore::auth::ServiceSignInRequest body;
    body.token = std::string(public_token);
    body.secret = std::string(private_token);

    try {
        auto encoded = sgrn::wire::encode(body, sgrn::wire::Format::Beve);
        if (encoded.hasError())
            return false;

        httplib::Headers headers;
        headers.emplace("Accept", "application/x-beve, application/json");
        auto res = http_client_->Post(std::string(kSignInServicePath), headers, encoded.value(), std::string(sgrn::wire::kBeveContentType));
        if (!res) {
            SGRN_ERROR("DatastoreClient", "Sign-in failed: No response from backend (check URL/Connectivity)");
            return false;
        }
        if (res->status != 200) {
            SGRN_ERROR("DatastoreClient", "Sign-in failed with status {}: {}", res->status, res->body);
            return false;
        }

        auto decoded = sgrn::wire::decode<sgrn::datastore::auth::ServiceSignInResponse>(res->body, res->get_header_value("Content-Type"));
        if (!decoded.hasError() && !decoded.value().token.empty()) {
            setSessionToken(std::move(decoded).value().token);
            return true;
        }
        // Last resort: dynamic JSON token extraction (historical behavior).
        auto root_res = sgrn::json::parseValue(res->body);
        if (!root_res.hasError() && root_res.value().is_object() && root_res.value().contains("token") &&
            root_res.value().at("token").is_string()) {
            setSessionToken(root_res.value().at("token").get_string());
            return true;
        }
    } catch (const std::exception& e) {
        SGRN_ERROR("DatastoreClient", "Sign-in exception: {}", e.what());
    }
    return false;
}

bool DatastoreClient::signInUser() {
    if (config_.email.empty() || config_.password.empty())
        return false;

    sgrn::datastore::auth::SignInRequest body;
    body.email = config_.email;
    body.password = config_.password;

    try {
        auto encoded = sgrn::wire::encode(body, sgrn::wire::Format::Beve);
        if (encoded.hasError())
            return false;

        httplib::Headers headers;
        headers.emplace("Accept", "application/x-beve, application/json");
        auto res = http_client_->Post(std::string(kSignInUserPath), headers, encoded.value(), std::string(sgrn::wire::kBeveContentType));
        if (!res || res->status != 200) {
            return false;
        }

        auto decoded = sgrn::wire::decode<sgrn::datastore::auth::UserSignInResponse>(res->body, res->get_header_value("Content-Type"));
        if (!decoded.hasError() && !decoded.value().token.empty()) {
            setSessionToken(std::move(decoded).value().token);
            return true;
        }
        // Last resort: dynamic JSON token extraction (historical behavior).
        auto root_res = sgrn::json::parseValue(res->body);
        if (!root_res.hasError() && root_res.value().is_object() && root_res.value().contains("token") &&
            root_res.value().at("token").is_string()) {
            setSessionToken(root_res.value().at("token").get_string());
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool DatastoreClient::signInSessionToken() {
    if (config_.session_token.empty())
        return false;
    setSessionToken(config_.session_token);
    return true;
}

bool DatastoreClient::hasSessionToken() const {
    std::lock_guard<std::mutex> lock(session_token_mu_);
    return !session_token_.empty();
}

std::string DatastoreClient::getSessionToken() const {
    std::lock_guard<std::mutex> lock(session_token_mu_);
    return session_token_;
}

void DatastoreClient::setSessionToken(std::string t_token) {
    std::lock_guard<std::mutex> lock(session_token_mu_);
    session_token_ = std::move(t_token);
}

void DatastoreClient::clearSessionToken() {
    std::lock_guard<std::mutex> lock(session_token_mu_);
    session_token_.clear();
}

sgrn::json::Value DatastoreClient::makeRequest(const std::string& t_method, const std::string& t_url, const std::string& body) {
    return makeRequest(t_method, t_url, body, "application/json");
}

sgrn::json::Value DatastoreClient::makeRequest(
    const std::string& t_method, const std::string& t_url, const std::string& body, const std::string& t_content_type) {
    if (!hasSessionToken())
        signIn();

    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());
    headers.emplace("Accept", "application/json");
    // The generic makeRequest path keeps JSON because glz::generic_i64 (the
    // dynamic Value type) is JSON-only and cannot round-trip through BEVE.
    // Typed callers that use readBeve<T> / readMsgpack<T> set their own Accept
    // header through makeTypedRequest (below).

    httplib::Result res;
    if (t_method == "GET")
        res = http_client_->Get(t_url, headers);
    else if (t_method == "POST")
        res = http_client_->Post(t_url, headers, body, t_content_type);
    else if (t_method == "PATCH")
        res = http_client_->Patch(t_url, headers, body, t_content_type);
    else if (t_method == "DELETE")
        res = http_client_->Delete(t_url, headers);

    if (res && (res->status == 401 || res->status == 403) && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            if (t_method == "GET")
                res = http_client_->Get(t_url, headers);
            else if (t_method == "POST")
                res = http_client_->Post(t_url, headers, body, t_content_type);
            else if (t_method == "PATCH")
                res = http_client_->Patch(t_url, headers, body, t_content_type);
            else if (t_method == "DELETE")
                res = http_client_->Delete(t_url, headers);
        } else {
            SGRN_WARN("DatastoreClient", "Re-auth failed — aborting retry for {} {}", t_method, t_url);
            return sgrn::json::Value{}; // null sentinel
        }
    }

    if (res) {
        if (res->status >= 400) {
            // Error bodies are always JSON (server never sends binary errors)
            SGRN_ERROR("DatastoreClient", "Request failed: {} {} -> status {}, body: {}", t_method, t_url, res->status, res->body);
        }
        auto root_res = sgrn::json::parseValue(res->body);
        if (!root_res.hasError())
            return root_res.value();
    } else {
        SGRN_ERROR("DatastoreClient", "Request failed: {} {} -> No response", t_method, t_url);
    }
    return sgrn::json::Value{}; // null sentinel
}

} // namespace sgrn::datastore::client
