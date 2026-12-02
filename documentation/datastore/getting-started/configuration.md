---
title: Initial Configuration
description: Configure PostgreSQL, Garage S3, JWT secrets, bootstrap platform admins, and TLS for SGRN Datastore.
section: getting-started
audience:
  - operator
  - admin
tags:
  - configuration
  - sgrn.json
order: 2
related_route: /admin?tab=system
---

# Initial Configuration

SGRN Datastore reads its primary configuration from a JSON file (default: `sgrn/lib/datastore/configs/sgrn.json` in development or `/etc/sgrn/sgrn.json` in production), supplemented by environment variables for secrets.

## Core Configuration Sections

| Section         | Key Fields                                                                                           | Purpose                                                               |
| :-------------- | :--------------------------------------------------------------------------------------------------- | :-------------------------------------------------------------------- |
| `listeners`     | `address`, `port`                                                                                    | HTTP listen address and port (default `5000` in prod, `5001` in dev). |
| `db_clients`    | `host`, `port`, `dbname`, `user`, `passwd`, `number_of_connections`                                  | PostgreSQL connection pool.                                           |
| `s3`            | `endpoint`, `bucket`, `region`, `access_key`, `secret_key`, `multipart_threshold_mb`, `part_size_mb` | Garage / S3 backend settings.                                         |
| `storage`       | `max_file_size_mb`, `preferred_chunk_size_mb`, `encryption_key_db`                                   | Upload limits and SQLite encryption key store path.                   |
| `auth`          | `platform_admins`, `session_ttl_seconds`                                                             | Bootstrap platform-admin email list and session lifetime.             |
| `rate_limiting` | `enabled`, `auth_rpm`, `upload_rpm`, `storage_rpm`, `default_rpm`                                    | Token-bucket rate limits per IP/actor.                                |

## Environment Variables & Secrets

Sensitive credentials should be injected via environment variables or a protected environment file (`/etc/sgrn/sgrn.env`) rather than committed to Git:

- `JWT_SECRET`: Signing secret for session tokens.
- `POSTGRES_PASSWORD`: Password for the `sgrn_datastore` PostgreSQL role.
- `GARAGE_ACCESS_KEY` / `GARAGE_SECRET_KEY`: S3 credentials for Garage.
- `GARAGE_ADMIN_TOKEN`: Bearer token used by the Platform Admin Garage proxy (`/api/v1/admin/garage`).
- `SGRN_KEK_HEX` / `SGRN_KEK_FILE`: Optional 32-byte Master KEK (64 hex chars or 32 raw bytes) to envelope-wrap DEKs in `keys.db` with AES-256-GCM (`kek-aes256gcm`).
- `SGRN_SESSION_IDLE_TIMEOUT_SECONDS`: Optional idle session timeout in seconds (`0` disables idle expiration).
- `SGRN_UPLOAD_SPOOL_DIR`: Optional directory for restart-safe chunked upload spooling (defaults to `<tmp>/sgrn-upload-spool`).
- `SGRN_ORPHAN_GC_PURGE`: Set to `1` to enable automatic purging during the hourly orphan GC scan (defaults to dry-run logging).

## Bootstrap Platform Admins

Emails listed in `auth.platform_admins` are granted `AdminLevel::PLATFORM` (`admin_level = 3`) on sign-in, even if no explicit `core.admin_assignments` row exists yet. Always configure at least one platform admin before first boot.

For live runtime tuning from the dashboard, see [Runtime Configuration](../operations/configuration.md).
