---
title: Versioning API
description: List, download, restore, and trim immutable file versions.
section: api
audience:
  - developer
tags:
  - api
  - versioning
order: 5
---

# Versioning API

All versioning routes require `UserAuthFilter`.

## List or Download Versions

`GET /api/v1/storage/files/versions?path=<path>&scope=<scope>[&version=<N>]`

- Without `version`: Returns `{ versions: FileVersionInfo[] }` ordered newest-first.
- With `version=N`: Streams the exact logical bytes of version `N` (reconstructing deltas and decrypting if needed).

## Restore a Version

`POST /api/v1/storage/files/versions/restore`

```json
{
  "path": "/reports/q4.csv",
  "scope": "personal",
  "version_no": 2,
  "comment": "Revert accidental overwrite"
}
```

Creates a **new current version** from version `version_no`; existing history is preserved.

## Trim Old Versions

`DELETE /api/v1/storage/files/versions?path=<path>&scope=<scope>&keep=<N>`

Permanently deletes all versions older than the newest `N` versions (`N >= 1`).
