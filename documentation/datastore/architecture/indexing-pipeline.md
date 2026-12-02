---
title: Indexing & Search Pipeline
description: Docling text extraction, async indexing queue, FTS/trigram search, and index_acl enforcement.
section: architecture
audience:
  - developer
  - admin
tags:
  - architecture
  - indexing
  - search
  - docling
order: 5
related_route: /search
---

# Indexing & Search Pipeline

When built with Docling enabled (`SGRN_HAS_DOCLING`), SGRN Datastore extracts searchable text from stored files into PostgreSQL (`indexing.documents` and content blobs).

## Pipeline Stages

1. **Enqueue**: Files are queued individually (`POST /api/v1/indexing/index`) or in bulk (`POST /api/v1/indexing/bootstrap`).
2. **Extract & Tokenize**: `IndexingService` fetches the object from Garage (decrypting/decompressing as needed), extracts text, and updates `tsvector` + trigram indexes.
3. **Live Progress**: `GET /api/v1/admin/indexing/events` streams Server-Sent Events (SSE) to the dashboard.
4. **ACL-Filtered Search**: `GET`/`POST /api/v1/search` (`fts` or `trigram` mode) enforces `indexing.index_acl` (`013_index_search_acl.sql`) so users only see documents they are permitted to search.
