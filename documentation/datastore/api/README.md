---
title: HTTP API Overview
description: Base path, authentication filters, rate limiting, and OpenAPI 3.1 specification for SGRN Datastore.
section: api
audience:
  - developer
  - admin
tags:
  - api
  - rest
  - openapi
order: 1
---

# HTTP API Overview

All SGRN Datastore HTTP endpoints are served natively by Drogon (C++23) under `/api/v1/`.

- **Machine-readable contract**: [openapi.yaml](openapi.yaml) (OpenAPI 3.1.0)
- **Content type**: `application/json` for structured payloads; `application/octet-stream` (or `application/zstd` with `Content-Encoding: zstd`) for binary file transfers.

## Authentication Filters

Routes are protected by composable Drogon filters:

| Filter                       | Token Type                 | Scope                                                                                    |
| :--------------------------- | :------------------------- | :--------------------------------------------------------------------------------------- |
| _(none)_                     | Public                     | Sign-in, `/api/v1/storage/info`, `/api/v1/query/organisations`, `/api/v1/query/statuses` |
| `UserAuthFilter`             | User UUID session token    | Authenticated human user (`Authorization: Bearer <uuid>`)                                |
| `AutomatedServiceAuthFilter` | Service UUID session token | Authenticated machine client (`Authorization: Bearer <uuid>`)                            |
| `OrgAdminFilter`             | User session token         | Requires `admin_level >= 2` (organisation-scoped)                                        |
| `PlatformAdminFilter`        | User session token         | Requires `admin_level == 3` (fleet-wide)                                                 |
| `IndexingAuthFilter`         | User session token         | Indexing permissions / admin                                                             |
| `SearchAuthFilter`           | User session token         | Search permissions / admin                                                               |
| `DecompressionFilter`        | Any                        | Transparently decompresses `Content-Encoding: zstd` request bodies                       |

## Rate Limiting

The backend applies token-bucket rate limiting (`src/utils/rate-limit.cpp`) across three path tiers:

1. `/api/v1/auth/*` (strictest, brute-force protection)
2. `/api/v1/storage/upload/*`
3. `/api/v1/storage/*`
4. Default tier for all other `/api/v1/*` routes.

Exceeding a bucket returns `429 Too Many Requests`.

## API Reference Sections

- [Authentication API](authentication.md)
- [Storage & Resumable Transfers API](storage.md)
- [Drive API](drive.md)
- [Versioning API](versioning.md)
- [Indexing & Search API](indexing.md)
- [Administration API](administration.md)
- [Generated CRUD Views](generated-crud.md)
- [Error Handling](errors.md)
