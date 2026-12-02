---
title: Organisation Management
description: Create, configure, and suspend tenant organisations (platform administrators only).
section: administration
audience:
  - admin
tags:
  - organisations
  - multi-tenancy
  - platform-admin
order: 1
related_route: /admin?tab=organisations
---

# Organisation Management

An **organisation** (`core.organisations`) is the top-level tenant boundary in SGRN Datastore. Users, domains, automated services, permissions, and storage namespaces are strictly isolated per organisation.

## Required Privileges

- **Organisation Admins** (`OrgAdminFilter`) can **view** their own organisation (`GET /api/v1/admin/organisations`).
- **Platform Admins** (`PlatformAdminFilter`) are required to **create** organisations (`POST /api/v1/admin/organisations`) or **update** their description, default domain, or lifecycle status (`PATCH /api/v1/admin/organisations/{id}`).

## Creating an Organisation

1. Open **Admin → Organisations**.
2. Provide the organisation **name**, optional **description**, and optional **default domain**.
3. Optionally bootstrap an **initial organisation admin** (email, name, password) in the same atomic transaction.
4. Submit to create the organisation, its default domain, and the initial admin assignment.

## Suspending an Organisation

Transitioning an organisation's status to `suspended` via `PATCH /api/v1/admin/organisations/{id}` immediately blocks new sign-ins and terminates active sessions for users belonging to that organisation.

> [!WARNING]
> Suspending an organisation revokes all live sessions for its members immediately. Ensure operators are notified before changing lifecycle status.
