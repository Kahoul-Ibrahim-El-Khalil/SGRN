# SGRN architecture, dependencies, and installation

This is the operator guide for the current bundled SGRN deployment. It describes
the process boundaries, what data each service owns, the host dependencies, and
the order in which to prepare and start the system. The native `sgrn` binary is
the operator entry point; the datastore, gateway, Python applications, and
infrastructure services remain separate processes.

For the conceptual component map, repository structure, data flows, and
security boundaries, see [System architecture](architecture.md). This document
focuses on installation and operations.

## Architecture

```mermaid
flowchart LR
    Browser[Browser] -->|HTTPS :443| Nginx[SGRN Nginx]
    Nginx -->|/sgrn/datastore| DS[Datastore C++ :5000]
    Nginx -->|/sgrn/gateway| GW[Gateway C++ :8000]
    Nginx -->|/sgrn/| Platform[Platform API :8098]
    Nginx -->|/sgrn/prompt| Prompt[Prompt Python :8099]
    DS --> PG[(System PostgreSQL<br/>database sgrn)]
    DS --> Garage[Garage S3 :3900<br/>admin :3903]
    IndexTimer[systemd semantic timer] --> Indexer[Semantic Python worker]
    Indexer --> PG
    Indexer --> Garage
    Indexer --> Ollama[Ollama :11434<br/>bge-m3]
    Prompt --> DS
    Prompt --> GW
    Platform --> DS
    Platform --> GW
```

Nginx is the public TLS and routing boundary. It exposes the product
interfaces beneath `/sgrn/` and proxies to loopback services. PostgreSQL and
Garage are independent storage processes: PostgreSQL owns relational metadata,
identity, audit records, full-text indexes, and semantic vectors; Garage owns
the S3 objects, including document bodies and stored file content. The
semantic worker stores chunk metadata and 1024-dimensional embeddings in
PostgreSQL and chunk bodies in Garage. Ollama supplies local chat and embedding
inference; it is not the source of truth for application data.

The `sgrn` executable coordinates deployment and service lifecycle. It does
not link the services into one process. The datastore and gateway are native
C++ applications. The platform API, prompt application, and semantic worker
are Python packages installed into separate virtual environments. The gateway
currently runs as its own process and is not one of the systemd units managed
by `sgrn start`; its HTTP listener must be started separately when the gateway
routes are needed.

### Composition status

For the expanded source-to-runtime model, ownership matrix, deployment gates,
and ambiguity register, see [Platform composition](composition.md).

The source tree is composable through one build and installation path:

1. xmake builds the native applications and generates embedded SQL,
   configuration, and native dashboard assets.
2. xmake builds the prompt React dashboard and compresses it into the generated
   `prompt_web_assets.hpp` header.
3. The `sgrn` supervisor embeds the platform, prompt, and semantic Python
   packages and extracts them into separate runtime directories during
   `sgrn install`.
4. The supervisor renders systemd/Nginx configuration and starts the managed
   services. PostgreSQL, Garage, Ollama, and the gateway remain external
   processes with their own lifecycle.

This is source- and artifact-composable, not a single-process appliance. A
successful build produces a coherent bundle, while a successful deployment
also requires host provisioning, credentials, model availability, service
startup, and a gateway configuration.

The remaining deployment choices must be explicit: whether the gateway is
enabled and which configuration starts it; which optional Python services are
enabled; which Ollama models or external provider are used; and which database
migrations and credentials are installed. The current supervisor does not
start the standalone gateway, even though Nginx has a gateway route.

### Services and ownership

