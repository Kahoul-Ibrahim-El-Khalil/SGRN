---
title: Administration & Query API
description: Complete reference for /api/v1/admin/*, /api/v1/endpoints, and /api/v1/query/* routes.
section: api
audience:
  - admin
  - developer
tags:
  - api
  - admin
  - query
order: 7
related_route: /admin
---

# Administration & Query API

All `/api/v1/admin/*` routes require `UserAuthFilter` plus either `OrgAdminFilter` (`admin_level >= 2`, scoped to the caller's organisation) or `PlatformAdminFilter` (`admin_level == 3`, fleet-wide).

## Users & Services

| Method   | Route                                            | Min Level | Purpose                                               |
| :------- | :----------------------------------------------- | :-------- | :---------------------------------------------------- |
| `GET`    | `/api/v1/admin/status`                           | Org       | Admin session & runtime status probe                  |
| `GET`    | `/api/v1/admin/users`                            | Org       | List organisation users                               |
| `POST`   | `/api/v1/admin/users/register`                   | Org       | Register a new user                                   |
| `PATCH`  | `/api/v1/admin/users/{id}/status`                | Org       | Set user status (`active` / `suspended` / `invited`)  |
| `POST`   | `/api/v1/admin/users/{id}/password`              | Org       | Reset user password (revokes sessions)                |
| `DELETE` | `/api/v1/admin/users/{id}`                       | Org       | Soft-delete user (revokes sessions)                   |
| `POST`   | `/api/v1/admin/automated-services/register`      | Org       | Create automated service (returns `secret` once)      |
| `PATCH`  | `/api/v1/admin/automated-services/{id}/metadata` | Org       | Merge JSONB metadata and description                  |
| `PATCH`  | `/api/v1/admin/automated-services/{id}/status`   | Org       | Set `active` / `degraded` / `maintenance` / `offline` |
| `POST`   | `/api/v1/admin/automated-services/rotate-token`  | Org       | Rotate service token & secret                         |
| `DELETE` | `/api/v1/admin/automated-services/{id}`          | Org       | Soft-delete service                                   |

## Organisations, Domains & Permissions

| Method                    | Route                                         | Min Level    | Purpose                                                       |
| :------------------------ | :-------------------------------------------- | :----------- | :------------------------------------------------------------ |
| `GET`                     | `/api/v1/admin/organisations`                 | Org          | List organisations (org admins see only their own)            |
| `POST`                    | `/api/v1/admin/organisations`                 | **Platform** | Create organisation + default domain + optional initial admin |
| `PATCH`                   | `/api/v1/admin/organisations/{id}`            | **Platform** | Update description, default domain, or status                 |
| `POST`                    | `/api/v1/admin/domains/{id}/rename`           | Org          | Rename domain and re-label sub-tree                           |
| `POST`                    | `/api/v1/admin/domains/{id}/move`             | Org          | Re-parent domain (including back to root)                     |
| `GET` / `POST` / `DELETE` | `/api/v1/admin/permissions`                   | Org          | List, grant, or revoke domain permissions                     |
| `GET` / `POST`            | `/api/v1/admin/roles`                         | Org          | List or create RBAC roles                                     |
| `PUT` / `DELETE`          | `/api/v1/admin/roles/{id}`                    | Org          | Update or delete an RBAC role                                 |
| `GET`                     | `/api/v1/admin/roles/assignments`             | Org          | List current role assignments                                 |
| `POST`                    | `/api/v1/admin/roles/assign`, `/roles/revoke` | Org          | Assign or revoke role (self-targeting refused)                |
| `POST` / `DELETE`         | `/api/v1/admin/admin-assignments`, `/{id}`    | Org          | Grant or revoke delegated admin assignments                   |
| `GET` / `POST` / `DELETE` | `/api/v1/admin/index-acl`                     | Org          | Manage search/index ACL rules                                 |

## Quotas, Audit, Sessions, Webhooks & Storage Admin

| Method                    | Route                                                   | Min Level                     | Purpose                                                     |
| :------------------------ | :------------------------------------------------------ | :---------------------------- | :---------------------------------------------------------- |
| `GET`                     | `/api/v1/admin/quotas`                                  | Org                           | Quota ledger (`?kind=user\|service\|organisation\|domain`)  |
| `PUT`                     | `/api/v1/admin/quotas`                                  | Org                           | Unified quota update                                        |
| `PUT`                     | `/api/v1/admin/quotas/user/{id}`                        | Org                           | Update user storage/entry/rate caps                         |
| `PUT`                     | `/api/v1/admin/quotas/service/{id}`                     | Org                           | Update service storage/entry/rate caps                      |
| `PUT`                     | `/api/v1/admin/quotas/organisation`                     | Org / **Platform** (`?name=`) | Update organisation caps                                    |
| `PUT`                     | `/api/v1/admin/quotas/domain/{id}`                      | Org                           | Update domain namespace caps                                |
| `GET`                     | `/api/v1/admin/audit-logs`                              | Org                           | Query tamper-evident audit logs                             |
| `GET`                     | `/api/v1/admin/audit-logs/verify`                       | Org                           | Verify audit hash chain                                     |
| `DELETE`                  | `/api/v1/admin/audit-logs`                              | **Platform**                  | Purge audit logs                                            |
| `GET`                     | `/api/v1/admin/metaprobe/sessions`                      | Org                           | List active sessions                                        |
| `DELETE`                  | `/api/v1/admin/metaprobe/sessions/{id}`                 | Org                           | Revoke live session by token                                |
| `GET` / `POST` / `DELETE` | `/api/v1/admin/webhooks`, `/{id}`                       | Org                           | Manage event webhooks                                       |
| `GET`                     | `/api/v1/admin/storage/overview`, `/search`, `/orphans` | Org                           | Garage & DB census, hash search, orphan scan                |
| `POST`                    | `/api/v1/admin/storage/orphans/purge`                   | **Platform**                  | Purge `garage_only` orphan keys (`dry_run` defaults `true`) |
| `GET` / `POST` / `DELETE` | `/api/v1/admin/storage/formats`                         | Org                           | Manage allowed file format catalog                          |
| `GET` / `PUT`             | `/api/v1/admin/system/config`                           | **Platform**                  | Read/update sanitized `sgrn.json` settings                  |
| `GET`                     | `/api/v1/admin/analytics/overview`, `/breakdown`        | Org                           | Storage analytics and timeseries                            |
| `GET`                     | `/api/v1/admin/indexing/jobs`, `/events`                | Org                           | Inspect indexing jobs and SSE stream                        |
| `ANY`                     | `/api/v1/admin/garage(/.*)?`                            | **Platform**                  | Reverse proxy to Garage Admin UI                            |

## Lookup & Query Routes

- `GET /api/v1/endpoints` (`UserAuthFilter`): Cached endpoint catalog.
- `GET /api/v1/query/organisations` _(Requires authentication)_: List `{id, name}` pairs for authenticated administration workflows.
- `GET /api/v1/query/statuses` _(Requires authentication)_: List allowed user statuses (`active`, `suspended`, `invited`).
- `GET /api/v1/query/user/info?userId=<id>` (`UserAuthFilter`): Fetch user profile details.
- `POST /api/v1/query/user/info` (`UserAuthFilter`): Update caller's `first_name`, `family_name`, `phone_number`.
