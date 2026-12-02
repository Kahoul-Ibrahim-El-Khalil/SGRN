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

using detail::httpErrorText;
using detail::urlEncodeQueryValue;
using detail::writeCompact;

DatastoreClient::UploadResult DatastoreClient::doUpload(const std::string& t_remote_path, std::string t_bytes, StorageScope t_scope) {
    UploadResult res;
    if (!hasSessionToken())
        signIn();

    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;

    const std::string scope_str = sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    const std::string endpoint = sgrn::datastore::client::detail::resolveStoragePath(config_) +
                                 "?path=" + urlEncodeQueryValue(t_remote_path) + "&scope=" + scope_str;
    httplib::UploadFormDataItems items;
    items.push_back({"file", t_bytes, std::filesystem::path(t_remote_path).filename().string(), "application/octet-stream"});
    items.push_back({"path", t_remote_path, "", ""});
    items.push_back({"scope", scope_str, "", ""});

    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());
    headers.emplace("Accept", "application/json");

    httplib::Result res_http = http_client_->Post(endpoint, headers, items);

    if (res_http && res_http->status == 401 && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            res_http = http_client_->Post(endpoint, headers, items);
        }
    }

    if (res_http) {
        res.ok = (res_http->status == 200 || res_http->status == 201);
        res.http_status = res_http->status;
        if (res.ok) {
            Result<sgrn::json::Value, sgrn::json::JsonError> root_res = sgrn::json::parseValue(res_http->body);
            if (!root_res.hasError()) {
                const sgrn::json::Value& root = root_res.value();
                if (root.is_object() && root.contains("id") && root.at("id").is_number()) {
                    res.file_id = root.at("id").as<int64_t>();
                }
                if (root.is_object() && root.contains("key") && root.at("key").is_string()) {
                    res.key = root.at("key").get_string();
                }
            }
        } else {
            res.message = httpErrorText(res_http->status, res_http->body);
            SGRN_ERROR("DatastoreClient", "Upload failed: {} -> status {}, body: {}", endpoint, res.http_status, res.message);
        }
    } else {
        res.message = "no response from server";
        SGRN_ERROR("DatastoreClient", "Upload failed: {} -> No response", endpoint);
    }
    return res;
}

DatastoreClient::DownloadResult DatastoreClient::doDownload(const std::string& t_remote_path, StorageScope t_scope) {
    return doDownloadRange(t_remote_path, 0, -1, t_scope);
}

DatastoreClient::DownloadResult DatastoreClient::doDownloadRange(
    const std::string& t_remote_path, int64_t t_offset, int64_t t_length, StorageScope t_scope) {
    DownloadResult res;
    const bool is_range = (t_length > 0);
    if (t_offset < 0 || (t_length == 0)) {
        res.message = "Invalid byte range";
        return res;
    }
    if (!hasSessionToken())
        signIn();

    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;

    std::string endpoint = sgrn::datastore::client::detail::resolveStoragePath(config_) + "?path=" + urlEncodeQueryValue(t_remote_path) +
                           "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());
    if (is_range) {
        headers.emplace("Range", fmt::format("bytes={}-{}", t_offset, t_offset + t_length - 1));
    }

    httplib::Result res_http = http_client_->Get(endpoint, headers);

    if (res_http && res_http->status == 401 && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            res_http = http_client_->Get(endpoint, headers);
        }
    }

    if (res_http) {
        res.ok = is_range ? (res_http->status == 206 || res_http->status == 200) : (res_http->status == 200);
        res.http_status = res_http->status;
        if (res.ok) {
            res.bytes = std::move(res_http->body);
            if (res_http->has_header("Content-Type"))
                res.content_type = res_http->get_header_value("Content-Type");

            if (!is_range) {
                const bool ends_with_zst = (t_remote_path.size() >= 4 && t_remote_path.rfind(".zst") == t_remote_path.size() - 4);
                const bool is_zstd_payload =
                    (res.content_type == "application/zstd") ||
                    (res_http->has_header("X-Compressed") && res_http->get_header_value("X-Compressed") == "true") ||
                    (res.bytes.size() >= 4 && static_cast<unsigned char>(res.bytes[0]) == 0x28 &&
                        static_cast<unsigned char>(res.bytes[1]) == 0xB5 && static_cast<unsigned char>(res.bytes[2]) == 0x2F &&
                        static_cast<unsigned char>(res.bytes[3]) == 0xFD);

                if (is_zstd_payload && !ends_with_zst) {
                    Result<std::string> dec_res = sgrn::utils::decompressStringZstd(res.bytes);
                    if (!dec_res.hasError()) {
                        res.bytes = std::move(dec_res.value());
                    } else {
                        SGRN_WARN(
                            "DatastoreClient", "Failed client-side transparent decompression for '{}': {}", t_remote_path, dec_res.error());
                    }
                }
            }
        } else {
            res.message = httpErrorText(res_http->status, res_http->body);
        }
    } else {
        res.message = "no response from server";
    }
    return res;
}

