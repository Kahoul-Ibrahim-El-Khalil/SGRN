# SGRN Unification Backlog

Issues and follow-ups discovered outside the current phase scope are recorded here per Meta Prompt Rule 7.

## Follow-ups from Phase 1 (Unified Identity)

1. **OPC UA and EtherNet/IP client identity placeholders**
   - `sgrn/lib/gateway/src/adapters/opcua/writeValue.cpp` (lines 55–62): `resolveSessionIp` and `resolveCertSubject` currently return `""` until `installAccessControl` / `SessionRegistry` hooks are wired up.
   - `sgrn/lib/gateway/src/adapters/ethernetip/EipAdapter.cpp` (lines 29–31): `getEipClientIp` currently returns `""` (placeholder for extracting client IP from OpENer session).
   - Follow-up: extract OPC UA session IP/certificate subject and EtherNet/IP client IP/session identity and forward into `PolicyEngine::RequestContext` and write-path audit logs.

2. **Datastore `core.sessions.termination_reason` check constraint vs `admin-status.cpp`**
   - `sgrn/lib/datastore/src/handlers/admin-status.cpp` (line 174): `AdminApiHandler::handleRevokeSession` passes `"admin_revoked"` as `termination_reason` to `SessionStore::revokeSession`.
   - `sgrn/lib/datastore/postgres/schemas/core.sql` (lines 768–776): `core.sessions` `termination_reason` check constraint allows `('logout', 'expired', 'revoked', 'password_changed', 'reconnected')`.
   - Follow-up: align `admin-status.cpp` to pass `"revoked"` or add `'admin_revoked'` to the `core.sessions` schema constraint + migration.
