# SGRN Prompt dashboard

Standalone React dashboard for the independently deployable prompt service.
It is intentionally separate from the gateway and datastore dashboards.

## Development

Start the prompt API on port `8099`, then run:

```bash
bun install
bun run dev
```

The Vite server runs on port `5174` and proxies `/v1/*` to
`http://127.0.0.1:8099`. Set `SGRN_PROMPT_DEV_URL` to use another API.

## Production

```bash
bun run build
```

The dashboard is built as a self-contained static artifact under `build/` and
expects the prompt API at `/prompt-api/` when served under `/prompt/`. Set
`VITE_PROMPT_BASE_URL` when the API is hosted elsewhere.

The dashboard provides token-based login, service health, streaming chat,
tool/retrieval traces, and human approval controls for pending proposals.
Plant execution remains governed by the prompt service's server-side kill
switch and approval policy.
