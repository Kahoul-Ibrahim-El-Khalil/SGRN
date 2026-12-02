---
title: File Management & Canonical Names
description: Organize folders, move and copy files across namespaces, and understand canonical storage paths.
section: user-guide
audience:
  - user
  - developer
tags:
  - files
  - folders
  - paths
order: 2
related_route: /drive
---

# File Management & Canonical Names

## Virtual Folders

SGRN Datastore models directories in PostgreSQL (`storage.folders`) rather than relying on S3 key prefixes alone. Moving or renaming a folder updates its metadata atomically without re-uploading underlying objects.

### Creating, Moving, Copying, and Deleting

- **Create Folder**: Click **New Folder** in the toolbar (`POST /api/v1/storage/drive/mkdir`).
- **Rename / Move**: Use the row action menu or selection bar (`PATCH /api/v1/storage/drive/move`).
- **Copy**: Copy a file (or a specific version of a file) or recursively copy a folder to another directory or domain (`POST /api/v1/storage/drive/copy`).
- **Delete**: Delete a file or folder (`DELETE /api/v1/storage/drive/delete`). Object garbage collection is decoupled from file deletion; see [Monitoring & Orphans](../operations/monitoring.md).

## Canonical Storage Names (CLI & API)

When addressing files outside the web UI (such as in `datastore_shell` or automated scripts), Datastore supports canonical authority syntax:

- `/` separates storage paths.
- `.` separates domain levels (must be **lower-case** only: `production.line1` is valid; `Production.Line1` is rejected).
- **Organisation-domain files**:
  `/file/<path>/<name>@<organisation>-<domain>[.<subdomain>...]`
- **User-owned files**:
  `/file/<path>/<name>@<organisation>-<user>@<mail-domain>`

> [!IMPORTANT]
> The organisation segment is resolved against your authenticated session. Changing the authority text cannot access another organisation.

Explicit `/domains/...` and `/users/...` paths remain supported for compatibility.
