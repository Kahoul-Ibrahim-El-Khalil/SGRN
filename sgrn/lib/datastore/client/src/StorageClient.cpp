#include <fmt/core.h>
#include <sgrn/datastore/client/Client.hpp>
#include <sgrn/datastore/client/StorageClient.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace sgrn::datastore::client
{

namespace
{

// Precise local-filesystem failure text (parent missing vs permission vs …).
std::string localWriteError(const std::string& t_local_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path parent = fs::path(t_local_path).parent_path();
    if (!parent.empty() && !fs::exists(parent, ec))
        return fmt::format("cannot write '{}': parent directory does not exist", t_local_path);
    return fmt::format("cannot write '{}': {}", t_local_path, std::strerror(errno));
}

} // namespace

// ─── Storage Client ──────────────────────────────────────────────────────────

StorageClient::StorageClient(DatastoreClient& t_client)
    : client_(t_client) {
}

void StorageClient::uploadAsync(const std::string& t_remote_path, const std::string& t_local_path) {
    client_.uploadFileAsync(t_remote_path, t_local_path);
}

void StorageClient::downloadAsync([[maybe_unused]] const std::string& t_remote_path, [[maybe_unused]] const std::string& t_local_path) {
}

TransferOutcome StorageClient::upload(const std::string& t_remote_path, const std::string& t_local_path, StorageScope t_scope) {
    std::ifstream ifs(t_local_path, std::ios::binary);
    if (!ifs)
        return {false, 0, fmt::format("cannot read '{}': {}", t_local_path, std::strerror(errno))};
    std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    DatastoreClient::UploadResult res = client_.doUpload(t_remote_path, std::move(bytes), t_scope);
    if (!res.ok)
        return {false, res.http_status, res.message.empty() ? fmt::format("HTTP {}", res.http_status) : res.message};
    return {true, res.http_status, t_remote_path};
}

TransferOutcome StorageClient::download(const std::string& t_remote_path, const std::string& t_local_path, StorageScope t_scope) {
    DatastoreClient::DownloadResult res = client_.doDownload(t_remote_path, t_scope);
    if (!res.ok)
        return {false, res.http_status, res.message.empty() ? fmt::format("HTTP {}", res.http_status) : res.message};

    std::ofstream ofs(t_local_path, std::ios::binary);
    if (!ofs)
        return {false, 0, localWriteError(t_local_path)};
    ofs.write(res.bytes.data(), static_cast<std::streamsize>(res.bytes.size()));
    if (!ofs)
        return {false, 0, fmt::format("cannot write '{}': {}", t_local_path, std::strerror(errno))};
    return {true, res.http_status, t_local_path};
}

sgrn::json::Value StorageClient::listFiles(const std::string& t_query_params) {
    return client_.query("files", t_query_params);
}

DriveListing StorageClient::listDrive(const std::string& t_path, StorageScope t_scope) {
    return client_.listDrive(t_path, t_scope);
}

Result<DriveListing, std::string> StorageClient::tryListDrive(const std::string& t_path, StorageScope t_scope) {
    return client_.tryListDrive(t_path, t_scope);
}

bool StorageClient::createDirectory(const std::string& t_path, StorageScope t_scope) {
    return client_.createDriveDirectory(t_path, t_scope);
}

bool StorageClient::moveItem(
    int64_t t_id, DriveItemType t_type, const std::string& t_new_name, std::optional<int64_t> t_target_parent_id, StorageScope t_scope) {
    return client_.moveDriveItem(t_id, t_type, t_new_name, t_target_parent_id, t_scope);
}

Result<bool, std::string> StorageClient::copyItem(int64_t t_source_id, const std::string& t_new_name,
    std::optional<int64_t> t_target_parent_id, const std::string& t_target_domain, std::optional<int32_t> t_version, DriveItemType t_type,
    bool t_recursive) {
    return client_.copyDriveItem(t_source_id, t_new_name, t_target_parent_id, t_target_domain, t_version, t_type, t_recursive);
}

bool StorageClient::deleteItem(int64_t t_id, DriveItemType t_type, StorageScope t_scope) {
    return client_.deleteDriveItem(t_id, t_type, t_scope);
}

TransferOutcome StorageClient::downloadZip(const std::string& t_path, const std::string& t_local_path, StorageScope t_scope) {
    DatastoreClient::DownloadResult res = client_.doDownloadDriveZip(t_path, t_scope);
    if (!res.ok)
        return {false, res.http_status, res.message.empty() ? fmt::format("HTTP {}", res.http_status) : res.message};

    std::ofstream ofs(t_local_path, std::ios::binary);
    if (!ofs)
        return {false, 0, localWriteError(t_local_path)};
    ofs.write(res.bytes.data(), static_cast<std::streamsize>(res.bytes.size()));
    if (!ofs)
        return {false, 0, fmt::format("cannot write '{}': {}", t_local_path, std::strerror(errno))};
    return {true, res.http_status, t_local_path};
}

TransferOutcome StorageClient::downloadRange(
    const std::string& t_remote_path, int64_t t_offset, int64_t t_length, const std::string& t_local_path, StorageScope t_scope) {
    DatastoreClient::DownloadResult res = client_.doDownloadRange(t_remote_path, t_offset, t_length, t_scope);
    if (!res.ok)
        return {false, res.http_status, res.message.empty() ? fmt::format("HTTP {}", res.http_status) : res.message};

    std::ofstream ofs(t_local_path, std::ios::binary);
    if (!ofs)
        return {false, 0, localWriteError(t_local_path)};
    ofs.write(res.bytes.data(), static_cast<std::streamsize>(res.bytes.size()));
    if (!ofs)
        return {false, 0, fmt::format("cannot write '{}': {}", t_local_path, std::strerror(errno))};
    return {true, res.http_status, t_local_path};
}

Result<PresignedUrlResponse, std::string> StorageClient::getPresignedUrl(int64_t t_file_id, const std::string& t_action, int32_t t_expiry) {
    return client_.makeTypedRequest<PresignedUrlResponse>(
        "GET", fmt::format("/api/v1/storage/files/presign?file_id={}&action={}&expiry={}", t_file_id,
                   sgrn::datastore::client::detail::urlEncodeComponent(t_action), t_expiry));
}

Result<BulkActionResponse, std::string> StorageClient::bulkAction(const BulkActionRequest& t_req) {
    return client_.makeTypedRequest<BulkActionResponse, BulkActionRequest>("POST", "/api/v1/storage/drive/bulk", t_req);
}

Result<std::vector<FileVersionInfo>, std::string> StorageClient::listVersions(const std::string& t_path, StorageScope t_scope) {
    return client_.tryListFileVersions(t_path, t_scope);
}

TransferOutcome StorageClient::downloadVersion(
    const std::string& t_remote_path, int32_t t_version_no, const std::string& t_local_path, StorageScope t_scope) {
    DatastoreClient::DownloadResult res = client_.doDownloadFileVersion(t_remote_path, t_version_no, t_scope);
    if (!res.ok)
        return {false, res.http_status, res.message.empty() ? fmt::format("HTTP {}", res.http_status) : res.message};

    std::ofstream ofs(t_local_path, std::ios::binary);
    if (!ofs)
        return {false, 0, localWriteError(t_local_path)};
    ofs.write(res.bytes.data(), static_cast<std::streamsize>(res.bytes.size()));
    if (!ofs)
        return {false, 0, fmt::format("cannot write '{}': {}", t_local_path, std::strerror(errno))};
    return {true, res.http_status, t_local_path};
}

Result<FileVersionRestoreReceipt, std::string> StorageClient::restoreVersion(
    const std::string& t_path, int32_t t_version_no, StorageScope t_scope, const std::string& t_comment) {
    return client_.tryRestoreFileVersion(t_path, t_version_no, t_scope, t_comment);
}

Result<FileVersionTrimReceipt, std::string> StorageClient::trimVersions(const std::string& t_path, int32_t t_keep, StorageScope t_scope) {
    return client_.tryTrimFileVersions(t_path, t_keep, t_scope);
}

} // namespace sgrn::datastore::client
