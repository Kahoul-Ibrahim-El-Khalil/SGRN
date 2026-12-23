---
title: SGRN Datastore Documentation
description: Single-source documentation portal for SGRN Datastore users, administrators, integrators, and operators.
section: overview
audience:
  - user
  - admin
  - developer
  - operator
tags:
  - overview
  - datastore
order: 0
related_route: /drive
---

# SGRN Datastore Documentation

**SGRN Datastore** is the persistence, object storage, and multi-tenant orchestration engine of the SGRN suite. It combines a high-throughput C++23 / Drogon HTTP server, PostgreSQL metadata and full-text indexing, Garage S3-compatible object storage, a `datastore_shell` CLI with AngelScript automation, a C++23 client SDK, and an embedded React web dashboard.

> [!NOTE]
> This documentation is maintained as Markdown under `documentation/datastore/` in the SGRN repository and is embedded directly into the SGRN Datastore dashboard at build time. Both interfaces always present the same content.

## Documentation Map

| Section                      | Audience                 | What you will find                                                                                                                                                                                                                                                                                                                                                                                        |
| :--------------------------- | :----------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Getting Started**          | All users, operators     | [Installation](getting-started/installation.md), [Configuration](getting-started/configuration.md), [First Login](getting-started/first-login.md), [First Upload](getting-started/first-upload.md)                                                                                                                                                                                                        |
| **User Guide**               | End users                | [Drive Workspace](user-guide/workspace.md), [File Management](user-guide/file-management.md), [Uploads & Downloads](user-guide/uploads-downloads.md), [Versioning](user-guide/versioning.md), [Encryption](user-guide/encryption.md)                                                                                                                                                                      |
| **Administration**           | Org & Platform admins    | [Organisations](administration/organisations.md), [Domains](administration/domains.md), [Users](administration/users.md), [Automated Services](administration/automated-services.md), [Permissions & RBAC](administration/permissions.md), [Quotas](administration/quotas.md), [Sessions](administration/sessions.md), [Webhooks](administration/webhooks.md), [Audit Logs](administration/audit-logs.md) |
| **HTTP API Reference**       | Developers, integrators  | [API Overview](api/README.md), [Quick Start](api/quickstart.md), [Authentication](api/authentication.md), [Storage](api/storage.md), [Drive](api/drive.md), [Versioning](api/versioning.md), [Indexing & Search](api/indexing.md), [Administration](api/administration.md), [Generated CRUD](api/generated-crud.md), [Errors](api/errors.md)                                                              |
| **SDK & CLI**                | Developers, operators    | [C++ SDK](sdk/cpp.md), [Datastore Shell CLI](sdk/cli.md), [AngelScript Automation](sdk/angelscript.md)                                                                                                                                                                                                                                                                                                    |
| **Operations & Deployment**  | Operators                | [Deployment](operations/deployment.md), [Runtime Configuration](operations/configuration.md), [Backup & Restore](operations/backup-restore.md), [Upgrades & Migrations](operations/upgrades.md), [Monitoring](operations/monitoring.md), [Troubleshooting](operations/troubleshooting.md)                                                                                                                 |
| **Architecture & Internals** | Architects, contributors | [System Overview](architecture/overview.md), [Storage Model](architecture/storage-model.md), [Versioning Model](architecture/versioning-model.md), [Authentication Model](architecture/authentication-model.md), [Indexing Pipeline](architecture/indexing-pipeline.md), [Development Guide](development.md)                                                                                              |

## Key Concepts & Terminology

- **Organisation**: Top-level tenant boundary (`core.organisations`). Users, domains, automated services, and storage namespaces are isolated per organisation.
- **Domain**: A hierarchical, lower-case namespace within an organisation (e.g. `production.line1`). Domains enforce sub-tree quotas, access permissions, and encryption policies (`none`, `optional`, `required`).
- **User**: A human account (`core.users`) authenticated via email and password, receiving a UUID session token (`Authorization: Bearer <token>`).
- **Automated Service**: A machine-to-machine client (`core.automated_services`, e.g., `sgrn_gateway`) authenticated via `token` + `secret`.
- **Namespace / Scope**: The logical storage root used in Drive and Storage APIs: `personal`, `users`, `domains`, or `automated_services`.
- **Object vs. File**: An **object** (`storage.objects`) is a content-addressed, Zstd-compressed (and optionally encrypted) blob stored in Garage S3, keyed by its SHA-512 digest. A **file** (`storage.files`) is a user-visible named entry in a virtual folder pointing to an object and its version history.
- **Version**: An immutable snapshot (`storage.file_versions`) of a file's contents, stored as a full checkpoint or a binary delta against a prior anchor.
