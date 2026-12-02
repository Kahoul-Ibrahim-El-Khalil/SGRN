#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <sgrn/datastore/wire/admin.hpp>
#include <sgrn/datastore/wire/indexing.hpp>
#include <sgrn/datastore/wire/storage.hpp>
#include <sgrn/utils/encoding.hpp>
#include <sgrn/utils/glaze.hpp>
#include <stdexcept>

namespace sgrn::datastore::client
{

enum class StorageScope {
    Auto,
    Personal,
    Users,
    AutomatedServices,
    Domain,
};

enum class DriveItemType {
    File,
    Folder,
};

// The public client types ARE the shared wire types. They are plain Glaze
// aggregates, so a response can be decoded straight into them with no
// mirror struct and no field-by-field converter.
using DrivePathNode = ::sgrn::datastore::storage::DrivePathNode;
using DriveFolderInfo = ::sgrn::datastore::storage::DriveFolderInfo;
using DriveFileInfo = ::sgrn::datastore::storage::DriveFileInfo;
using DriveListing = ::sgrn::datastore::storage::DriveListing;

using StorageBucketCensus = ::sgrn::datastore::storage::StorageBucketCensus;
using StorageOrphanKey = ::sgrn::datastore::storage::StorageOrphanKey;
using StorageOrphansReport = ::sgrn::datastore::storage::StorageOrphansReport;
using ObjectInfo = ::sgrn::datastore::storage::ObjectInfo;

using FileVersionInfo = ::sgrn::datastore::storage::FileVersionInfo;
using FileVersionRestoreRequest = ::sgrn::datastore::storage::FileVersionRestoreRequest;
using FileVersionRestoreReceipt = ::sgrn::datastore::storage::FileVersionRestoreReceipt;
using FileVersionTrimReceipt = ::sgrn::datastore::storage::FileVersionTrimReceipt;

using AdminUserEntry = ::sgrn::datastore::admin::AdminUserEntry;
using ServiceEntry = ::sgrn::datastore::admin::ServiceEntry;
using NewUser = ::sgrn::datastore::admin::NewUser;
using NewService = ::sgrn::datastore::admin::NewService;
using ServiceCredentials = ::sgrn::datastore::admin::ServiceCredentials;

using PresignedUrlResponse = ::sgrn::datastore::storage::PresignedUrlResponse;
using BulkActionItem = ::sgrn::datastore::storage::BulkActionItem;
using BulkActionRequest = ::sgrn::datastore::storage::BulkActionRequest;
using BulkActionResponse = ::sgrn::datastore::storage::BulkActionResponse;
using StorageFormatEntry = ::sgrn::datastore::storage::StorageFormatEntry;

using IndexingScopeRequest = ::sgrn::datastore::indexing::IndexingScopeRequest;
using IndexFileRequest = ::sgrn::datastore::indexing::IndexFileRequest;
using IndexPendingRequest = ::sgrn::datastore::indexing::IndexPendingRequest;
using IndexedDocumentSummary = ::sgrn::datastore::indexing::IndexedDocumentSummary;
using BootstrapResult = ::sgrn::datastore::indexing::BootstrapResult;
using BatchIndexResult = ::sgrn::datastore::indexing::BatchIndexResult;
using IndexingStatusCounts = ::sgrn::datastore::indexing::IndexingStatusCounts;
using IndexingStatusResponse = ::sgrn::datastore::indexing::IndexingStatusResponse;
using SearchRequest = ::sgrn::datastore::indexing::SearchRequest;
using SearchHit = ::sgrn::datastore::indexing::SearchHit;
using SearchResponse = ::sgrn::datastore::indexing::SearchResponse;
using IndexedDocumentContent = ::sgrn::datastore::indexing::IndexedDocumentContent;

using OrganisationRow = ::sgrn::datastore::admin::OrganisationRow;
using CreateOrganisationAdminPayload = ::sgrn::datastore::admin::CreateOrganisationAdminPayload;
using CreateOrganisationRequest = ::sgrn::datastore::admin::CreateOrganisationRequest;
using UpdateOrganisationRequest = ::sgrn::datastore::admin::UpdateOrganisationRequest;
using OrganisationListResponse = ::sgrn::datastore::admin::OrganisationListResponse;
using OrganisationCreatedResponse = ::sgrn::datastore::admin::OrganisationCreatedResponse;
using RenameDomainRequest = ::sgrn::datastore::admin::RenameDomainRequest;
using RenameDomainResponse = ::sgrn::datastore::admin::RenameDomainResponse;
using MoveDomainRequest = ::sgrn::datastore::admin::MoveDomainRequest;
using MoveDomainResponse = ::sgrn::datastore::admin::MoveDomainResponse;
using SetStatusRequest = ::sgrn::datastore::admin::SetStatusRequest;
using ResetPasswordRequest = ::sgrn::datastore::admin::ResetPasswordRequest;
using UpdateServiceMetadataRequest = ::sgrn::datastore::admin::UpdateServiceMetadataRequest;
using QuotaUpdateRequest = ::sgrn::datastore::admin::QuotaUpdateRequest;
using AuditVerificationResponse = ::sgrn::datastore::admin::AuditVerificationResponse;
using AuditLogEntry = ::sgrn::datastore::admin::AuditLogEntry;
using AuditLogsResponse = ::sgrn::datastore::admin::AuditLogsResponse;
using AuditPurgeResponse = ::sgrn::datastore::admin::AuditPurgeResponse;

/// {id, name} list entry. Ids are kept as strings because the generated CRUD
/// views may stringify them.
struct IdNamePair {
    std::string id{};
    std::string name{};
};

/// Normalised result of either purge response shape (dry run or real).
struct StoragePurgeResult {
    bool dry_run{true};
    std::vector<std::string> affected; // would_delete (dry run) or deleted
    std::vector<std::string> errors;
    std::vector<std::string> skipped;
};

namespace detail
{

inline std::string storageScopeToString(StorageScope t_scope) {
    switch (t_scope) {
        case StorageScope::Personal:
            return "personal";
        case StorageScope::Users:
            return "users";
        case StorageScope::AutomatedServices:
            return "automated_services";
        case StorageScope::Domain:
            return "domain";
        case StorageScope::Auto:
        default:
            return "auto";
    }
}

inline std::optional<StorageScope> storageScopeFromString(const std::string& t_scope) {
    if (t_scope == "personal") {
        return StorageScope::Personal;
    }
    if (t_scope == "users") {
        return StorageScope::Users;
    }
    if (t_scope == "automated_services" || t_scope == "automated-services") {
        return StorageScope::AutomatedServices;
    }
    if (t_scope == "auto" || t_scope.empty()) {
        return StorageScope::Auto;
    }
    return std::nullopt;
}

inline std::string driveItemTypeToString(DriveItemType t_type) {
    switch (t_type) {
        case DriveItemType::Folder:
            return "folder";
        case DriveItemType::File:
        default:
            return "file";
    }
}

inline std::string urlEncodeComponent(const std::string& t_input) {
    return sgrn::utils::encoding::uriEncode(t_input, false);
}

inline std::string buildQueryString(const std::vector<std::pair<std::string, std::string>>& t_params) {
    std::string out;
    bool first = true;
    for (const auto& [key, t_value] : t_params) {
        if (t_value.empty()) {
            continue;
        }
        out += first ? '?' : '&';
        first = false;
        out += key;
        out += '=';
        out += urlEncodeComponent(t_value);
    }
    return out;
}

} // namespace detail

} // namespace sgrn::datastore::client

namespace sgrn::sdk
{
using namespace sgrn::datastore::client;
}
