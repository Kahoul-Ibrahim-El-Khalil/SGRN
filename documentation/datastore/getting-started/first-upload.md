---
title: First File Upload
description: Upload your first file using the Drive web interface, datastore_shell CLI, or curl.
section: getting-started
audience:
  - user
  - developer
tags:
  - upload
  - drive
  - cli
order: 4
related_route: /drive
---

# First File Upload

This guide walks through uploading a file to your **Personal** workspace using three interfaces.

## Prerequisites

- An active user account (`status = active`) with write permission in your personal namespace (enabled by default for active users).

## Option 1: Web Dashboard

1. Open **Drive** from the top navigation bar.
2. Confirm the scope tab is set to **Personal**.
3. Either:
   - Drag and drop one or more files (or an entire folder) anywhere onto the Drive window, **or**
   - Click **Upload Files** in the toolbar and select a file.
4. Files smaller than the resumable threshold (5 MB by default) upload in a single request (`POST /api/v1/storage/files`). Larger files automatically switch to resumable chunked uploads with a live progress panel in the bottom-right corner.

## Option 2: `datastore_shell` CLI

```bash
# Connect and authenticate
datastore_shell --url http://localhost:5001 --email alice@example.com

# Upload a small file
put ./report.pdf /documents/report.pdf

# Upload a large file using resumable chunks (5 MiB chunks, optional --encrypt)
rput ./archive.tar.gz /backups/archive.tar.gz --chunk-size 5242880
```

## Option 3: HTTP API (`curl`)

```bash
# 1. Sign in and capture your Bearer token
TOKEN=$(curl -s -X POST http://localhost:5001/api/v1/auth/user/signin \
  -H "Content-Type: application/json" \
  -d '{"email":"alice@example.com","password":"secret"}' | jq -r '.token')

# 2. Upload a file to your personal workspace
curl -X POST "http://localhost:5001/api/v1/storage/files?path=/documents/report.pdf&scope=personal" \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/octet-stream" \
  --data-binary @./report.pdf
```

## Next Steps

- Learn about [Resumable Uploads & Range Downloads](../user-guide/uploads-downloads.md).
- Explore [File Versioning](../user-guide/versioning.md) and [Encryption](../user-guide/encryption.md).