| Component                   | Process / endpoint                    | Role and state                                                                                                                                                              |
| --------------------------- | ------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `sgrn`                      | Native supervisor CLI                 | Installs configuration, starts/stops the managed unit set, pulls Ollama models, and invokes a semantic indexing pass.                                                       |
| `SGRN-nginx.service`        | Nginx, ports 80 and 443               | Redirects HTTP to HTTPS and routes `/sgrn/*` to loopback services. TLS files and Nginx config live under the SGRN data directory.                                           |
| `SGRN-datastore.service`    | `sgrn_datastore`, `127.0.0.1:5000`    | C++ API, authentication, dashboard, storage metadata, search, and indexing APIs. Requires PostgreSQL and a healthy Garage admin endpoint.                                   |
| `SGRN-garage.service`       | Garage, ports 3900, 3901, 3903        | S3-compatible object service, cluster RPC, and admin API. Requires a Garage binary, generated `garage.toml`, and a one-time node layout/bucket setup.                       |
| `postgresql.service`        | System PostgreSQL, normally port 5432 | Owns the `sgrn` database. It is installed and managed by the operating system, not by SGRN's supervisor. The schema uses `pgcrypto`, `pg_trgm`, `unaccent`, and `pgvector`. |
| `SGRN-platform.service`     | Python API, `127.0.0.1:8098`          | Optional control-plane API and dashboard front. Install its venv and dashboard before deploying its unit.                                                                   |
| `SGRN-prompt.service`       | Python API/UI, `127.0.0.1:8099`       | Optional assistant UI and API. Uses datastore identity and configured datastore/gateway APIs.                                                                               |
| `SGRN-semantic-index.timer` | systemd timer                         | Schedules the oneshot semantic worker. The worker is deliberately not run as part of unit deployment.                                                                       |
| Semantic worker             | Python `sgrn-semantic-index`          | Extracts/indexes documents, stores vectors and chunks, and calls Ollama for embeddings. Requires pgvector, Garage credentials, and the embedding model.                     |
| Gateway                     | Native `gateway`, `127.0.0.1:8000`    | Protocol adapters, telemetry, and gateway dashboard/API. It is independently deployable; configure and start it separately from the current supervisor unit set.            |
| Ollama                      | Ollama service/API, `127.0.0.1:11434` | External inference runtime. The supervisor attempts to start `ollama.service` and pulls `qwen3:8b` and `bge-m3`.                                                            |

Python service units are optional. `sgrn_datastore --config-systemd` skips
platform or prompt units if their executable is not installed in the selected
data directory. A route to a service that is not running will return a proxy
error, commonly `502 Bad Gateway`.

### Data directories

The default SGRN data directory is `~/.sgrn`; pass `--data-dir DIR` to the
supervisor to choose another directory. The directory contains `.env`, staged
Nginx and systemd configuration, certificates, Garage metadata and objects,
logs, and Python service data/virtual environments. PostgreSQL's database
files remain in the system PostgreSQL cluster. Ollama owns its model cache
(normally `~/.ollama/models`, unless `OLLAMA_MODELS` is configured); model
downloads are therefore managed by Ollama rather than stored in PostgreSQL or
Garage. Docling model assets are staged under the SGRN data directory when
available.

Keep `.env` private. It contains PostgreSQL, JWT, and Garage credentials.
Backups must include both PostgreSQL and Garage data, plus the datastore's
encryption key store; a database-only restore can leave metadata pointing to
missing or undecryptable objects.

## Dependencies

### Build machine

The Linux build needs xmake, a C++23 compiler, Python 3, Bun for web dashboards,
and Rust/Cargo for the Docling FFI. Native datastore builds also use PostgreSQL
and Drogon development libraries, OpenSSL, Zstd, SQLite, c-ares, UUID, and
JSONCPP development packages. The detailed package list and cross-compilation
notes are in [Build Guide](../../documentation/BUILD.md).

### Target machine

Install these before the first deployment:

- Linux with systemd and sudo access.
- PostgreSQL supported by the SGRN build, with the matching pgvector extension
  package installed before schema initialization. The operating-system
  `postgresql.service` must be running.
- Garage v2.x binary on the service PATH, such as `/usr/local/bin/garage`.
- Nginx and curl. SGRN deploys its own Nginx configuration and service unit.
- Ollama installed locally. Either its `ollama.service` must be startable by
  systemd or `ollama serve` must already be running while models are pulled.
- Network access and disk capacity for the selected Ollama models. Defaults
  are `qwen3:8b` and `bge-m3`.
- Python 3 with `venv` and pip if platform, prompt, or semantic Python services
  are to be installed.

The semantic schema defines `vector(1024)`, so `bge-m3` is the matching default
embedding model. Changing to a different vector dimension requires a schema
migration and a compatible worker configuration.

## Build the binaries

From the repository root:

```bash
xmake f -p linux -m release -y
xmake -j4
```

The Linux release output used below is `.dist/linux-static/bin/`. It should
contain `sgrn` and `sgrn_datastore`. Keep the binaries together so the
supervisor can locate its datastore companion. The build also embeds SQL,
configuration templates, and the datastore dashboard in the datastore binary.

## First installation

1. Install and start PostgreSQL. Install the pgvector package matching that
   PostgreSQL version before initializing the SGRN database.
