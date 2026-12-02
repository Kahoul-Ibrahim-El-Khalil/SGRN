---
title: Session Monitoring & Revocation
description: Inspect live MetaProbe user and service sessions and revoke compromised tokens immediately.
section: administration
audience:
  - admin
  - operator
tags:
  - sessions
  - metaprobe
  - security
order: 7
related_route: /admin?tab=storage
---

# Session Monitoring & Revocation

The **MetaProbe Session Probe** (`GET /api/v1/admin/metaprobe/sessions`) lists active authenticated sessions for your organisation, including session ID, actor identity, auth mode, domain, and client IP address.

## Revoking a Live Session

1. Locate the session row in the MetaProbe table (or via `datastore_shell` `sessions` command).
2. Click **REVOKE** (`DELETE /api/v1/admin/metaprobe/sessions/{token}`).
3. The backend:
   - Evicts the token from the in-memory `SessionStore` cache.
   - Marks/removes the session in `core.sessions` with reason `admin_revoked`.
   - Broadcasts a PostgreSQL `NOTIFY` so all `sgrn_datastore` instances drop the session immediately.
   - Records a `session.revoked` entry in the tamper-evident audit log.
