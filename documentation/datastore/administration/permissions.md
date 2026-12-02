---
title: Permissions, Roles & RBAC
description: Manage domain permissions, dynamic RBAC roles, delegated admin assignments, and index ACLs.
section: administration
audience:
  - admin
tags:
  - permissions
  - rbac
  - roles
  - acl
order: 5
related_route: /admin?tab=permissions
---

# Permissions, Roles & RBAC

SGRN Datastore combines four complementary authorization layers, all scoped within an organisation:

1. **Domain Permissions** (`/api/v1/admin/permissions`): Grants `read`, `write`, `delete` (and subpath constraints) to a user or service on a specific domain.
2. **Dynamic RBAC Roles** (`/api/v1/admin/roles`): Reusable named permission bundles that can be created, updated, deleted, and assigned to users or services (`/assign`, `/revoke`).
3. **Delegated Admin Assignments** (`/api/v1/admin/admin-assignments`): Grants `org` or `domain`-scoped administrative privileges (`core.admin_assignments`).
4. **Index / Search ACLs** (`/api/v1/admin/index-acl`): Fine-grained access rules controlling which indexed documents a user or role can discover via `/api/v1/search`.

## Security Guardrails

- **Same-Organisation Enforcement**: Database triggers (`trg_assert_same_org`) and backend handlers reject any permission, role, or admin assignment that references a user or domain from another organisation.
- **No Self-Privilege Escalation**: Administrators cannot assign or revoke RBAC roles for their own account (`POST /api/v1/admin/roles/assign` refuses self-targeting).
- **Personal Namespace Permissions**: User personal-namespace read/write capabilities can be tuned per user in **Admin → Users**.
