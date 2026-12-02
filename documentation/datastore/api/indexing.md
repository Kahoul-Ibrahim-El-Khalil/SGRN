---
title: Indexing & Search API
description: Trigger document extraction, inspect indexing queues and SSE events, and query full-text or trigram search.
section: api
audience:
  - developer
  - admin
tags:
  - api
  - indexing
  - search
order: 6
related_route: /search
---

# Indexing & Search API

## Indexing Endpoints

Protected by `UserAuthFilter` + `IndexingAuthFilter` (except `/api/v1/admin/indexing/events`, which requires `OrgAdminFilter`):

| Method   | Route                           | Purpose                                                                                  |
| :------- | :------------------------------ | :--------------------------------------------------------------------------------------- |
| `POST`   | `/api/v1/indexing/bootstrap`    | Enqueue unindexed storage files for extraction (`organisation`, `domain`, `path_prefix`) |
| `POST`   | `/api/v1/indexing/index`        | Index a single file by `file_id` (optional `force: true`)                                |
| `POST`   | `/api/v1/indexing/pending`      | Process up to `limit` pending indexing jobs synchronously                                |
| `GET`    | `/api/v1/indexing/status`       | Return counts of `pending`, `processing`, `indexed`, `failed` documents                  |
| `GET`    | `/api/v1/indexing/queue`        | List queued indexing jobs                                                                |
| `DELETE` | `/api/v1/indexing/queue`        | Clear pending/failed indexing queue entries                                              |
| `DELETE` | `/api/v1/indexing/document`     | Remove an indexed document (`file_id`)                                                   |
| `GET`    | `/api/v1/admin/indexing/events` | Server-Sent Events (SSE) stream of live indexing progress (`OrgAdminFilter`)             |

## Search Endpoints

Protected by `UserAuthFilter` + `SearchAuthFilter` and filtered by `indexing.index_acl`:

| Method | Route                     | Purpose                                                                                                                           |
| :----- | :------------------------ | :-------------------------------------------------------------------------------------------------------------------------------- |
| `GET`  | `/api/v1/search`          | Search indexed documents via query parameters (`q`, `mode=fts\|trigram`, `domain`, `path_prefix`, `extension`, `limit`, `offset`) |
| `POST` | `/api/v1/search`          | Same search contract using a JSON request body                                                                                    |
| `GET`  | `/api/v1/search/document` | Fetch extracted text content and metadata for `file_id`                                                                           |
