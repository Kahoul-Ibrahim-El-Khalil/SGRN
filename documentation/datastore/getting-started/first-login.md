---
title: First Login & Profile Setup
description: Sign in to the SGRN Datastore dashboard, inspect your role, and manage your password and profile.
section: getting-started
audience:
  - user
  - admin
tags:
  - authentication
  - profile
  - signin
order: 3
related_route: /profile
---

# First Login & Profile Setup

## Signing In via the Web Dashboard

1. Open the Datastore URL in your browser (e.g. `https://datastore.example.com/datastore` in production, or `http://localhost:5173` in local dev).
2. Enter your **Email** and **Password**.
3. Click **Sign In**.

On success, the backend issues a UUID session token stored by the dashboard and sent as `Authorization: Bearer <token>` on subsequent API requests.

### Common Sign-In Failures

- **`401 Unauthorized`**: Incorrect email or password, or your account status is `suspended` or `invited` (only `active` accounts with `deleted_at IS NULL` in an `active` organisation may sign in).
- **`429 Too Many Requests`**: Authentication rate limit exceeded; wait briefly and retry.

## Managing Your Profile & Password

Navigate to **Profile** in the top navigation bar:

- **Personal Information**: Update your first name, family name, and phone number (`POST /api/v1/query/user/info`).
- **Storage Telemetry**: View your personal file count, logical vs. compressed byte usage, and assigned storage quota.
- **Security Credentials**: Change your password (`POST /api/v1/auth/user/password`) by providing your current password and a new password.

> [!IMPORTANT]
> Changing your password or having an administrator reset it immediately revokes active sessions for security.

## Understanding Your Access Level

- **Standard User** (`admin_level = 0`): Accesses **Drive** (Personal workspace and any Domains granted to them), **Profile**, and **Help**.
- **Organisation Admin** (`admin_level = 2`): Accesses **Admin** and **Search** scoped strictly to their own organisation.
- **Platform Admin** (`admin_level = 3`): Fleet-wide access across all organisations, system configuration, and storage orphan purge.
