# SGRN composition and deployment model

This document explains what “the SGRN platform” means in the repository. It
separates source composition, build artifacts, runtime processes, and host
deployment. That distinction is important: SGRN can be assembled into one
operator-facing installation without becoming one executable or one database.

## Executive summary

SGRN has four composition layers:

| Layer        | What is composed                                                       | Current authority          |
| ------------ | ---------------------------------------------------------------------- | -------------------------- |
| Source       | C++, Python, SQL, web applications, service templates                  | Repository source tree     |
| Build        | Native binaries, generated headers, Python asset bundles, web assets   | xmake graph                |
| Installation | Extracted packages, virtual environments, configuration, systemd units | `sgrn install`             |
| Runtime      | Datastore, gateway, platform, prompt, semantic worker, storage, models | systemd plus host services |

The first three layers are integrated. The fourth remains distributed by
design. PostgreSQL, Garage, Ollama, Nginx, and the gateway have independent
process lifecycles and configuration.

## Source-to-runtime pipeline

```mermaid
flowchart LR
    Cpp[C++ source] --> Xmake[xmake]
    SQL[SQL migrations and templates] --> Xmake
    Web[React/Svelte source] --> Vite[Vite/Bun build]
    Py[Python packages] --> Pack[Supervisor asset pack]
    Vite --> Compress[Zstd asset generation]
    Compress --> Headers[Generated web asset headers]
    Xmake --> Binaries[Native binaries]
    Pack --> Supervisor[sgrn]
    Headers --> Binaries
    Binaries --> Install[sgrn install]
    Supervisor --> Install
    Install --> Units[systemd units and Nginx config]
    Install --> Runtime[Separate runtime directories and venvs]
    Units --> Services[Running service graph]
    Runtime --> Services
```

### Native applications

The native build produces at least:

- `sgrn`: lifecycle controller, deployment journal, configuration renderer,
  model provisioning, and extraction of packaged Python/web assets;
- `sgrn_datastore`: identity, storage metadata, document extraction/indexing,
  search, audit, and the datastore dashboard;
- `gateway`: protocol adapters, shadow digital twin, policies, telemetry, and
  the gateway dashboard;
- supporting tools such as `s7shell`, replay, dataset, and shell utilities.

The binaries are separate even when produced by one xmake invocation. The
The platform control plane owns the gateway's process lifecycle through the
fixed `SGRN-gateway.service` unit. The gateway still does not own datastore or
platform lifecycle, and its public HTTP API remains a data-plane API.

### Web applications

The web build has three outputs:

| UI        | Build result                                        | Runtime serving model                                           |
| --------- | --------------------------------------------------- | --------------------------------------------------------------- |
| Datastore | Vite output compressed into generated C++ headers   | Embedded in `sgrn_datastore`                                    |
| Gateway   | Vite output compressed into generated C++ headers   | Embedded in `gateway`                                           |
| Prompt    | Vite output compressed into `prompt_web_assets.hpp` | Extracted to `<data-dir>/prompt/dashboard` and served by Python |

Generated headers are build products and must not be committed. The source of
truth is the web directory plus the xmake asset rule in
`xmake/modules/sgrn/assets.lua`.

### Python applications

The public platform web server is the native `sgrn_platform` Drogon application.
Its current control-worker implementation remains a private Python package on
localhost while the handler migration proceeds. The prompt service and
semantic indexer remain Python workloads by design.
They are packaged into supervisor assets, extracted during installation, and
installed into separate virtual environments:

```text
<data-dir>/runtime/python/platform/
<data-dir>/runtime/python/prompt/
<data-dir>/runtime/python/semantic/
<data-dir>/venv/platform/
<data-dir>/venv/prompt/
<data-dir>/venv/semantic/
```

The Python processes communicate with the datastore and gateway over HTTP;
they do not import C++ implementation details or private database tables.

## Runtime service graph

```text
Browser
  │ HTTPS :443
  ▼
Nginx
  ├── /sgrn/             -> native platform web server :8098
  ├── /sgrn/datastore/   -> datastore :5000
  ├── /sgrn/prompt/      -> prompt :8099
  └── /sgrn/gateway/     -> gateway :8000

datastore ─────── PostgreSQL :5432
         └─────── Garage S3 :3900 / admin :3903

prompt ────────── datastore
       └───────── gateway
platform web ──── platform control worker :8097
control worker ── datastore and gateway

semantic timer -> semantic worker -> PostgreSQL + Garage + Ollama :11434
```