2. Install Garage and Nginx. Confirm `garage` is on the systemd service PATH.
3. Build the binaries and keep `sgrn` beside `sgrn_datastore`.
4. Run the supervisor as the regular deployment user:

   ```bash
   .dist/linux-static/bin/sgrn install --data-dir "$HOME/.sgrn"
   ```

   The first run creates the SGRN configuration, guides secret setup, creates
   the database schema, deploys systemd units, starts the managed services,
   attempts to start Ollama, and pulls the chat and embedding models. The
   database initialization is destructive if a database already exists; read
   the prompt carefully and only confirm a rebuild when its data can be
   discarded.

   Installation is tracked as atomic, resumable phases. The supervisor writes
   `~/.sgrn/var/deployment.state` only after each phase commits successfully:

   ```text
   preflight → initialize → render → deploy → start → models → complete
   ```

   Each phase is recorded as `running`, `done`, or `failed`. If a phase fails,
   `sgrn install` exits without claiming completion; rerunning it retries the
   deployment while preserving an existing database. Concurrent installs are
   rejected using `~/.sgrn/var/deployment.lock`.

   The same journal records artifact entries for the `sgrn` and
   `sgrn_datastore` binaries, each copied Docling model with SHA-256, each
   Ollama model request, and the generated systemd service set. Inspect the
   complete machine-readable record with:

   ```bash
   cat "$HOME/.sgrn/var/deployment.state"
   ```

   The reusable artifact primitives live in
   `sgrn/lib/utils/include/sgrn/utils/deployment.hpp`: artifact hashing and
   atomic file-copy/rename are shared utility operations rather than
   supervisor-only behavior.

5. `sgrn install` automatically bootstraps Garage when its health endpoint
   reports that the single-node layout is missing: it discovers the local
   node, assigns the configured capacity, applies the layout, imports the SGRN
   S3 key, creates `sgrn-uploads`, and grants read/write access. Set
   `SGRN_GARAGE_CAPACITY` before installation to override the default `50G`.
   The Garage data directory must have sufficient capacity for that value.
6. Install the optional Python services through the native supervisor. Their
   package sources are embedded and compressed into `sgrn`; installation
   extracts them atomically, creates the venvs, and stages configuration:

   ```bash
   .dist/linux-static/bin/sgrn install
   ```

   The standalone scripts remain useful for development or partial installs.
   When `~/.sgrn/.env` contains the deployment PostgreSQL and Garage
   credentials, the semantic installer derives `~/.sgrn/semantic.env` from
   them. Existing semantic credentials are preserved across supervisor
   installations. Check that file before enabling scheduled indexing.

7. Start the gateway separately if its API/dashboard routes are required.
   Confirm its configured listener matches the Nginx upstream at
   `127.0.0.1:8000`.

The dashboard entry point is `https://localhost/sgrn/`. The datastore and
gateway interfaces are routed under `/sgrn/datastore/` and `/sgrn/gateway/`;
the prompt interface is `/sgrn/prompt/` when the optional prompt runtime is
installed. A self-signed certificate is generated for local setup, so browsers
will report a certificate warning until a trusted certificate is configured.

### Indexing provenance and semantic diagnostics

Document extraction and semantic indexing are separate lifecycles. Each
document records `extraction_status` with its extractor version/time, and
`semantic_status` (`pending`, `indexed`, `failed`, or `not_requested`) with the
semantic indexer version, chunker, embedding model, chunk count, completion
time, and retained failure text. Search results identify the actual retrieval
method: `full_text`, `fuzzy_trigram`, or `semantic_vector`.

#### Reindexing after an embedding-model change

The semantic worker retries documents marked `pending` or `failed`, records the
model used for each indexed document, and detects model/chunker provenance
changes. The supervisor exposes an explicit reindex command that updates both
the worker and prompt query-embedding configuration.

For a model with the existing 1024-dimensional output, use a maintenance
window and run:

```bash
# Pull the model, update both configurations, restart prompt, and start a
# resumable reindex pass.
.dist/linux-static/bin/sgrn reindex --embedding-model <new-embedding-model>

psql -d sgrn -c "SELECT semantic_embedding_model, semantic_status, count(*) FROM indexing.documents WHERE extraction_status='extracted' GROUP BY semantic_embedding_model, semantic_status;"
```

Do not change to a different vector dimension without a schema and query
migration. The current semantic query can see old chunks while a bulk reindex
is in progress, so a production upgrade should either use a maintenance window
or introduce a separate model-versioned vector index before switching traffic.

```bash
sudo systemctl status SGRN-prompt.service SGRN-semantic-index.timer --no-pager
sudo journalctl -u SGRN-prompt.service -u SGRN-semantic-index.service -n 100 --no-pager
curl -sS http://127.0.0.1:8099/v1/health | jq
```

