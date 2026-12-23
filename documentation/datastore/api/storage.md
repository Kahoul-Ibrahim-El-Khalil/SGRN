---
title: Storage & Resumable Transfers API
description: Direct file upload/download, HTTP Range requests, resumable chunked uploads, presigned URLs, and automated-service objects.
section: api
audience:
  - developer
tags:
  - api
  - storage
  - uploads
  - downloads
order: 3
---

# Storage & Resumable Transfers API

## Server Storage Constraints

`GET /api/v1/storage/info` _(Public)_

Returns server limits (`max_file_size_mb`, `preferred_chunk_size_mb`, allowed formats, etc.).

## Direct File Upload & Download (User)

- **Upload**: `POST /api/v1/storage/files?scope=<scope>` (`UserAuthFilter` + `DecompressionFilter`)
  Send `multipart/form-data` with a `path` field containing the complete remote
  path and a `file` part. The direct endpoint is the recommended default for
  ordinary files.
- **Download**: `GET /api/v1/storage/files?path=<remote_path>&scope=<scope>` (`UserAuthFilter`)
  Supports `Range: bytes=<start>-<end>` and returns `206 Partial Content` with `Accept-Ranges: bytes` and `Content-Range`.

```bash
# Range download (first 1 MiB)
curl -H "Authorization: Bearer $TOKEN" \
  -H "Range: bytes=0-1048575" \
  "https://datastore.example.com/api/v1/storage/files?path=/data/dump.bin&scope=personal" \
  --output part0.bin
```

## Resumable Chunked Uploads

All chunked upload routes require `UserAuthFilter`:

| Method         | Route                             | Purpose                                                                                                                           |
| :------------- | :-------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------- |
| `POST`         | `/api/v1/storage/upload/init`     | Initialize session (`path`, `scope`, `total_size`, `chunk_size`, `mime_type`, optional `encrypt`) → `{ upload_id, total_chunks }` |
| `PUT` / `POST` | `/api/v1/storage/upload/chunk`    | Upload binary chunk (`upload_id`, `chunk_index` query params)                                                                     |
| `GET`          | `/api/v1/storage/upload/status`   | Query `uploaded_chunks` for `upload_id`                                                                                           |
| `POST`         | `/api/v1/storage/upload/complete` | Assemble chunks, hash (SHA-512), compress/encrypt, commit file                                                                    |
| `DELETE`       | `/api/v1/storage/upload/abort`    | Cancel upload session and clean up temporary state                                                                                |

## Presigned URLs

`GET /api/v1/storage/files/presign?file_id=<id>&action=get&expiry=<seconds>` _(Requires `UserAuthFilter`)_

Returns a time-limited S3 presigned URL for direct download of an unencrypted
file owned by the caller. Path-based access should use the normal download
endpoint; presigning is intended for direct object transfer.

## Automated-Service Storage & Objects

Protected by `AutomatedServiceAuthFilter`:

- `GET /api/v1/storage/automated-service/files?path=<path>` — Download service file (supports `Range`).
- `POST /api/v1/storage/automated-service/files?path=<path>` — Upload service file (supports `Content-Encoding: zstd`).
- `GET /api/v1/storage/automated-service/metadata` — Query file metadata.
- `POST /api/v1/automated-service/objects` — Register/create object record.
- `GET /api/v1/automated-service/objects` — List objects owned by the service.
- `PATCH /api/v1/automated-service/objects/{name}` — Rename object (`{ "new_name": "..." }`).
- `DELETE /api/v1/automated-service/objects/{name}` — Delete object by name.