### Ownership boundaries

| Resource                                    | Owner                         | Consumers                          |
| ------------------------------------------- | ----------------------------- | ---------------------------------- |
| Users, sessions, organisations, permissions | PostgreSQL/datastore          | All authenticated APIs             |
| File metadata and indexing state            | PostgreSQL/datastore          | Datastore, prompt, semantic worker |
| Uploaded and extracted file objects         | Garage                        | Datastore and semantic worker      |
| Full-text indexes and semantic vectors      | PostgreSQL/datastore schema   | Search API and prompt service      |
| Live telemetry and commands                 | Gateway process               | Gateway clients, prompt, platform  |
| Chat and embedding inference                | Ollama or configured provider | Prompt and semantic worker         |
| TLS and public routing                      | Nginx                         | Browser clients                    |

The semantic pipeline has two distinct states. Extraction creates searchable
content metadata; the semantic worker then creates chunks and vectors. A
document can therefore be extracted successfully while semantic search is
still pending or failed.

## Embedding-model upgrades and reindexing

Embedding vectors are model-specific. A query embedding and a document
embedding must come from the same model family and compatible vector
dimension. Changing `qwen3:8b` does not require document reindexing because it
is the chat model; changing `bge-m3` does.

The current implementation records the embedding model in both
`indexing.documents.semantic_embedding_model` and
`indexing.semantic_chunks.embedding_model`. The worker also deletes a
document's previous chunks before writing its replacement chunks. However,
the worker now automatically detects an embedding-model or chunker change.
The supervisor provides `sgrn reindex --embedding-model MODEL`, which pulls the
model, updates the semantic and prompt query configurations, restarts prompt,
and starts the semantic worker.

For a same-dimension model upgrade, the controlled procedure is:

1. Pull and verify the new embedding model with Ollama.
2. Run:

   ```bash
   .dist/linux-static/bin/sgrn reindex --embedding-model <new-embedding-model>
   ```

   The worker recognizes the changed model provenance and automatically queues
   all extracted documents for replacement vectors. It preserves the previous
   chunks if the new model returns an unsupported dimension.

3. Verify that every intended document reports `semantic_status = 'indexed'`
   and the new model name before treating semantic search as ready.

The reindex pass is intentionally resumable and processes the documents in
batches. During the pass, documents not yet processed can still have old
chunks; the current semantic query does not yet hide those chunks by model or
status. Therefore a production model switch should still be treated as a
maintenance window. A stronger future workflow can build a separate
model-versioned index and switch traffic atomically.

If the new model has a different vector dimension, this procedure is not
sufficient. The `vector(1024)` column, HNSW index, query contract, and worker
must be migrated together; the old and new dimensions cannot safely share the
same vector column.

## Deployment modes

### Standalone

Use a product directly when only its local responsibility is required:

- gateway with a gateway configuration and no datastore;
- datastore with PostgreSQL/Garage and no gateway;
- prompt service with a datastore URL and an LLM provider;
- semantic worker with PostgreSQL, Garage, and an embedding provider.

Standalone mode is useful for development, but it does not imply that every UI
route or cross-product feature is available.

### Connected

In connected mode, a product consumes another product through an HTTP API and
Bearer identity contract. Examples include prompt-to-datastore document search
and prompt-to-gateway telemetry reads. Connected mode requires compatible
service URLs, authentication, and API versions.

### Bundled

The current bundled mode is the native `sgrn` supervisor plus Nginx and the
host-managed dependencies. It is an installation workflow, not yet a
versioned platform-manifest format. The supervisor knows how to render and
start the managed units, but gateway enablement remains an explicit operator
step.

## Configuration ownership

Configuration is intentionally split:

| Configuration               | Location                                                | Owner                       |
| --------------------------- | ------------------------------------------------------- | --------------------------- |
| Deployment secrets          | `<data-dir>/.env`                                       | Operator; never commit      |
| Semantic worker credentials | `<data-dir>/semantic.env`                               | Installer/operator          |
| Prompt runtime settings     | `<data-dir>/prompt.env` and prompt config               | Supervisor/operator         |
| Platform settings           | `<data-dir>/platform.env` and platform config           | Supervisor/operator         |
| Gateway settings            | Gateway-specific JSON/configuration                     | Gateway deployment          |
| Nginx/systemd templates     | Embedded in native binaries and rendered under data dir | Build + supervisor          |
| Database schema             | Embedded migrations and PostgreSQL                      | Datastore migration process |
| Model cache                 | Ollama's model directory                                | Ollama/host administrator   |

