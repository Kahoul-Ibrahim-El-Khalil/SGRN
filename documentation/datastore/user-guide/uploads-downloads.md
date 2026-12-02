---
title: Uploads, Downloads & Limits
description: Direct uploads, resumable chunked transfers, HTTP Range downloads, and server-enforced limits.
section: user-guide
audience:
  - user
  - developer
tags:
  - uploads
  - downloads
  - resumable
  - range
order: 3
related_route: /drive
---

# Uploads, Downloads & Limits

## Upload Modes

SGRN Datastore supports two upload paths, automatically selected by the web dashboard and CLI:

| Mode                  | Threshold               | Endpoints                                                            | Best For                                            |
| :-------------------- | :---------------------- | :------------------------------------------------------------------- | :-------------------------------------------------- |
| **Direct Upload**     | `< 5 MB` (configurable) | `POST /api/v1/storage/files`                                         | Small files, quick scripts                          |
| **Resumable Chunked** | `>= 5 MB`               | `POST /api/v1/storage/upload/init` → `PUT /chunk` → `POST /complete` | Large files, unreliable networks, encrypted uploads |

### Resumable Chunked Upload Flow

1. **Initialize** (`POST /api/v1/storage/upload/init`): Declare `path`, `scope`, `total_size`, `chunk_size`, `mime_type`, and optional `encrypt: true`. Returns an `upload_id` and `total_chunks`.
2. **Upload Chunks** (`PUT /api/v1/storage/upload/chunk?upload_id=...&chunk_index=0`): Stream binary chunks sequentially or resume from the last acknowledged index.
3. **Query Progress** (`GET /api/v1/storage/upload/status?upload_id=...`): Retrieve `uploaded_chunks` to resume after a network drop.
4. **Finalize** (`POST /api/v1/storage/upload/complete`): Verifies all chunks, computes the SHA-512 content hash, applies Zstd compression (for compressible MIME types) and optional AES-256-GCM encryption, and commits the file + version row.
5. **Abort** (`DELETE /api/v1/storage/upload/abort?upload_id=...`): Cancels an in-progress upload and cleans up temporary state.

## Resumable & Range Downloads

- **Single File Download** (`GET /api/v1/storage/files?path=...&scope=...`): Supports standard `Range: bytes=start-end` headers and returns `206 Partial Content` with `Accept-Ranges: bytes` and `Content-Range`.
- **Recursive Zip Download** (`GET /api/v1/storage/drive/zip?path=...&scope=...`): Streams a directory tree as a `.zip` archive.
- **Presigned URLs** (`GET /api/v1/storage/files/presign`): Generates a time-limited S3 presigned URL for direct object retrieval.

## Limits & Constraints

Query `GET /api/v1/storage/info` (public, unauthenticated) to inspect live server limits:

- `max_file_size_mb` (default `500` MB)
- `preferred_chunk_size_mb` (default `5` MB)
- `allowed_extensions` / format catalog restrictions (`storage.formats.is_allowed`)
- Per-actor and per-domain storage/entry quotas (enforced at commit time).
