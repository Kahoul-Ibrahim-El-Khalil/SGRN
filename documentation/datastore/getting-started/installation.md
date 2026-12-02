---
title: Installation & Build
description: Prerequisites, building SGRN Datastore with xmake, and initializing the database and object store.
section: getting-started
audience:
  - operator
  - developer
tags:
  - installation
  - build
  - xmake
order: 1
---

# Installation & Build

## Prerequisites

- **Compiler & Build System**: GCC / Clang with C++23 support, `xmake` (>= 2.8.5), Python 3.11+ (with `zstandard` for embedded VFS compression).
- **Frontend Toolchain**: `bun` (for building the embedded React dashboard under `sgrn/web/datastore/`).
- **Runtime Dependencies**: PostgreSQL 15+ (with `pgcrypto` and `pg_trgm` extensions), Garage S3 (v1.x or compatible S3 endpoint), OpenSSL, Zstd, SQLite3.

## Building from Source

Configure and build the Datastore server (`sgrn_datastore`) and CLI (`datastore_shell`):

```bash
# Native static release build (recommended for production)
xmake f -p linux -m release --datastore=y -y
xmake build sgrn_datastore datastore_shell
```

For development with shared libraries and debug symbols:

```bash
xmake f -k shared -m debug --datastore=y -y
xmake build sgrn_datastore datastore_shell
```

During the build, `xmake` automatically:

1. Runs ORM and CRUD view code generation (`generate_orm.py`, `generate_views.py`).
2. Builds the React dashboard (`bun run build` in `sgrn/web/datastore/`), including this Markdown documentation.
3. Compresses the dashboard, SQL schemas, and default configs into C++ VFS headers via `scripts/generate_embedded_assets.py`.

## Database & Storage Initialisation

> [!CAUTION]
> Running `--init-db` **drops and recreates** the target PostgreSQL database from the embedded schema. Never run `--init-db` on an existing production database; use [Upgrades & Migrations](../operations/upgrades.md) instead.

On a fresh host, initialize the PostgreSQL schema and default configuration:

```bash
# 1. Generate default configuration and secrets (interactive wizard or non-interactive)
sgrn_datastore --config-gen

# 2. Initialize a fresh database (destructive on existing DB!)
sgrn_datastore --init-db --config /etc/sgrn/sgrn.json

# 3. Verify connectivity, schema, and Garage S3 bucket
sgrn_datastore --verify --config /etc/sgrn/sgrn.json
```

## Development Environment (`bun run dev`)

For local frontend + backend development, `sgrn/web/datastore/dev.ts` provisions an isolated `sgrn_dev` database and a local Garage instance automatically:

```bash
cd sgrn/web/datastore
bun run dev
# Pass --fresh to wipe and re-seed the dev database and Garage state:
bun run dev -- --fresh
```

This starts `sgrn_datastore` on port `5001` and Vite HMR on `http://localhost:5173`.
