---
title: Audit Logs & Verification
description: Query tamper-evident hash-chained audit logs, verify chain integrity, and manage retention.
section: administration
audience:
  - admin
  - operator
tags:
  - audit
  - security
  - hash-chain
order: 9
related_route: /admin?tab=query_builder
---

# Audit Logs & Verification

SGRN Datastore records security-sensitive actions (authentication, session revocation, user/service/organisation lifecycle changes, permission grants, quota updates, and storage mutations) in a **tamper-evident, hash-chained audit log** (`audit_logs`).

## Querying Audit Logs

- **Endpoint**: `GET /api/v1/admin/audit-logs` (org-scoped for organisation admins; fleet-wide for platform admins).
- Supports filtering by action, actor, target, and time range.

## Verifying Hash-Chain Integrity

Every audit row stores a cryptographic SHA-256 hash linking it to the preceding row. To verify that no historical records were altered or deleted out-of-band:

- **API**: `GET /api/v1/admin/audit-logs/verify`
- **Dashboard**: Click **Verify Chain** in the Audit Logs view.

If verification detects a broken link or hash mismatch, it reports the exact sequence ID where tampering occurred.

## Purging Audit Logs (Platform Admin Only)

`DELETE /api/v1/admin/audit-logs` is restricted exclusively to **Platform Admins** (`PlatformAdminFilter`).

> [!CAUTION]
> Purging audit logs is a destructive cross-organisation operation that removes historical compliance evidence. Always export or back up audit records before purging.
