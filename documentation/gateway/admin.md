# Administration & Live Configuration

The Gateway dashboard includes an embedded **Admin** page (`#/admin`) for managing the exact files the running gateway launched with — both when mounted behind **SGRN Platform** (`/sgrn/gateway/`) and when running **standalone** (`http://localhost:8000/`).

## Tabs

| Tab                         | File                                    | Validation before save                             | Applies                            |
| --------------------------- | --------------------------------------- | -------------------------------------------------- | ---------------------------------- |
| **Policy (Hot-Reload)**     | `security.as` (`security_script`)       | Dry-run compile on an isolated `SecurityManager`   | Live (`SIGHUP` / immediate reload) |
| **Schema (`.scl`)**         | `schema.scl` (`schema` / `symbols_dir`) | Dry-run parse via `PlcSchemaStore::loadFromFile()` | Restart required                   |
| **Config (`gateway.json`)** | `gateway.json`                          | Must parse as a JSON object                        | Restart required                   |

## Safety, Backups & Rollback

- Invalid edits are rejected **before** the live file is touched (HTTP `400` or `422`).
- Every successful save copies the previous file to `<file>.bak` and writes atomically via a temp file + rename.
- Clicking **Rollback** restores `<file>.bak` (and hot-reloads policy immediately when on the **Policy** tab).

## How Platform & Standalone Modes Work

- **Platform-managed (`/sgrn/gateway/`):** Requests go to `/sgrn/api/v1/gateway/{policy,schema,config}` (requires a `platform_admin` Bearer token). If Platform has no `~/.sgrn/gateway/gateway.json`, the UI automatically falls back to the running gateway's own `/api/runtime/files` endpoint.
- **Standalone (`http://localhost:8000/`):** The gateway remembers the `config`, `schema`, and `policy` paths it launched with and serves them directly via:
  - `GET /api/runtime/files` — returns paths and contents
  - `PUT /api/runtime/files` — validates, backs up, saves, and hot-reloads policy (`{ "kind": "policy|schema|config", "content": "..." }`)
  - `POST /api/runtime/files/rollback` — restores `<file>.bak` (`{ "kind": "policy|schema|config" }`)

## Hot-Reloading Security Policy from the CLI

You can also reload policy rules without dropping active connections by sending `SIGHUP` to the gateway process:

```bash
sudo systemctl reload SGRN-gateway.service
# or directly:
kill -HUP $(pidof gateway)
```

For full policy rule syntax and config fields, see **Security** (`#/docs/security`) and **Config Reference** (`#/docs/config`).
