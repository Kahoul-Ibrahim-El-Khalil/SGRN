---
title: API Errors & Status Codes
description: Standard BackendErrorResponse payload format, HTTP status codes, and error scopes.
section: api
audience:
  - developer
tags:
  - api
  - errors
order: 9
---

# API Errors & Status Codes

All SGRN Datastore endpoints return structured JSON errors via `BackendErrorResponse`:

```json
{
  "error": "Unauthorized: Session expired or invalid",
  "status": 401,
  "scope": "Auth"
}
```

## Common HTTP Status Codes

| Status                  | Meaning               | Typical Causes                                                                                |
| :---------------------- | :-------------------- | :-------------------------------------------------------------------------------------------- |
| `400 Bad Request`       | Invalid input         | Malformed JSON, missing required query/body fields, invalid domain label case                 |
| `401 Unauthorized`      | Authentication failed | Missing `Authorization: Bearer` header, malformed UUID, expired/revoked session               |
| `403 Forbidden`         | Authorization denied  | Insufficient admin level, cross-organisation target, missing domain permission, unknown route |
| `404 Not Found`         | Resource missing      | File, folder, version, user, or service ID does not exist in caller's organisation            |
| `409 Conflict`          | State conflict        | Duplicate email/domain, format still referenced by `storage.files` on delete                  |
| `413 Payload Too Large` | Limit exceeded        | File exceeds `max_file_size_mb` or quota cap                                                  |
| `429 Too Many Requests` | Rate limited          | Token-bucket limit exceeded for `/auth`, `/storage/upload`, or `/storage`                     |
| `502 Bad Gateway`       | Upstream error        | Garage S3 or Garage Admin upstream unreachable                                                |
