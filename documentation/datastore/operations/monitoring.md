---
title: Monitoring, Analytics & Orphan Cleanup
description: Inspect storage analytics, scan for orphaned S3 objects, and verify audit log integrity.
section: operations
audience:
  - operator
  - admin
tags:
  - monitoring
  - orphans
  - analytics
order: 5
related_route: /admin?tab=analytics
---

# Monitoring, Analytics & Orphan Cleanup

## Storage Analytics

- **Overview** (`GET /api/v1/admin/analytics/overview`): Actor/object counts, logical vs. stored bytes (Zstd compression savings), 30-day upload timeseries, top extensions, and recent files.
- **Breakdown** (`GET /api/v1/admin/analytics/breakdown?kind=domain|organisation|user|service`): Per-slice usage and quota consumption.

## Orphan Detection & Purge

Because file deletion in Drive is decoupled from S3 object deletion, unreferenced blobs can accumulate in Garage:

1. **Scan** (`GET /api/v1/admin/storage/orphans`):
   - `garage_only`: Keys in Garage with no `storage.objects` row (safe purge candidates).
   - `db_missing`: DB rows whose Garage object failed a `HEAD` check (broken references—reported only, never auto-deleted).
2. **Purge** (`POST /api/v1/admin/storage/orphans/purge`, **Platform Admin** only):
   - Defaults to `dry_run: true`. Set `"dry_run": false` to batch-delete verified `garage_only` keys.
3. **Scheduled Hourly Scan**:
   - The background cleanup job scans the default bucket hourly (skipping `index/` and `ocr/` prefixes) and logs orphaned keys in dry-run mode. Set `SGRN_ORPHAN_GC_PURGE=1` to enable automatic deletion of verified orphans.

## Health & Integrity Checks

- `sgrn_datastore --verify-install --allow-insecure`: Checks PostgreSQL, schema, Garage bucket, and staged-service connectivity.
- `GET /api/v1/admin/audit-logs/verify`: Verifies the SHA-256 audit hash chain.
