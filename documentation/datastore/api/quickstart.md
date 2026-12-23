---
title: API Quick Start
description: The shortest reliable path from authentication to upload, download, and version restore.
section: api
audience:
  - developer
tags:
  - api
  - quickstart
  - upload
order: 2
---

# API Quick Start

This is the canonical integration path for a human user. Use `personal` unless
you have explicitly been granted access to another scope.

## 1. Sign in

```bash
BASE_URL=http://localhost:5001

TOKEN=$(curl -fsS -X POST "$BASE_URL/api/v1/auth/user/signin" \
  -H 'Content-Type: application/json' \
  -d '{"email":"alice@example.com","password":"your-password"}' \
  | jq -r '.token')
```

Send the token on every protected request:

```text
Authorization: Bearer $TOKEN
```

## 2. Upload a file

The simple upload endpoint uses `multipart/form-data`. The `path` form field
is the complete destination path, including the filename.

```bash
curl -fsS -X POST "$BASE_URL/api/v1/storage/files?scope=personal" \
  -H "Authorization: Bearer $TOKEN" \
  -F 'path=/documents/report.pdf' \
  -F 'file=@./report.pdf'
```

For large files, use the resumable workflow documented in
[Storage & Resumable Transfers](storage.md#resumable-chunked-uploads).

## 3. Download a file

```bash
curl -fSL "$BASE_URL/api/v1/storage/files?scope=personal&path=/documents/report.pdf" \
  -H "Authorization: Bearer $TOKEN" \
  -o report-downloaded.pdf
```

Partial downloads use a normal HTTP range:

```bash
curl -fSL "$BASE_URL/api/v1/storage/files?scope=personal&path=/documents/report.pdf" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Range: bytes=0-1048575' \
  -o report-first-megabyte.bin
```

## 4. Work with versions

List versions:

```bash
curl -fsS "$BASE_URL/api/v1/storage/files/versions?scope=personal&path=/documents/report.pdf" \
  -H "Authorization: Bearer $TOKEN"
```

Download version 2:

```bash
curl -fSL "$BASE_URL/api/v1/storage/files?scope=personal&path=/documents/report.pdf&version=2" \
  -H "Authorization: Bearer $TOKEN" \
  -o report-v2.pdf
```

Restore version 2 as a new current version:

```bash
curl -fsS -X POST "$BASE_URL/api/v1/storage/files/versions/restore" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"scope":"personal","path":"/documents/report.pdf","version_no":2}'
```

## Choosing an upload method

| Situation                    | Use                                                                       |
| ---------------------------- | ------------------------------------------------------------------------- |
| Small or ordinary file       | `POST /api/v1/storage/files` with multipart form data                     |
| Large or unreliable transfer | `/api/v1/storage/upload/init`, `/chunk`, `/complete`                      |
| Machine client               | Automated-service authentication and the automated-service storage routes |
| Browser/UI use               | Drive endpoints or the embedded dashboard                                 |

All API errors use the documented JSON error shape in [Error Handling](errors.md).