DatastoreClient::DownloadResult DatastoreClient::doDownloadDriveZip(const std::string& t_path, StorageScope t_scope) {
    DownloadResult res;
    if (!hasSessionToken())
        signIn();

    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;
    std::string endpoint = sgrn::datastore::client::detail::resolveDriveBase(config_) + "/zip?path=" + urlEncodeQueryValue(t_path) +
                           "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);

    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());

    httplib::Result res_http = http_client_->Get(endpoint, headers);

    if (res_http && res_http->status == 401 && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            res_http = http_client_->Get(endpoint, headers);
        }
    }

    if (res_http) {
        res.ok = (res_http->status == 200);
        res.http_status = res_http->status;
        if (res.ok) {
            res.bytes = res_http->body;
        } else {
            res.message = httpErrorText(res_http->status, res_http->body);
        }
    } else {
        res.message = "no response from server";
    }
    return res;
}

DriveListing DatastoreClient::listDrive(const std::string& t_path, StorageScope t_scope) {
    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;
    std::string endpoint = sgrn::datastore::client::detail::resolveDriveBase(config_) + "/list?path=" + t_path +
                           "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    Result<DriveListing, std::string> w_res = makeTypedRequest<DriveListing>("GET", endpoint);
    if (w_res.hasError()) {
        SGRN_WARN("DatastoreClient", "list '{}' failed: {}", t_path, w_res.error());
        return {};
    }
    return std::move(w_res).value();
}

Result<DriveListing, std::string> DatastoreClient::tryListDrive(const std::string& t_path, StorageScope t_scope) {
    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;
    std::string endpoint = sgrn::datastore::client::detail::resolveDriveBase(config_) + "/list?path=" + t_path +
                           "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    return makeTypedRequest<DriveListing>("GET", endpoint);
}

bool DatastoreClient::createDriveDirectory(const std::string& t_path, StorageScope t_scope) {
    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;
    std::string endpoint = sgrn::datastore::client::detail::resolveDriveBase(config_) + "/mkdir?path=" + t_path +
                           "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    return !makeRequest("POST", endpoint).is_null();
}

bool DatastoreClient::moveDriveItem(
    int64_t t_id, DriveItemType t_type, const std::string& t_new_name, std::optional<int64_t> t_target_parent_id, StorageScope t_scope) {
    detail::MoveDriveItemJson body;
    if (!t_new_name.empty()) {
        body.new_name = t_new_name;
    }
    if (t_target_parent_id.has_value()) {
        body.parent_id = *t_target_parent_id;
    }

    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;
    std::string endpoint = sgrn::datastore::client::detail::resolveDriveBase(config_) +
                           "/move?type=" + sgrn::datastore::client::detail::driveItemTypeToString(t_type) + "&id=" + std::to_string(t_id) +
                           "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    return !makeRequest("PATCH", endpoint, sgrn::json::writeOmitNull(body).value_or(std::string{})).is_null();
}

Result<bool, std::string> DatastoreClient::copyDriveItem(int64_t t_source_id, const std::string& t_new_name,
    std::optional<int64_t> t_target_parent_id, const std::string& t_target_domain, std::optional<int32_t> t_version, DriveItemType t_type,
    bool t_recursive) {
    detail::CopyDriveItemJson body;
    body.source_id = t_source_id;
    body.type = sgrn::datastore::client::detail::driveItemTypeToString(t_type);
    body.recursive = t_recursive;
    if (!t_new_name.empty()) {
        body.new_name = t_new_name;
    }
    if (t_target_parent_id.has_value()) {
        body.target_parent_id = t_target_parent_id.value();
    }
    if (!t_target_domain.empty()) {
        body.target_domain = t_target_domain;
    }
    if (t_version.has_value()) {
        body.version = t_version.value();
    }

    sgrn::json::Value doc = makeRequest("POST", "/api/v1/storage/drive/copy", sgrn::json::writeOmitNull(body).value_or(std::string{}));
    RETURN_ERROR_IF(doc.is_null(), "copy failed: empty response");
    RETURN_ERROR_IF(doc.is_object() && doc.contains("error"),
        doc.is_object() && doc.at("error").is_string() ? doc.at("error").get_string() : "copy failed");
    return true;
}

