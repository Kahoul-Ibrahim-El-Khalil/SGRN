#pragma once
#include <sgrn/Result.hpp>
#include <cstdint>
#include <string>
#include <vector>

#include <sgrn/datastore/client/Types.hpp>

namespace sgrn::datastore::client
{

class DatastoreClient;

/// Outcome of a synchronous file transfer. `ok` mirrors the old bool
/// return; `detail` carries the local path written (downloads) or the
/// remote path (uploads) on success, and a human-readable cause —
/// `HTTP <status>: <server error>` for protocol failures, plain text for
/// local failures — otherwise. `http_status` is 0 for local failures.
struct TransferOutcome {
    bool ok{false};
    int http_status{0};
    std::string detail;
};

/**
 * @brief Storage Client: Focuses on files, logs, and persistent objects.
 */
class StorageClient {
public:
    explicit StorageClient(DatastoreClient& t_client);

    /**
     * @brief Asynchronous file operations.
     */
    void uploadAsync(const std::string& t_remote_path, const std::string& t_local_path);
    void downloadAsync(const std::string& t_remote_path, const std::string& t_local_path);

    /**
     * @brief Synchronous file operations.
     */
    TransferOutcome upload(const std::string& t_remote_path, const std::string& t_local_path, StorageScope t_scope = StorageScope::Auto);
    TransferOutcome download(const std::string& t_remote_path, const std::string& t_local_path, StorageScope t_scope = StorageScope::Auto);

    sgrn::json::Value listFiles(const std::string& t_query_params = "");

    // Drive API: typed browsing and file-system style operations.
    DriveListing listDrive(const std::string& t_path = "/", StorageScope t_scope = StorageScope::Auto);
    /// Error-reporting listDrive() variant
    sgrn::Result<DriveListing, std::string> tryListDrive(const std::string& t_path = "/", StorageScope t_scope = StorageScope::Auto);
    bool createDirectory(const std::string& t_path, StorageScope t_scope = StorageScope::Auto);
    bool moveItem(int64_t t_id, DriveItemType t_type, const std::string& t_new_path,
        std::optional<int64_t> t_target_parent_id = std::nullopt, StorageScope t_scope = StorageScope::Auto);
    sgrn::Result<bool, std::string> copyItem(int64_t t_source_id, const std::string& t_new_name = "",
        std::optional<int64_t> t_target_parent_id = std::nullopt, const std::string& t_target_domain = "",
        std::optional<int32_t> t_version = std::nullopt, DriveItemType t_type = DriveItemType::File, bool t_recursive = false);
    bool deleteItem(int64_t t_id, DriveItemType t_type, StorageScope t_scope = StorageScope::Auto);
    TransferOutcome downloadZip(const std::string& t_path, const std::string& t_local_path, StorageScope t_scope = StorageScope::Auto);
    TransferOutcome downloadRange(const std::string& t_remote_path, int64_t t_offset, int64_t t_length, const std::string& t_local_path,
        StorageScope t_scope = StorageScope::Auto);
    sgrn::Result<PresignedUrlResponse, std::string> getPresignedUrl(
        int64_t t_file_id, const std::string& t_action = "get", int32_t t_expiry = 3600);
    sgrn::Result<BulkActionResponse, std::string> bulkAction(const BulkActionRequest& t_req);

    // File version history (user sessions only; see DatastoreClient::tryListFileVersions).
    /// Versions of one file, newest first. Files that predate versioning come back as a single current version.
    sgrn::Result<std::vector<FileVersionInfo>, std::string> listVersions(
        const std::string& t_path, StorageScope t_scope = StorageScope::Auto);
    /// Writes the logical bytes of version `t_version_no` to `t_local_path`.
    TransferOutcome downloadVersion(
        const std::string& t_remote_path, int32_t t_version_no, const std::string& t_local_path, StorageScope t_scope = StorageScope::Auto);
    sgrn::Result<FileVersionRestoreReceipt, std::string> restoreVersion(
        const std::string& t_path, int32_t t_version_no, StorageScope t_scope = StorageScope::Auto, const std::string& t_comment = "");
    sgrn::Result<FileVersionTrimReceipt, std::string> trimVersions(
        const std::string& t_path, int32_t t_keep, StorageScope t_scope = StorageScope::Auto);

private:
    DatastoreClient& client_;
};

} // namespace sgrn::datastore::client
