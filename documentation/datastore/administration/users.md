---
title: User Administration
description: Register users, manage lifecycle status, reset passwords, and soft-delete accounts.
section: administration
audience:
  - admin
tags:
  - users
  - lifecycle
  - passwords
order: 3
related_route: /admin?tab=user
---

# User Administration

Organisation and platform administrators manage human user accounts (`core.users`) from **Admin → Users**.

## Registering a User

1. Navigate to **Admin → Users**.
2. Fill in **First name**, **Family name**, **Email**, **Initial password**, **Organisation**, **Status** (`active`, `suspended`, `invited`), and **Domain**.
3. Submit (`POST /api/v1/admin/users/register`).

## Lifecycle Status & Session Revocation

| Status      | Can Sign In? | Effect of Transition                                        |
| :---------- | :----------- | :---------------------------------------------------------- |
| `active`    | Yes          | Normal access subject to domain permissions and RBAC roles. |
| `invited`   | No           | Account exists but cannot sign in until activated.          |
| `suspended` | No           | Immediately revokes all live sessions (`reason = revoked`). |

> [!NOTE]
> Self-status changes and self-deletion are refused server-side so an administrator cannot accidentally lock themselves out.

## Resetting Passwords & Soft-Deleting

- **Reset Password** (`POST /api/v1/admin/users/{id}/password`): Sets a new password and immediately revokes the user's active sessions.
- **Soft Delete** (`DELETE /api/v1/admin/users/{id}`): Marks `deleted_at` and revokes active sessions while preserving audit trail integrity.
