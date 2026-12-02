---
title: Encryption at Rest
description: Encrypt sensitive files with AES-256-GCM and understand domain encryption policies.
section: user-guide
audience:
  - user
  - admin
  - operator
tags:
  - encryption
  - aes-256-gcm
  - security
order: 5
related_route: /drive
---

# Encryption at Rest

SGRN Datastore supports authenticated **AES-256-GCM** encryption at rest for files uploaded through the resumable upload pipeline.

## Domain Encryption Policies

Each domain (`core.domains.encryption_policy`) enforces one of three policies:

| Policy     | Behavior                                                                                            |
| :--------- | :-------------------------------------------------------------------------------------------------- |
| `none`     | Encryption requests are **rejected**. Files are stored unencrypted (Zstd-compressed if applicable). |
| `optional` | Users and CLI clients may choose whether to encrypt each upload.                                    |
| `required` | Every upload in the domain **must** be encrypted; unencrypted upload requests are rejected.         |

## Encrypting Files

- **Web Dashboard**: Toggle **Encrypt uploads** in the Drive toolbar before uploading.
- **CLI (`datastore_shell`)**: Pass `--encrypt` to `rput`:
  ```bash
  rput ./secrets.csv /finance/secrets.csv --encrypt
  ```
- **HTTP API**: Set `"encrypt": true` in the `POST /api/v1/storage/upload/init` JSON body.

## Key Management & Envelope Encryption

- Data Encryption Keys (DEKs) are managed by the server-side SQLite key provider (`storage.encryption_key_db`, configured in `sgrn.json`).
- **Envelope Encryption (`kek-aes256gcm`)**: When `SGRN_KEK_HEX` (64 hex characters) or `SGRN_KEK_FILE` (32 raw bytes or 64 hex characters) is set, every newly created DEK is wrapped with AES-256-GCM before being persisted to `keys.db`. If a key was wrapped with `kek-aes256gcm` and the Master KEK is missing or mismatched, `SqliteKeyProvider` fails closed.
- Decryption happens transparently on authorized `GET /api/v1/storage/files` and version download requests.
- **Important**: Back up the SQLite key store (and your Master KEK) alongside your PostgreSQL database and Garage buckets—losing the key store or KEK makes encrypted objects unrecoverable. See [Backup & Restore](../operations/backup-restore.md).
