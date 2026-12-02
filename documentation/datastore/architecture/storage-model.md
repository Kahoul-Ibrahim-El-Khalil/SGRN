---
title: Storage Model
description: Content-addressed SHA-512 objects, Zstd compression, virtual folders, and tenant namespaces.
section: architecture
audience:
  - developer
tags:
  - architecture
  - storage
  - sha512
order: 2
---

# Storage Model

## Content-Addressed Objects (`storage.objects`)

Uploaded file payloads are hashed over their original (pre-compression) bytes using **SHA-512** (base64url-encoded object keys, introduced in migration `010_sha512_content_hashes.sql`).

- Compressible MIME types are compressed with **Zstd** before upload to Garage S3.
- Encrypted uploads are encrypted with **AES-256-GCM** using keys from the SQLite key provider (`storage.encryption_key_db`).
- Multiple `storage.files` or `storage.file_versions` rows can reference the same immutable `storage.objects` blob.

## Virtual Hierarchy (`storage.folders` & `storage.files`)

Directory trees and filenames live in PostgreSQL rather than S3 key prefixes, enabling atomic folder renames/moves and fast paginated listings (`GET /api/v1/storage/drive/list`) without listing S3 buckets.
