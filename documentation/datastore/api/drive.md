---
title: Drive API
description: Virtual directory listing, folder creation, move, copy, delete, zip archives, bulk actions, and storage stats.
section: api
audience:
  - developer
tags:
  - api
  - drive
  - folders
order: 4
---

# Drive API

All Drive routes require `UserAuthFilter` and accept a `scope` parameter (`personal`, `domains`, `users`, `automated_services`, or `auto`).

| Method   | Route                            | Purpose                                                                                                      |
| :------- | :------------------------------- | :----------------------------------------------------------------------------------------------------------- |
| `GET`    | `/api/v1/storage/drive/list`     | List folders and files (`path`, `scope`, `page`, `limit`, `search`, `sort_by`, `sort_order`)                 |
| `POST`   | `/api/v1/storage/drive/mkdir`    | Create directory (`{ path, scope }`)                                                                         |
| `PATCH`  | `/api/v1/storage/drive/move`     | Move or rename a file or folder                                                                              |
| `POST`   | `/api/v1/storage/drive/copy`     | Copy a file (optionally by `version`), or recursively copy a folder                                          |
| `DELETE` | `/api/v1/storage/drive/delete`   | Delete a file or folder (`id`, `type`, `scope`)                                                              |
| `GET`    | `/api/v1/storage/drive/zip`      | Stream a directory tree as a `.zip` archive                                                                  |
| `POST`   | `/api/v1/storage/drive/bulk`     | Execute bulk move, copy, or delete operations                                                                |
| `GET`    | `/api/v1/storage/stats`          | Personal storage telemetry (`file_count`, `total_original_bytes`, `total_compressed_bytes`, `storage_limit`) |
| `GET`    | `/api/v1/storage/files/metadata` | Query detailed metadata from `storage.file_details`                                                          |
