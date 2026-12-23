# SGRN platform execution plan

The target is a family of independently deployable products plus an optional
platform bundle. The bundle must never turn the gateway, datastore, or shell
into a required monolith.

## Completed in this slice

- Prompt service moved into `sgrn/lib/prompt`, `sgrn/apps/prompt`, and
  `sgrn/python/prompt`.
- Platform service manifest added at `deploy/platform.json`.
- Optional `SGRN-prompt.service` added.
- Nginx unified `/sgrn/prompt/`, `/sgrn/gateway/`, and `/sgrn/datastore/`
  routing added; `/sgrn/prompt-api/` keeps SSE buffering disabled.
- Shared datastore authentication is used by the prompt and gateway web
  surfaces; legacy public dashboard paths return 404.
- Prompt Python venv/package installer added.
- Deployment boundaries documented.

## Phase 1 — repeatable local demo

- Install prompt dependencies in an isolated venv.
- Add a demo launcher that starts a gateway scenario and prompt service.
- Index a small maintenance-document fixture set.
- Verify live-twin reads, document retrieval, citations, and read-only
  proposal creation.
- Add a provider check for Ollama/OpenAI-compatible LLM and embeddings.

## Phase 2 — contract and integration validation

- Establish a top-level contract package, then generate C++, Python, and
  TypeScript types from it.
- Add contract validation to CI.
- Implement datastore batch access checks for permission-aware RAG.
- Implement datastore introspection for prompt identity resolution.
- Add gateway identity-provider integration tests.

## Phase 3 — independent release artifacts

- Produce separate gateway, datastore, prompt, and shell artifacts.
- Give each artifact a version, health endpoint, configuration reference, and
  upgrade procedure.
- Add package/dependency checks for C++ system libraries, Python wheels,
  frontend assets, Docling models, and LLM/embedding providers.
- Add platform bundle assembly without changing standalone install paths.

## Phase 4 — operations

- Add structured logs, metrics, traces, and service readiness checks.
- Add Nginx configuration validation and systemd smoke tests in CI.
- Add backup/restore coverage for datastore state, prompt proposals, and vector
  indexes.
- Add rolling upgrade and rollback procedures.

## Phase 5 — plant intelligence

- Add maintenance records and asset links at the integration layer.
- Correlate indexed documents with telemetry windows and incidents.
- Add model registry, runtime targets, deployment health, and inference events.
- Keep plant writes behind explicit proposals, policy checks, approvals, and
  audit records.
