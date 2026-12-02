---
title: Event Webhooks
description: Register HTTP webhook endpoints to receive authentication event notifications.
section: administration
audience:
  - admin
  - developer
tags:
  - webhooks
  - events
  - hmac
order: 8
related_route: /admin?tab=storage
---

# Event Webhooks

Administrators can register HTTP webhook endpoints (`core.webhooks`) to receive asynchronous notifications for authentication events (`user.signin`, `user.signout`).

## Managing Webhooks

- **List Webhooks**: `GET /api/v1/admin/webhooks`
- **Register Webhook**: `POST /api/v1/admin/webhooks` with `{ "url": "https://...", "secret": "..." }`
- **Delete Webhook**: `DELETE /api/v1/admin/webhooks/{id}`

## Payload Signing & Delivery Retries

- **HMAC Signature**: When a `secret` is configured on a webhook, outbound requests include an `X-SGRN-Signature` HMAC-SHA256 header computed over the JSON payload, along with `X-SGRN-Event` and `X-SGRN-Attempt`.
- **Retries & Dead-Letter Tracking**: Failed deliveries (`5xx`, `429`, or transport errors) are retried up to 3 times with exponential backoff (`1s`, `4s`, `16s`). Non-retryable `4xx` rejections or exhausted deliveries are logged as `DEAD_LETTER` and recorded in `WebhookService`'s bounded dead-letter buffer.
