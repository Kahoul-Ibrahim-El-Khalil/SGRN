---
title: Architecture Overview
description: High-level architecture of SGRN Datastore: Drogon HTTP server, PostgreSQL, Garage S3, and embedded React SPA.
section: architecture
audience:
  - developer
  - operator
tags:
  - architecture
  - drogon
  - postgres
  - garage
order: 1
---

# Architecture Overview

SGRN Datastore is a single-binary C++23 server (`sgrn_datastore`) built on Drogon, backed by PostgreSQL and Garage S3.

```text
  Browser / CLI / C++ SDK / Gateway
                 │
                 ▼  HTTP / HTTPS (Nginx TLS)
         ┌───────────────┐
         │ sgrn_datastore │  (Drogon C++23 + Embedded React SPA VFS)
         └───────┬───────┘
         ┌───────┴───────┐
         ▼               ▼
   ┌───────────┐   ┌───────────┐
   │ PostgreSQL│   │ Garage S3 │
   │ Metadata, │   │ Content-  │
   │ Auth, FTS │   │ Addressed │
   │ & Audit   │   │ Blobs     │
   └───────────┘   └───────────┘
```

## Key Subsystems

- **Embedded VFS (`sgrn::datastore::assets`)**: Serves the Vite single-file React dashboard (Zstd-compressed into `web_assets.hpp`), SQL init scripts (`sql_assets.hpp`), and default configs (`config_assets.hpp`).
- **Authentication & Session Cache**: `SessionStore` and `AdminLevelCache` with PostgreSQL `LISTEN`/`NOTIFY` invalidation across instances.
- **Storage & Versioning**: Content-addressed SHA-512 objects in Garage S3, Zstd streaming compression, AES-256-GCM encryption, and anchor-delta versioning.
- **Indexing & Search**: Docling document text extraction + PostgreSQL full-text (`tsvector`) and trigram (`pg_trgm`) search with `index_acl` enforcement.
