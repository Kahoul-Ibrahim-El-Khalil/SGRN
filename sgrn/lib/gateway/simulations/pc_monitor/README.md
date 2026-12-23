# PC-01 telemetry + document-introspection scenario

This scenario exposes the development computer as a read-only SGRN asset.
The collector samples CPU, memory, disk, network, process, uptime, and
temperature metrics and publishes them into the typed `PCStatus` data block.

It is intentionally local-only and is not a PLC or a safety system.

## Run the complete local demo

From the repository root, after building the `gateway` binary yourself:

```bash
python3 -m pip install psutil
python3 demos/pc_telemetry.py
```

The launcher starts the gateway, waits for its registry to become ready,
starts the collector, and opens the local gateway plus the authenticated SGRN
platform login. Sign in once at `https://localhost/sgrn/`; the session is
shared by the gateway, datastore, and prompt interfaces. Press Ctrl+C to stop
the gateway and collector together.

If the full datastore/platform deployment is already running, the prompt
prompt service is exposed through `https://localhost/sgrn/prompt/`; the
authenticated platform is available through the normal `/sgrn/` Nginx entry
point. The launcher does not
silently initialize PostgreSQL, Garage, Nginx, or user accounts.

To use an already-running gateway instead:

```bash
python3 demos/pc_telemetry.py --collector-only
```

Verify the typed twin:

```bash
curl http://127.0.0.1:8000/data/PCStatus
curl http://127.0.0.1:8000/registry?db=1
```

The gateway persists changes under `/tmp/sgrn-pc-monitor-state` for local
replay and investigation.

## Add document-grounded LLM introspection

Run the datastore and prompt services using the normal platform deployment,
then upload a manual, incident report, or troubleshooting note into the
datastore. Index the uploaded file and configure the prompt service with:

```text
SGRN_PROMPT_GATEWAY_URL=http://127.0.0.1:8000
SGRN_PROMPT_EXECUTION_ENABLED=false
SGRN_PROMPT_LLM_PROVIDER=ollama
SGRN_PROMPT_LLM_MODEL=qwen3:8b
SGRN_PROMPT_EMBED_MODEL=bge-m3
```

Ask questions such as:

> The PC became slow during the incident described in the report. What
> evidence should I check in the current PCStatus telemetry?

The prompt agent searches permitted document chunks and can read the live
gateway twin. Keep execution disabled: the first scenario is evidence and
recommendation only.