The semantic installer derives a new `semantic.env` from `.env` when possible
and preserves an existing semantic environment. This prevents a supervisor
reinstall from silently replacing working PostgreSQL or Garage credentials.

## Build and deployment gates

There are four useful gates instead of one ambiguous “build succeeded” state:

### Gate 1: source assembly

Confirm that the xmake targets and asset rules resolve:

```bash
xmake f -p linux -m release -y
xmake build sgrn_prompt_dashboard
```

This validates the prompt web assembly independently of the native service
links.

### Gate 2: native artifact build

Build the release artifacts:

```bash
xmake
```

Expected outputs include `.dist/linux-static/bin/sgrn`,
`.dist/linux-static/bin/sgrn_datastore`, and `gateway` plus generated headers
under the xmake build directory. Package-lock, compiler, or dependency errors
are build-host failures and should not be confused with deployment failures.

### Gate 3: installation

Install to a target data directory:

```bash
.dist/linux-static/bin/sgrn install --data-dir "$HOME/.sgrn"
.dist/linux-static/bin/sgrn status
```

The deployment journal records committed phases. Installation is not complete
until the journal reaches `complete` and the expected units are rendered.

### Gate 4: functional readiness

Check the services and the feature that is actually needed:

```bash
curl -k -f https://localhost/sgrn/api/v1/health
curl -sS http://127.0.0.1:8099/v1/health
systemctl status SGRN-datastore.service SGRN-prompt.service --no-pager
```

For semantic search, verify both the timer/worker and document state. A
healthy Ollama process or prompt process does not prove that vectors exist.
Documents must reach `semantic_status=indexed`, and search results should
report `retrieval_method: semantic_vector` for semantic queries.

For gateway features, verify port 8000 and the configured gateway process
separately because the current supervisor does not start it.

## Current ambiguities and decisions

These are known system boundaries, not hidden assumptions:

| Question                                   | Current answer                                                               | Needed future decision                                            |
| ------------------------------------------ | ---------------------------------------------------------------------------- | ----------------------------------------------------------------- |
| Is SGRN one process?                       | No; it is a coordinated service graph.                                       | None unless a single-node appliance is desired.                   |
| Does `sgrn start` start the gateway?       | No.                                                                          | Add gateway ownership to the supervisor or require a manifest.    |
| Are Python services mandatory?             | No; platform, prompt, and semantic services are optional.                    | Define product profiles such as `core`, `assistant`, and `plant`. |
| Is there a platform manifest?              | No; the supervisor and templates are authoritative.                          | Define a versioned manifest and compatibility rules.              |
| Are migrations automatic on every install? | Initial schema setup is supervised; later migration policy must be explicit. | Add migration version/status to deployment readiness.             |
| Which LLM is required?                     | Ollama defaults to `qwen3:8b` and `bge-m3`; provider settings can vary.      | Make model/provider selection part of a deployment profile.       |
| Is live-plant control validated?           | No; current demonstrations use simulation/PC telemetry.                      | Complete site validation and safety certification work.           |

## Verification status

The following is the intended evidence model for a change:

| Evidence                                     | What it proves                                        |
| -------------------------------------------- | ----------------------------------------------------- |
| `git diff --check`                           | Documentation/source patch has no whitespace errors   |
| xmake target build                           | Build graph and generated asset path work             |
| Native release build                         | C++ link and embedded assets work together            |
| Deployment journal `complete`                | Supervisor phases committed                           |
| Service health and listeners                 | Runtime processes are reachable                       |
| Semantic indexed document plus vector search | End-to-end document retrieval works                   |
| Gateway telemetry read                       | Gateway configuration and cross-service identity work |

No single check substitutes for the others. In particular, a successful native
build does not prove that PostgreSQL, Garage, Ollama, or the gateway are
configured on the target machine.

## Related documentation

- [Platform deployment](deployment.md): authoritative installation and
  troubleshooting guide.
- [Build guide](../../documentation/BUILD.md): xmake options and dependencies.
- [Web asset pipeline](../../sgrn/web/README.md): dashboard assembly details.
- [PC document/LLM scenario](../../documentation/PC_DOCUMENT_LLM_SCENARIO.md):
  smallest safe local demonstration.
