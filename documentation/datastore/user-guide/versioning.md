---
title: File Versioning & Retention
description: Inspect version history, download historical revisions, restore prior versions, and prune old snapshots.
section: user-guide
audience:
  - user
  - admin
tags:
  - versioning
  - history
  - retention
order: 4
related_route: /drive
---

# File Versioning & Retention

Every upload to an existing file path creates a new immutable version (`storage.file_versions`) rather than overwriting history.

## How Versions Are Stored

SGRN Datastore uses an **anchor-delta** versioning model:

- **FULL / CHECKPOINT**: Complete file snapshot stored as a content-addressed object.
- **DELTA**: Compact binary delta against a preceding anchor, minimizing storage overhead for incremental edits.
- A background **version compactor** (`startVersionCompactor`) periodically consolidates long delta chains into fresh checkpoints.

## Working with Versions in the Dashboard

1. Open **Drive** and click **Details** on any file.
2. Expand **Version history**.
3. Each version displays its version number (`v1`, `v2`, ...), timestamp, logical size, storage kind (`FULL`, `CHECKPOINT`, `DELTA`), and encryption badge.
4. Available actions:
   - **Download**: Retrieve the exact logical bytes of any historical version (`GET /api/v1/storage/files/versions?path=...&version=N`).
   - **Restore** (requires write permission): Promotes a historical version to a **new current version** (`POST /api/v1/storage/files/versions/restore`) without destroying intermediate history.
   - **Keep newest N / Prune** (requires delete permission): Permanently deletes versions older than the newest `N` (`DELETE /api/v1/storage/files/versions?path=...&keep=N`).

> [!CAUTION]
> Pruning versions (`DELETE /api/v1/storage/files/versions?keep=N`) permanently removes older version records and cannot be undone.

## CLI & API Equivalents

- **CLI**: `versions <path>`, `vget <path> <version> <local>`, `vrestore <path> <version>`, `vtrim <path> <keep>`
- **API**: See [Versioning API](../api/versioning.md).
