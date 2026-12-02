---
title: C++23 Datastore SDK
description: Link and use sgrn_datastore_client for authentication, storage transfers, versioning, Drive navigation, and administration.
section: sdk
audience:
  - developer
tags:
  - sdk
  - cpp
  - client
order: 1
---

# C++23 Datastore SDK

The public C++ client library (`sgrn_datastore_client`) provides synchronous and asynchronous access to SGRN Datastore over HTTP/HTTPS, sharing Glaze wire types (`sgrn_datastore_wire`) directly with the backend.

## Linking with xmake

Add `sgrn_datastore_client` as a target dependency in your `xmake.lua`:

```lua
target("my_service")
    set_kind("binary")
    set_languages("cxx23")
    add_files("main.cpp")
    add_deps("sgrn_datastore_client")
```

Headers live under `sgrn/lib/datastore/client/include/` and `sgrn/lib/datastore/wire/include/`.

## Configuration & Authentication Modes

`DatastoreClientConfig` (alias for `AutomatedServiceConfig` in `<sgrn/datastore/client/Client.hpp>`) supports three `AuthMode` values:

- `AuthMode::AutomatedService`: Authenticates via `token` + `secret` (`POST /api/v1/auth/automated-service/signin`).
- `AuthMode::UserPassword`: Authenticates via `email` + `password` (`POST /api/v1/auth/user/signin`).
- `AuthMode::SessionToken`: Uses a pre-existing `session_token` UUID directly.
- **TLS Verification**: `verify_tls` defaults to `true` for HTTPS endpoints; set `ca_cert_path` for custom/private CAs (or `verify_tls = false` only for local self-signed dev).

## Complete Example: Upload, List Drive, and Download Version

```cpp
#include <sgrn/datastore/client/Client.hpp>
#include <iostream>

using namespace sgrn::datastore::client;

int main() {
    DatastoreClientConfig cfg;
    cfg.backend_url = "http://localhost:5001";
    cfg.auth_mode = AuthMode::UserPassword;
    cfg.email = "alice@example.com";
    cfg.password = "secret";

    DatastoreClient client(cfg);
    auto& storage = client.storage();

    // 1. Synchronous upload (returns TransferOutcome)
    TransferOutcome up = storage.upload("/reports/sample.txt", "./sample.txt", StorageScope::Personal);
    if (!up.ok) {
        std::cerr << "Upload failed (" << up.http_status << "): " << up.detail << "\n";
        return 1;
    }

    // 2. Typed Drive listing (returns sgrn::Result<DriveListing, std::string>)
    auto listing = storage.tryListDrive("/reports", StorageScope::Personal);
    if (listing.hasValue()) {
        for (const auto& f : listing.value().files) {
            std::cout << f.name << " (" << f.size << " bytes)\n";
        }
    }

    // 3. List & download file versions
    auto versions = storage.listVersions("/reports/sample.txt", StorageScope::Personal);
    if (versions.hasValue() && !versions.value().empty()) {
        int32_t latest = versions.value().front().version_no;
        storage.downloadVersion("/reports/sample.txt", latest, "./sample_v.txt", StorageScope::Personal);
    }

    return 0;
}
```

## Wire Serialization (BEVE Default)

`DatastoreClient` uses **BEVE** (`application/x-beve`) by default for all strongly-typed SDK ↔ API calls via `makeTypedRequest<TResp, TReq>()`:

- Request structs are encoded with `sgrn::wire::encode(..., Format::Beve)` and sent with `Content-Type: application/x-beve`.
- `Accept: application/x-beve` is sent on typed requests so the server responds in BEVE, decoded directly into the shared `sgrn::datastore::*` wire structs via Glaze reflection.
- For wire-level debugging, set `cfg.wire_format = sgrn::wire::Format::Json;` on `DatastoreClientConfig`.

## StorageClient Operations

- **Transfers**: `upload()`, `download()`, `downloadRange()`, `uploadAsync()`, `downloadAsync()`, `downloadZip()`, `getPresignedUrl()`
- **Drive**: `tryListDrive()`, `createDirectory()`, `moveItem()`, `copyItem()`, `deleteItem()`, `bulkAction()`
- **Versioning**: `listVersions()`, `downloadVersion()`, `restoreVersion()`, `trimVersions()`
- **Indexing & Search (on `DatastoreClient`)**: `bootstrapIndexing()`, `indexFile()`, `indexPending()`, `getIndexingStatus()`, `removeIndexedDocument()`, `search()`, `getIndexedDocument()`
- **Admin & Governance (on `DatastoreClient`)**: `tryListOrganisationsAdmin()`, `createOrganisation()`, `updateOrganisation()`, `renameDomain()`, `moveDomain()`, `setUserStatus()`, `resetUserPassword()`, `deleteUser()`, `setServiceStatus()`, `updateServiceMetadata()`, `deleteService()`, `revokeSession()`, `updateUserQuota()`, `updateServiceQuota()`, `updateOrgQuota()`, `updateDomainQuota()`, `listStorageFormats()`, `upsertStorageFormat()`, `deleteStorageFormat()`, `getAuditLogs()`, `verifyAuditLogs()`, `purgeAuditLogs()`
- **Wire Types**: `DriveListing`, `DriveFolderInfo`, `DriveFileInfo`, `FileVersionInfo`, `TransferOutcome`, `PresignedUrlResponse`, `BulkActionRequest`, `BulkActionResponse`, `SearchRequest`, `SearchResponse`, `IndexedDocumentContent`, `OrganisationRow`, `QuotaUpdateRequest`, `AuditLogsResponse`, `AuditVerificationResponse`.
