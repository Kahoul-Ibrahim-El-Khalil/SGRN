---
title: Generated CRUD Views
description: Compile-time generated REST endpoints for domains, users, automated services, permissions, and admin assignments.
section: api
audience:
  - developer
tags:
  - api
  - crud
  - codegen
order: 8
---

# Generated CRUD Views

SGRN Datastore generates type-safe REST-over-Postgres handlers at build time from `sgrn/lib/datastore/crud/manifest.json` (`RegisteredViews.cpp`).

## Registered Resources

| Resource                    | Base Path                         | Operations                                   | Auth Filters                                          |
| :-------------------------- | :-------------------------------- | :------------------------------------------- | :---------------------------------------------------- |
| **Domains**                 | `/api/v1/domains`                 | `GET` (list, get), `POST`, `PATCH`, `DELETE` | `UserAuthFilter` (reads); + `OrgAdminFilter` (writes) |
| **Users**                   | `/api/v1/users`                   | `GET` (list, get), `PATCH`                   | `UserAuthFilter` + `OrgAdminFilter`                   |
| **Automated Services**      | `/api/v1/automated-services`      | `GET` (list, get), `PATCH`                   | `UserAuthFilter` + `OrgAdminFilter`                   |
| **User Domain Permissions** | `/api/v1/user-domain-permissions` | `GET` (list, get)                            | `UserAuthFilter` + `OrgAdminFilter`                   |
| **Admin Assignments**       | `/api/v1/admin-assignments`       | `GET` (list, get)                            | `UserAuthFilter` + `OrgAdminFilter`                   |

> [!NOTE]
> Sensitive columns (such as `token`, `password`, `storage_limit`, `entry_count_limit`, and domain `name`/`parent_id`) are marked `insertable: false` / `updatable: false` in `manifest.json` so they can only be modified through audited hand-written admin routes.

## Filtering & Pagination

List endpoints accept:

- `limit` (default `50`, max `500`), `offset` (default `0`), `order`
- Column filters using `filter[<col>][<op>]=<value>` or `<col>_<op>=<value>` where `<op>` is one of the manifest-allowed operators (`eq`, `in`, `like`).

For the full generated wire format and SQL codegen details, see [CRUD Views Deep Dive](../crud_views.md).
