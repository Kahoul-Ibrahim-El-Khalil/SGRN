# PC telemetry and document-grounded LLM deployment

This is the smallest complete SGRN demonstration when no PLC or plant is
available. The local computer is treated as a read-only edge asset named
`PC-01`; the datastore holds uploaded documents; the prompt service retrieves
document passages and reads current gateway telemetry.

## Components

1. `gateway` with `sgrn/lib/gateway/simulations/pc_monitor/gateway.json`
2. `demos/pc_telemetry.py`, publishing the `PCStatus` block
3. PostgreSQL and Garage through the normal datastore deployment
4. SGRN semantic indexing worker
5. Prompt service with Ollama or an OpenAI-compatible LLM
6. Nginx/systemd only when moving beyond a local demonstration

## Deployment order

1. Build the SGRN binaries yourself in a release profile.
2. Start PostgreSQL, Garage, and the datastore.
3. Initialize the datastore identity/domain and create a user or service token.
4. Start the PC monitor gateway on `127.0.0.1:8000`.
5. Install `psutil` in the collector's Python environment and start:

   ```bash
   python3 demos/pc_telemetry.py --gateway http://127.0.0.1:8000 --interval 1
   ```

6. Start the semantic indexer and prompt service using the repository's
   installation scripts. Configure `SGRN_PROMPT_GATEWAY_URL` to point at the
   PC monitor gateway and set `SGRN_PROMPT_EXECUTION_ENABLED=false`.
7. Upload a PDF/Markdown/text document to `/documents/` through the datastore
   dashboard or storage API.
8. Enqueue and process indexing for its `file_id`.
9. Ask the prompt service questions that require both document evidence and
   live `PCStatus` values.

## Example document workflow

Upload a troubleshooting guide or incident report, then ask:

```text
Compare the current PCStatus values with the limits in the uploaded
troubleshooting guide. Which conditions are abnormal, cite the source
document paths, and recommend checks only. Do not change the host.
```

Expected behavior:

- document search returns only chunks the caller is authorized to read;
- the agent reads current telemetry from the gateway;
- the response cites document paths and distinguishes evidence from inference;
- no host command or gateway write is performed;
- any future action is represented as a human-reviewable proposal.

## Production boundary

This scenario demonstrates the data and reasoning path. It must not be called
industrial control, and the PC must not be connected to a live control loop.
Before using a real plant, replace the PC collector with a controlled PLC/OPC
UA adapter, enforce TLS and identity policies, add signed configuration and
model artifacts, and validate failure behavior and recovery at the site.
