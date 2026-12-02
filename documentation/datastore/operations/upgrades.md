---
title: Upgrades & Schema Migrations
description: Safely upgrade sgrn_datastore binaries and apply ordered SQL migrations without data loss.
section: operations
audience:
  - operator
tags:
  - upgrades
  - migrations
  - postgres
order: 4
---

# Upgrades & Schema Migrations

> [!CAUTION]
> Never run `sgrn_datastore --init-db` on an existing deployment—`--init-db` **drops and recreates** the database. Use the numbered SQL migrations in `sgrn/lib/datastore/migrations/` instead.

## Standard Upgrade Procedure

1. **Back up** PostgreSQL, Garage data, and the encryption key store.
2. **Stop** `SGRN-datastore.service`:
   ```bash
   sudo systemctl stop SGRN-datastore
   ```
3. **Apply any new migrations** in numeric order (`001` through `013+`) as a PostgreSQL superuser:
   ```bash
   psql -U postgres -d sgrn -v ON_ERROR_STOP=1 \
     -f sgrn/lib/datastore/migrations/013_index_search_acl.sql
   ```
4. **Install** the new `sgrn_datastore` binary (which includes updated embedded dashboard assets).
5. **Verify & Start**:
   ```bash
   sgrn_datastore --verify --config /etc/sgrn/sgrn.json
   sudo systemctl start SGRN-datastore
   ```

See `sgrn/lib/datastore/migrations/README.md` for release-specific migration notes (such as `007_lowercase_domain_namespace.sql`, `008_admin_ui_support.sql`, and `010_sha512_content_hashes.sql`).
