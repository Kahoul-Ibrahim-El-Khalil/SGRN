---
title: Multi-Factor Authentication Design
description: Design notes for TOTP enrollment, recovery codes, administration, and failure handling.
section: architecture
audience:
  - developer
  - admin
tags:
  - authentication
  - mfa
  - totp
  - security
order: 20
---

# Datastore MFA design

MFA is intentionally design-only in this release. Password authentication and
the existing service-token flow remain unchanged until this design is
implemented and tested.

## TOTP

Users enroll through `POST /api/v1/auth/user/mfa/totp/enroll`, which returns a
one-time provisioning URI and a short-lived enrollment id. The secret is
encrypted with the datastore KEK, never returned after enrollment, and becomes
active only after `POST /api/v1/auth/user/mfa/totp/verify` accepts a current
TOTP code. Sign-in returns an intermediate challenge rather than a session when
an account has active MFA; `POST /api/v1/auth/user/mfa/totp/verify-signin`
consumes that challenge and issues the normal session.

Codes must use a 30-second step, six digits, SHA-1-compatible TOTP as specified
by RFC 6238, with a narrow clock-skew window. Verification is single-use per
challenge and is rate-limited independently of password sign-in.

## Recovery codes

Enrollment creates ten single-use recovery codes. Only bcrypt/Argon2id hashes
are stored, each code is invalidated atomically on use, and regeneration
invalidates all previous codes. Recovery-code use is audit-logged and is subject
to the same account and IP throttling as TOTP verification.

## Administration

An organisation administrator may not read or export a TOTP secret. A platform
administrator can perform `POST /api/v1/admin/users/{id}/mfa/reset` after an
explicit confirmation token; the reset revokes sessions, invalidates recovery
codes, and writes an audit event. The user must enroll again. Every MFA state
change is included in the audit chain.

## Data and failure handling

MFA enrollment, challenge, and recovery-code tables are organisation-scoped and
have retention-free tombstones for audit correlation. Unknown users, invalid
codes, and expired challenges return the same generic error. A KEK failure is
fail-closed and never falls back to plaintext or an unwrapped secret.
