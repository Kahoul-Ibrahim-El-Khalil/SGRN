---
title: Authentication API
description: User and automated-service sign-in, sign-out, session inspection, and password updates.
section: api
audience:
  - developer
tags:
  - api
  - auth
  - sessions
order: 2
---

# Authentication API

All authentication routes live under `/api/v1/auth/`. Tokens are 36-character UUIDs validated by `UserAuthFilter` or `AutomatedServiceAuthFilter` via `Authorization: Bearer <token>`.

## User Sign-In

`POST /api/v1/auth/user/signin` _(Public)_

```json
{
  "email": "alice@example.com",
  "password": "your-password"
}
```

```bash
curl -X POST https://datastore.example.com/api/v1/auth/user/signin \
  -H "Content-Type: application/json" \
  -d '{"email":"alice@example.com","password":"your-password"}'
```

- **`200 OK`**: Returns `{ "token": "<uuid>", "session_id": 123, "user": { ... } }`.
- **`400 Bad Request`**: Missing or malformed JSON.
- **`401 Unauthorized`**: Invalid credentials, or account/organisation is not `active`.

## User Sign-Out

`POST /api/v1/auth/user/signout` _(Requires `UserAuthFilter`)_

Revokes the caller's session in `SessionStore` and `core.sessions`, returning a `302 Found` redirect to `/`.

## Update User Password

`POST /api/v1/auth/user/password` _(Requires `UserAuthFilter`)_

```json
{
  "old_password": "current-password",
  "new_password": "new-strong-password"
}
```

## Automated Service Sign-In

`POST /api/v1/auth/automated-service/signin` _(Public)_

```json
{
  "token": "<service-public-token>",
  "secret": "<service-secret>"
}
```

- **`200 OK`**: Returns `{ "token": "<session-uuid>", "automated_service": { ... }, "session_id": 456 }`.
- **`401 Unauthorized`**: Invalid credentials or service status is not `active`.

## Automated Service Session Info

`GET /api/v1/auth/automated-service/session` _(Requires `AutomatedServiceAuthFilter`)_

Returns `{ "automated_service_id": 42, "automated_service": { ... }, "session_id": 456 }`.

## Automated Service Sign-Out

`POST /api/v1/auth/automated-service/signout` _(Requires `AutomatedServiceAuthFilter`)_

Terminates the automated service's active session in `core.sessions` and evicts it from the session cache.
