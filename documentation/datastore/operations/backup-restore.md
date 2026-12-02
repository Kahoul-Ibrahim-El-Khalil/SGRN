---
title: Backup & Restore
description: Back up and restore PostgreSQL, Garage S3 data, and the SQLite encryption key store.
section: operations
audience:
  - operator
tags:
  - backup
  - restore
  - disaster-recovery
order: 3
---

# Backup & Restore

A complete SGRN Datastore backup requires **three** consistent artifacts:

1. **PostgreSQL database** (`sgrn`): Stores users, domains, permissions, virtual folders, file/version pointers, quotas, and audit logs.
2. **Garage S3 data directory**: Stores all content-addressed object blobs.
3. **SQLite encryption key database** (`storage.encryption_key_db`) & `sgrn.json`: Required to decrypt AES-256-GCM encrypted objects.

> [!CAUTION]
> Restoring PostgreSQL without matching Garage objects (or losing the SQLite encryption key store) leaves `storage.files` pointing to missing or undecryptable blobs. Always back up all three together.

## Built-in Backup Command

`sgrn_datastore` provides a `--backup` CLI mode (`sgrn/lib/datastore/include/sgrn/datastore/bootstrap/backup.hpp`) and `pg_dump` can be used for PostgreSQL snapshots:

```bash
# Logical PostgreSQL backup
pg_dump -Fc -U sgrn_datastore -d sgrn -f /var/backups/sgrn_$(date +%F).dump

# Built-in datastore backup helper
sgrn_datastore --backup --config /etc/sgrn/sgrn.json
```

After restoring to a host, always run `sgrn_datastore --verify --config /etc/sgrn/sgrn.json` before starting the service.
