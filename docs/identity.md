# Unified Identity (Phase 1)

SGRN unifies identity across `datastore`, `gateway`, and `prompt-service` while preserving standalone operation for every component.

## 1. Datastore Introspection Endpoint

`GET /api/v1/auth/introspect` accepts `Authorization: Bearer <token>` (for both human user sessions and automated-service sessions) and returns:

```json
{
  "id": 7,
  "email": "alice@acme.io",
  "organisation": "acme",
  "domain": "plant1",
  "admin_level": 2,
  "is_platform_admin": false,
  "actor_type": "user",
  "expires_at": "2026-12-16T10:00:00Z"
}
```

- Invalid, expired, malformed, or revoked tokens return `401`.
- User `admin_level` is resolved live via `AdminLevelCache`.
- Automated services always resolve with `actor_type: "service"`, `admin_level: 0`, and `is_platform_admin: false`.
- Password hashes, raw session tokens, and service secrets are never returned.

## 2. Gateway Configuration (`identity`)

The gateway defaults to `"provider": "local"` (standalone mode, no datastore required). To enable datastore-backed identity in `gateway.json`:

```json
{
  "identity": {
    "provider": "datastore",
    "datastore_url": "http://127.0.0.1:8080",
    "cache_ttl_s": 30,
    "negative_cache_ttl_s": 5,
    "unreachable_policy": "deny",
    "timeout_s": 5.0,
    "verify_tls": true,
    "webhook_secret": "shared-hmac-secret",
    "ws_revalidate_interval_s": 30
  }
}
```

If `identity.datastore_url` is omitted, the gateway falls back to `datastore.url`.

### Fail-Safe Behavior When Datastore Is Unreachable

- While a positive cache entry is still within `cache_ttl_s` (and before `expires_at`), the cached identity remains valid.
- Once the TTL expires and the datastore cannot be reached:
  - `"unreachable_policy": "deny"` (**default**, fail-closed): requests fail with `503` (HTTP) / handshake rejection (`503`) or session close (WebSocket) and never fall through to IP-only rules.
  - `"unreachable_policy": "fallback_local"`: requests downgrade to `Anonymous` so local IP/CIDR rules in `security.as` govern access. Tokens already in the negative cache (`Invalid`) stay denied in both modes.

## 3. AngelScript Policy Rules (`security.as`)

Both declarative predicates on `PolicyBuilder` and AngelScript expressions over `user` (`UserContext`) and `req` (`PolicyRequest`) are supported on HTTP and WebSocket rules:

- Properties on `user`: `user.id`, `user.organisation`, `user.domain`, `user.admin_level`, `user.actor_type`, `user.email`, `user.authenticated`, `user.is_platform_admin`.
- Declarative builders: `.requireAuth()`, `.allowUserId(int)`, `.allowOrg(string)`, `.allowDomain(string)`, `.minAdminLevel(int)`, `.allowActorType(string)`, `.when("fnName")`.
- Optional global callback: `bool authorize()` (or `bool authorize(const UserContext &in, const PolicyRequest &in)`).

Existing IP/CIDR/protocol rules work unchanged when `identity.provider = "local"`.

## 4. Session Revocation & WebSocket Revalidation

- **Webhook receiver**: when `identity.provider = "datastore"`, the gateway exposes `POST /api/identity/webhook`. Register this URL in the datastore via `POST /api/v1/admin/webhooks` (or `sgrn_datastore_shell webhook-add`) with the matching `webhook_secret` (`X-SGRN-Signature` HMAC-SHA256). On `user.signout` / `service.signout`, the gateway evicts the token from its positive cache and closes any active WebSocket connections bound to that token.
- **Periodic WebSocket revalidation**: active authenticated WebSocket connections are re-checked every `ws_revalidate_interval_s` seconds (and before inbound commands once the interval elapses) and closed on revocation or expiry.

## 5. Automated Service Accounts (Unattended Agents)

Unattended services (such as the prompt service's supervision loop or gateway telemetry uploader) use automated-service credentials rather than human passwords:

1. **Issuance**: an org admin creates a service account via `POST /api/v1/admin/automated-services/register` (backed by `core.create_automated_service(name, metadata, organisation, storage_limit, domain)` in `sgrn/lib/datastore/postgres/functions/create_automated_service.sql`). The response returns a public UUID `token` and a one-time `token_secret` (stored hashed in `core.automated_services.token_secret_hash`). Credentials can be rotated via `POST /api/v1/admin/automated-services/rotate-token`.
2. **Sign-in**: the agent exchanges `{ "token": "...", "secret": "..." }` at `POST /api/v1/auth/automated-service/signin` (handled by `performAutomatedServiceSignInProcess` in `sgrn/lib/datastore/src/services/auth.cpp`), receiving a short-lived Bearer session UUID (`expires_at` = 24h by default).
3. **Restricted role mapping**:
   - In `SessionClaims` (`sgrn/lib/datastore/wire/include/sgrn/datastore/wire/auth.hpp`), services always get `role = {"automated_service", 1}`, `admin_level = 0`, `is_platform_admin = false`, and `actor_type = "automated_service"`.
   - In `GET /api/v1/auth/introspect`, services project to `id = automated_service_id`, `actor_type = "service"`, `admin_level = 0`, `is_platform_admin = false`, scoped to their `organisation` and `domain`.
   - `UserAuthFilter` / `AdminFilter` routes reject non-admin callers, and `security.as` policies on the gateway can restrict service tokens further via `user.actor_type == "service"` (for example, allowing read-only twin telemetry while denying PLC write endpoints).
