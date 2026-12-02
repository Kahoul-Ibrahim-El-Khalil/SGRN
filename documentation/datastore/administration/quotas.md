---
title: Quotas & Rate Limits
description: Configure storage byte caps, entry count limits, and per-actor API rate limits.
section: administration
audience:
  - admin
  - operator
tags:
  - quotas
  - limits
  - rate-limiting
order: 6
related_route: /admin?tab=storage
---

# Quotas & Rate Limits

SGRN Datastore enforces storage and rate quotas across four entity kinds: **user**, **service**, **organisation**, and **domain**.

## Quota Dimensions

| Target Kind      | Storage & Entry Caps                                                         | Rate & Transfer Caps                                                                     |
| :--------------- | :--------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------- |
| **User**         | `storage_limit` (bytes), `entry_count_limit`                                 | `rate_limit_rpm`, `rate_limit_upload_rpm`, `max_file_size_mb`, `preferred_chunk_size_mb` |
| **Service**      | `storage_limit` (bytes), `entry_count_limit`                                 | `rate_limit_rpm`, `rate_limit_upload_rpm`, `max_file_size_mb`, `preferred_chunk_size_mb` |
| **Organisation** | `storage_limit` (bytes), `entry_count_limit`                                 | `rate_limit_rpm`                                                                         |
| **Domain**       | `storage_limit` (bytes), `entry_count_limit` (covers entire domain sub-tree) | —                                                                                        |

Setting a cap to `null` removes the limit (unlimited). Omitting a field during a `PUT` leaves the existing value unchanged.

## Managing Quotas

1. Open **Admin → Storage Admin** (Quotas panel).
2. Filter by entity kind (`user`, `service`, `organisation`, `domain`) via `GET /api/v1/admin/quotas?kind=...`.
3. Update caps for the selected row:
   - `PUT /api/v1/admin/quotas/user/{id}`
   - `PUT /api/v1/admin/quotas/service/{id}`
   - `PUT /api/v1/admin/quotas/organisation` (platform admins can pass `?name=<org>`)
   - `PUT /api/v1/admin/quotas/domain/{id}`

Byte-level storage limits are enforced atomically in PostgreSQL (`storage.enforce_storage_limit`) at the `storage.file_objects` commit stage.
