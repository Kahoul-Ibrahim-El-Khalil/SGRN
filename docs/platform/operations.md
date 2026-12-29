# Platform Dashboard Operations Runbook

After running `.dist/linux-static/bin/sgrn install` (or `./.build/bin/sgrn install`), day-to-day administration runs from the unified web dashboards under `/sgrn/`.

## Services & Log Viewers

The Platform dashboard (`GET /sgrn/api/v1/status`) reports the state of:

| Name        | Systemd Unit                                   | Core (affects `ok`/`degraded`) | Dashboard Controls                                                                          |
| ----------- | ---------------------------------------------- | ------------------------------ | ------------------------------------------------------------------------------------------- |
| `datastore` | `SGRN-datastore.service`                       | Yes                            | Logs, Restart APIs                                                                          |
| `gateway`   | `SGRN-gateway.service`                         | Yes                            | Start, Stop, Restart, Reload policy (`SIGHUP`), Edit/Rollback `gateway.json` & `.scl`, Logs |
| `prompt`    | `SGRN-prompt.service`                          | No                             | Start, Stop, Restart, Logs                                                                  |
| `semantic`  | `SGRN-semantic-index.timer` / `.service`       | No                             | Enable/Disable timer, Run once, Logs (`semantic-worker`)                                    |
| `postgres`  | `SGRN-postgres.service` / `postgresql.service` | No                             | Status (read-only)                                                                          |
| `garage`    | `SGRN-garage.service`                          | No                             | Status (read-only)                                                                          |
| `nginx`     | `SGRN-nginx.service`                           | No                             | Status (read-only)                                                                          |
| `ollama`    | `ollama.service`                               | No                             | Start, Stop, Restart, Logs, Model selector & Load LLM                                       |

All `systemctl` and `journalctl` invocations run via `fork` + `execvp` (no shell parsing) and privileged actions are restricted to the allowlist in `sgrn/lib/datastore/configs/sudoers.d/SGRN-platform`.

## Gateway Policy Hot-Reload

- Clicking **Reload policy** calls `POST /sgrn/api/v1/gateway/reload` → `sudo -n systemctl reload SGRN-gateway.service`.
- `SGRN-gateway.service` defines `ExecReload=/bin/kill -HUP $MAINPID`.
- The gateway handles `SIGHUP` (`sgrn/lib/gateway/src/gateway.cpp`) to hot-reload the AngelScript security policy without dropping active connections.
- Note: structural changes to `gateway.json` or `.scl` schema still require **Restart**.

## Ollama & Model Runtime

- `/sgrn/api/v1/status` queries `prompt /v1/status` (2s timeout, best-effort) to populate `llm` (`provider`, `model`, `state`, `available_models`, `error`).
- When `available_models` is returned, the **Model Runtime** card shows a dropdown selector; otherwise it falls back to a text input.
- Saving `llm_model` via `PUT /sgrn/api/v1/config` persists all allowed config keys (partial updates do not wipe previously saved settings).
- Pulling new models is still a host CLI operation:

```bash
sudo systemctl enable --now ollama
ollama pull qwen3:8b
```

## Log Viewer

- **View logs** fetches up to 500 lines from `journalctl -u <unit>` via `GET /sgrn/api/v1/services/<service>/logs?lines=120`.
- The panel supports **Refresh**, **Copy**, and **Close**.

## Deployment Journal

- The **Deployment Journal** card reads `SGRN_DEPLOYMENT_JOURNAL_PATH` (default `/var/lib/sgrn/deployment.journal`).
- Accepts either a JSON object or `key=value` lines (with `state=...` mapped to the card heading).

## Host-Only Tasks (CLI)

- Rebuilding/upgrading binaries and embedded dashboards: `xmake -j6` then `.dist/linux-static/bin/sgrn install`.
- Managing TLS certificates, Nginx routes, PostgreSQL/Garage storage volumes, and `ollama pull`.
- Raising local build cache limit if needed: `ccache -M 15G`.
