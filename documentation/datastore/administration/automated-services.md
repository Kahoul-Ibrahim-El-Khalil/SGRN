---
title: Automated Services
description: Register machine-to-machine services, manage operational status, edit metadata, and rotate tokens.
section: administration
audience:
  - admin
  - operator
tags:
  - automated-services
  - tokens
  - rotation
order: 4
related_route: /admin?tab=automated_service
---

# Automated Services

**Automated Services** (`core.automated_services`) are non-human machine clients—such as `sgrn_gateway` edge nodes or ingestion pipelines—that authenticate using a `token` and `secret` pair.

## Registering a Service

1. Open **Admin → Services**.
2. Provide a service **name**, **kind** (e.g. `gateway`, `plc`, `ingest`), optional **domain**, optional **initial storage cap**, and JSON **metadata**.
3. Submit (`POST /api/v1/admin/automated-services/register`).

> [!IMPORTANT]
> The server stores only a bcrypt hash of `token_secret`. The raw `secret` is returned **exactly once** upon registration or rotation—copy it immediately.

## Operational Status

Use `PATCH /api/v1/admin/automated-services/{id}/status` to set a service's operational status:

- `active`: Normal operation.
- `degraded`, `maintenance`, `offline`: Any non-`active` status **immediately revokes** the service's active credentials and sessions.

## Rotating Tokens & Updating Metadata

- **Rotate Token** (`POST /api/v1/admin/automated-services/rotate-token`): Generates a new `token` and `secret`, invalidating the previous credentials.
- **Update Metadata** (`PATCH /api/v1/admin/automated-services/{id}/metadata`): Merges JSONB metadata and updates the description.
- **Soft Delete** (`DELETE /api/v1/admin/automated-services/{id}`): Decommissions the service and revokes its sessions.
