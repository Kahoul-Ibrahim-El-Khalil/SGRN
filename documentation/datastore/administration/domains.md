---
title: Domain Hierarchy & Policies
description: Create, rename, move, and configure encryption policies for hierarchical domains.
section: administration
audience:
  - admin
tags:
  - domains
  - namespaces
  - encryption
order: 2
related_route: /admin?tab=domains
---

# Domain Hierarchy & Policies

**Domains** (`core.domains`) represent hierarchical operational namespaces inside an organisation (for example, `production` → `production.line1` → `production.line1.cell2`).

## Naming Rules

- Domain labels must be **lower-case** only (enforced by database constraints and `007_lowercase_domain_namespace.sql`).
- Hierarchy levels are separated by `.` in canonical authority paths.
- Users may be **organisation-bound** (`domain = NULL`) or assigned to a specific lower-case domain.

## Common Operations

### Create a Domain

Use **Admin → Domains** (or `POST /api/v1/domains`) to create a root or child domain (`parent_id`) with an `encryption_policy` (`none`, `optional`, or `required`).

### Rename or Move a Domain

1. In **Admin → Domains**, select **Rename** (`POST /api/v1/admin/domains/{id}/rename`) or **Move** (`POST /api/v1/admin/domains/{id}/move`).
2. Renaming or re-parenting a domain (including moving a child domain back to root) automatically re-labels every authority and sub-tree path underneath it.

> [!NOTE]
> `name` and `parent_id` are intentionally non-updatable via the generated CRUD `PATCH /api/v1/domains/{id}` route so that sub-tree path re-labeling and audit logging are always executed by the dedicated `/rename` and `/move` endpoints.

## Encryption Policy

Set `encryption_policy` on a domain to `none`, `optional`, or `required` to control whether AES-256-GCM encryption is forbidden, permitted, or mandatory for uploads in that domain.