bool DatastoreClient::deleteDriveItem(int64_t t_id, DriveItemType t_type, StorageScope t_scope) {
    const StorageScope actual_scope =
        (t_scope == StorageScope::Auto)
            ? (config_.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices)
            : t_scope;
    std::string endpoint = sgrn::datastore::client::detail::resolveDriveBase(config_) +
                           "/delete?type=" + sgrn::datastore::client::detail::driveItemTypeToString(t_type) +
                           "&id=" + std::to_string(t_id) + "&scope=" + sgrn::datastore::client::detail::storageScopeToString(actual_scope);
    return !makeRequest("DELETE", endpoint).is_null();
}

// ── Resumable upload session management ──────────────────────────────────────

Result<DatastoreClient::ResumableUploadSession, std::string> DatastoreClient::initUploadSession(const std::string& t_filename,
    const std::string& t_target_path, int64_t t_total_size, int64_t t_chunk_size, const std::string& t_mime_type, bool t_encrypt) {
    detail::UploadInitJson body;
    body.filename = t_filename;
    body.target_path = t_target_path;
    body.mime_type = t_mime_type;
    body.total_size = t_total_size;
    body.chunk_size = t_chunk_size;
    body.encrypt = t_encrypt;
    sgrn::json::Value doc = makeRequest("POST", "/api/v1/storage/upload/init", sgrn::json::write(body).value_or(std::string{}));
    RETURN_ERROR_IF(doc.is_null(), "init upload session failed: empty response");
    RETURN_ERROR_IF(doc.is_object() && doc.contains("error"),
        doc.is_object() && doc.at("error").is_string() ? doc.at("error").get_string() : "server error");
    Result<detail::ResumableUploadSessionJson, sgrn::json::JsonError> w_res =
        sgrn::json::readFromValue<detail::ResumableUploadSessionJson>(doc);
    RETURN_ERROR_IF(w_res.hasError(), "init upload session failed: unexpected response shape");
    return detail::sessionFromJson(w_res.value());
}

Result<bool, std::string> DatastoreClient::uploadChunk(
    const std::string& t_upload_id, int32_t t_chunk_index, const char* t_data, size_t t_size) {
    if (!hasSessionToken())
        signIn();

    const std::string endpoint =
        "/api/v1/storage/upload/chunk?upload_id=" + urlEncodeQueryValue(t_upload_id) + "&chunk_index=" + std::to_string(t_chunk_index);
    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());
    headers.emplace("Accept", "application/json");
    std::string payload(t_data, t_size);

    httplib::Result res = http_client_->Put(endpoint, headers, payload, "application/octet-stream");

    if (res && res->status == 401 && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            res = http_client_->Put(endpoint, headers, payload, "application/octet-stream");
        }
    }

    RETURN_ERROR_IF(!res, "chunk upload failed: no response");
    RETURN_ERROR_IF(res->status < 200 || res->status >= 300, httpErrorText(res->status, res->body));
    return true;
}

Result<DatastoreClient::ResumableUploadStatus, std::string> DatastoreClient::getUploadStatus(const std::string& t_upload_id) {
    sgrn::json::Value doc = makeRequest("GET", "/api/v1/storage/upload/status?upload_id=" + urlEncodeQueryValue(t_upload_id));
    RETURN_ERROR_IF(doc.is_null(), "get upload status failed: empty response");
    RETURN_ERROR_IF(doc.is_object() && doc.contains("error"),
        doc.is_object() && doc.at("error").is_string() ? doc.at("error").get_string() : "server error");
    Result<detail::ResumableUploadStatusJson, sgrn::json::JsonError> w_res =
        sgrn::json::readFromValue<detail::ResumableUploadStatusJson>(doc);
    RETURN_ERROR_IF(w_res.hasError(), "get upload status failed: unexpected response shape");
    return detail::uploadStatusFromJson(w_res.value());
}

Result<std::string, std::string> DatastoreClient::completeUploadSession(const std::string& t_upload_id) {
    detail::UploadIdJson body;
    body.upload_id = t_upload_id;
    sgrn::json::Value doc = makeRequest("POST", "/api/v1/storage/upload/complete", sgrn::json::write(body).value_or(std::string{}));
    RETURN_ERROR_IF(doc.is_null(), "complete upload failed: empty response");
    RETURN_ERROR_IF(doc.is_object() && doc.contains("error"),
        doc.is_object() && doc.at("error").is_string() ? doc.at("error").get_string() : "server error");
    if (doc.is_object() && doc.contains("message") && doc.at("message").is_string())
        return doc.at("message").get_string();
    return std::string("Upload completed");
}

