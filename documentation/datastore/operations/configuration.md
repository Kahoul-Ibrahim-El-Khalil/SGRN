---
title: Runtime Configuration
description: Manage sgrn.json settings, hot-reloaded vs. restart-required keys, and secret redaction.
section: operations
audience:
  - operator
  - admin
tags:
  - configuration
  - system-config
order: 2
related_route: /admin?tab=system
---

# Runtime Configuration

Platform administrators (`PlatformAdminFilter`) can inspect and update tunable `sgrn.json` settings from **Admin → System Config** (`GET` / `PUT /api/v1/admin/system/config`).

## Security & Atomicity

- **Secrets Redacted**: Passwords, S3 keys, and JWT secrets are redacted in `GET /api/v1/admin/system/config` and rejected if submitted via `PUT`. Manage secrets exclusively in the host config file or environment variables.
- **Atomic Writes**: `PUT /api/v1/admin/system/config` validates ranges and S3 multipart constraints, backs up the live config to `sgrn.json.bak`, and writes atomically (`tmp` + `rename`).

## Hot-Applied vs. Restart-Required

- **Applied Live (no restart)**: `s3.*` upload/multipart tuning and `rate_limiting.*` token-bucket limits.
- **Restart Required**: Listener ports, database pool size, and `auth.*` bootstrap settings. The API response lists `restart_required` paths when any of these change.