The prompt health endpoint reports datastore, dashboard, and embedding
readiness. Semantic-search errors preserve the upstream HTTP status/body or
the embedding-provider exception, rather than reducing every failure to an
opaque 502.

## Day-to-day commands

```bash
.dist/linux-static/bin/sgrn status
sudo .dist/linux-static/bin/sgrn start
sudo .dist/linux-static/bin/sgrn stop
sudo .dist/linux-static/bin/sgrn restart
.dist/linux-static/bin/sgrn models
.dist/linux-static/bin/sgrn index
```

`sgrn status` prints the deployment journal before service status, so the last
committed phase and failure reason remain visible even when systemd is offline.
The journal is a progress record, not a rollback mechanism: a failed phase may
leave already-committed earlier phases running, and recovery resumes on the
next safe invocation.

`start`, `stop`, and `restart` operate the SGRN-managed systemd units. The
Ollama service, PostgreSQL, and standalone gateway have their own lifecycle.
The semantic timer schedules indexing; `sgrn index` starts a one-off indexing
pass and waits for it to complete.

### Definition of done

A deployment is operational only when all applicable checks pass:

```bash
.dist/linux-static/bin/sgrn status
curl -k -f https://localhost/sgrn/api/v1/health
curl -sS http://127.0.0.1:8099/v1/health
systemctl --no-pager --full status SGRN-datastore.service SGRN-prompt.service SGRN-semantic-index.timer
ss -ltn  # confirm port 8000 when gateway routes are enabled
```

For semantic search, confirm that an extracted document reaches
`semantic_status=indexed` after `.dist/linux-static/bin/sgrn index`; a healthy
prompt service alone does not mean that a document has an embedding.

Startup is ordered: `sgrn` starts Garage, waits for `/health` to return HTTP
200, then starts Nginx and the datastore. A Garage HTTP `503` is reported as a
quorum/layout error with the exact `garage layout` recovery commands instead
of leaving the datastore in a long readiness loop.

Do not rerun datastore `--init` or `--init-db` to restart services: both are
database initialization paths and may drop/recreate the configured database.
The supervisor skips database initialization when it finds an existing
`<data-dir>/.env`. For ordinary service recovery, use `sgrn start` or
`systemctl restart <unit>`.

## Troubleshooting

| Symptom                                          | Likely cause                                                           | Checks                                                                                                                                                               |
| ------------------------------------------------ | ---------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `/sgrn/*` returns `502`                          | The Nginx upstream is not running or its dependency failed.            | `systemctl status SGRN-garage SGRN-datastore SGRN-nginx --no-pager`; `journalctl -u SGRN-garage -u SGRN-datastore -n 100 --no-pager`.                                |
| Garage restarts with “garage.toml: No such file” | An older datastore binary omitted TOML assets.                         | Rebuild with the TOML asset included, then run `sgrn install`; existing `.env` prevents database reinitialization.                                                   |
| Datastore waits for Garage                       | Garage is down or its admin API is not healthy on `127.0.0.1:3903`.    | Check Garage logs/config and `curl -f http://127.0.0.1:3903/health`.                                                                                                 |
| Garage health returns `503`                      | Garage is reachable but has no applied cluster layout/quorum.          | Re-run `sgrn install`; it performs the single-node layout, key, and bucket bootstrap automatically. Use `garage ... status` only for diagnostics if bootstrap fails. |
| Ollama pull says “could not connect”             | `ollama.service` is stopped or Ollama was not installed.               | `sudo systemctl start ollama`; check `systemctl status ollama`; alternatively run `ollama serve` and retry `sgrn models`.                                            |
| Only platform/prompt routes return `502`         | Their optional Python venv or systemd unit is absent/stopped.          | Install the respective runtime and dashboard, rerun `sgrn_datastore --config-systemd`, then check its unit journal.                                                  |
| Gateway route returns `502`                      | The independent gateway process is not listening on port 8000.         | Start the gateway with its configuration and check its own logs/listener.                                                                                            |
| Semantic worker fails                            | Missing pgvector, model, Garage bucket/credentials, or Python package. | Check `SGRN-semantic-index.service`, `semantic.env`, `ollama list`, and the PostgreSQL extension.                                                                    |

Useful logs:

```bash
journalctl -u SGRN-garage -u SGRN-datastore -u SGRN-nginx -n 100 --no-pager
journalctl -u SGRN-platform -u SGRN-prompt -u SGRN-semantic-index -n 100 --no-pager
```