Result<std::string, std::string> DatastoreClient::abortUploadSession(const std::string& t_upload_id) {
    sgrn::json::Value doc = makeRequest("DELETE", "/api/v1/storage/upload/abort?upload_id=" + urlEncodeQueryValue(t_upload_id));
    RETURN_ERROR_IF(doc.is_null(), "abort upload failed: empty response");
    RETURN_ERROR_IF(doc.is_object() && doc.contains("error"),
        doc.is_object() && doc.at("error").is_string() ? doc.at("error").get_string() : "server error");
    if (doc.is_object() && doc.contains("message") && doc.at("message").is_string())
        return doc.at("message").get_string();
    return std::string("Upload aborted");
}

// ── Live session listing ─────────────────────────────────────────────────────

Result<std::string, std::string> DatastoreClient::listActiveSessionsJson() {
    sgrn::json::Value doc = makeRequest("GET", "/api/v1/admin/metaprobe/sessions");
    RETURN_ERROR_IF(doc.is_null(), "list sessions failed: empty response");
    return writeCompact(doc);
}

// ── Webhook management ───────────────────────────────────────────────────────

Result<std::string, std::string> DatastoreClient::listWebhooksJson() {
    sgrn::json::Value doc = makeRequest("GET", "/api/v1/admin/webhooks");
    RETURN_ERROR_IF(doc.is_null(), "list webhooks failed: empty response");
    return writeCompact(doc);
}

Result<std::vector<sgrn::datastore::admin::ActiveSession>, std::string> DatastoreClient::tryListActiveSessions() {
    Result<std::vector<sgrn::datastore::admin::ActiveSession>, std::string> decoded =
        makeTypedRequest<std::vector<sgrn::datastore::admin::ActiveSession>>("GET", "/api/v1/admin/metaprobe/sessions");
    IF_ERROR_PROPAGATE(decoded);
    return std::move(decoded).value();
}

Result<std::vector<sgrn::datastore::admin::Webhook>, std::string> DatastoreClient::tryListWebhooks() {
    Result<std::vector<sgrn::datastore::admin::Webhook>, std::string> decoded =
        makeTypedRequest<std::vector<sgrn::datastore::admin::Webhook>>("GET", "/api/v1/admin/webhooks");
    IF_ERROR_PROPAGATE(decoded);
    return std::move(decoded).value();
}

Result<std::string, std::string> DatastoreClient::registerWebhookJson(const std::string& t_url, const std::string& t_secret) {
    detail::RegisterWebhookJson body;
    body.url = t_url;
    if (!t_secret.empty())
        body.secret = t_secret;
    sgrn::json::Value doc = makeRequest("POST", "/api/v1/admin/webhooks", sgrn::json::writeOmitNull(body).value_or(std::string{}));
    RETURN_ERROR_IF(doc.is_null(), "register webhook failed: empty response");
    RETURN_ERROR_IF(doc.is_object() && doc.contains("error"),
        doc.is_object() && doc.at("error").is_string() ? doc.at("error").get_string() : "server error");
    return writeCompact(doc);
}

Result<std::string, std::string> DatastoreClient::deleteWebhookJson(int32_t t_webhook_id) {
    if (!hasSessionToken())
        signIn();
    const std::string endpoint = "/api/v1/admin/webhooks/" + std::to_string(t_webhook_id);
    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());
    headers.emplace("Accept", "application/json");
    httplib::Result res = http_client_->Delete(endpoint, headers);
    if (res && res->status == 401 && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            res = http_client_->Delete(endpoint, headers);
        }
    }
    RETURN_ERROR_IF(!res, "delete webhook failed: no response");
    RETURN_ERROR_IF(res->status < 200 || res->status >= 300, httpErrorText(res->status, res->body));
    Result<sgrn::json::Value, sgrn::json::JsonError> root_res = sgrn::json::parseValue(res->body);
    if (!root_res.hasError())
        return writeCompact(root_res.value());
    return std::string("Webhook deleted");
}

// ── File version history ─────────────────────────────────────────────────────

namespace
{

constexpr std::string_view kFileVersionsPath = "/api/v1/storage/files/versions";

/// Auto resolves the same way as the drive/transfer calls above.
StorageScope effectiveVersionScope(const DatastoreClientConfig& t_config, StorageScope t_scope) {
    if (t_scope != StorageScope::Auto)
        return t_scope;
    return t_config.auth_mode == AuthMode::UserPassword ? StorageScope::Users : StorageScope::AutomatedServices;
}

std::string fileVersionsQuery(const std::string& t_path, const std::string& t_scope) {
    return "?path=" + urlEncodeQueryValue(t_path) + "&scope=" + t_scope;
}

} // namespace

