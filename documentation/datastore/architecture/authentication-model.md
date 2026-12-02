---
title: Authentication & Authorization Model
description: SessionStore, AdminLevelCache, Drogon filters, and multi-tenant isolation.
section: architecture
audience:
  - developer
tags:
  - architecture
  - auth
  - rbac
order: 4
---

# Authentication & Authorization Model

## Token Validation

1. `UserAuthFilter` and `AutomatedServiceAuthFilter` extract `Authorization: Bearer <uuid>` and synchronously reject malformed non-UUID tokens before spawning async work.
2. `SessionStore::getSession(token)` checks the in-process RAM cache and falls back to PostgreSQL `core.sessions`.
3. Session revocation broadcasts a PostgreSQL `NOTIFY` so all `sgrn_datastore` instances evict revoked tokens immediately.

## Admin Level Resolution

`AdminLevelCache::resolveAdminLevel(user_id, org, domain_id, email)` evaluates:

- `core.admin_level(...)` in PostgreSQL (`NONE = 0`, `DOMAIN = 1`, `ORG = 2`, `PLATFORM = 3`).
- `auth.platform_admins` bootstrap list in `sgrn.json` (exact case-insensitive email match).

`OrgAdminFilter` requires `admin_level >= 2` and rejects cross-organisation targeting; `PlatformAdminFilter` requires `admin_level == 3`.