Result<std::vector<FileVersionInfo>, std::string> DatastoreClient::tryListFileVersions(const std::string& t_path, StorageScope t_scope) {
    const std::string scope = sgrn::datastore::client::detail::storageScopeToString(effectiveVersionScope(config_, t_scope));
    return makeTypedRequest<std::vector<FileVersionInfo>>("GET", std::string(kFileVersionsPath) + fileVersionsQuery(t_path, scope));
}

DatastoreClient::DownloadResult DatastoreClient::doDownloadFileVersion(
    const std::string& t_remote_path, int32_t t_version_no, StorageScope t_scope) {
    DownloadResult res;
    if (t_version_no < 1) {
        res.message = "version number must be a positive integer";
        return res;
    }
    if (!hasSessionToken())
        signIn();

    // Versions are served by the user storage route (GET files?version=N), never
    // by the automated-service route that resolveStoragePath() may select.
    const std::string scope = sgrn::datastore::client::detail::storageScopeToString(effectiveVersionScope(config_, t_scope));
    const std::string endpoint =
        "/api/v1/storage/files" + fileVersionsQuery(t_remote_path, scope) + "&version=" + std::to_string(t_version_no);

    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + getSessionToken());

    httplib::Result res_http = http_client_->Get(endpoint, headers);

    if (res_http && res_http->status == 401 && config_.retry_on_unauthorized) {
        clearSessionToken();
        if (signIn() && hasSessionToken()) {
            headers.erase("Authorization");
            headers.emplace("Authorization", "Bearer " + getSessionToken());
            res_http = http_client_->Get(endpoint, headers);
        }
    }

    if (!res_http) {
        res.message = "no response from server";
        return res;
    }

    res.http_status = res_http->status;
    if (res_http->status != 200) {
        res.message = httpErrorText(res_http->status, res_http->body);
        return res;
    }

    // The server already returns logical bytes (decrypted and decompressed), so
    // unlike doDownload() there is no transparent zstd handling here: a version
    // whose content genuinely is a .zst stream must stay untouched.
    res.bytes = std::move(res_http->body);
    if (res_http->has_header("Content-Type"))
        res.content_type = res_http->get_header_value("Content-Type");

    // Transfer-integrity check (same contract as the web client): X-Original-Size
    // is the logical size of the version.
    if (res_http->has_header("X-Original-Size")) {
        try {
            const auto expected = static_cast<size_t>(std::stoull(res_http->get_header_value("X-Original-Size")));
            if (expected > 0 && res.bytes.size() != expected) {
                res.message = fmt::format("version data truncated in transit: received {} of {} bytes", res.bytes.size(), expected);
                res.bytes.clear();
                return res;
            }
        } catch (const std::exception&) {
            // Malformed header: ignore it rather than fail an otherwise valid download.
        }
    }
    res.ok = true;
    return res;
}

Result<FileVersionRestoreReceipt, std::string> DatastoreClient::tryRestoreFileVersion(
    const std::string& t_path, int32_t t_version_no, StorageScope t_scope, const std::string& t_comment) {
    RETURN_ERROR_IF(t_version_no < 1, "version number must be a positive integer");

    storage::FileVersionRestoreRequest body;
    body.path = t_path;
    body.scope = sgrn::datastore::client::detail::storageScopeToString(effectiveVersionScope(config_, t_scope));
    body.version_no = t_version_no;
    if (!t_comment.empty())
        body.comment = t_comment;

    return makeTypedRequest<FileVersionRestoreReceipt>(
        "POST", std::string(kFileVersionsPath) + "/restore", sgrn::json::writeOmitNull(body).value_or(std::string{}));
}

Result<FileVersionTrimReceipt, std::string> DatastoreClient::tryTrimFileVersions(
    const std::string& t_path, int32_t t_keep, StorageScope t_scope) {
    RETURN_ERROR_IF(t_keep < 1, "the number of retained versions must be at least 1");

    const std::string scope = sgrn::datastore::client::detail::storageScopeToString(effectiveVersionScope(config_, t_scope));
    return makeTypedRequest<FileVersionTrimReceipt>(
        "DELETE", std::string(kFileVersionsPath) + fileVersionsQuery(t_path, scope) + "&keep=" + std::to_string(t_keep));
}

} // namespace sgrn::datastore::client
