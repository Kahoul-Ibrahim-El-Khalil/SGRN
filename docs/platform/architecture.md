# SGRN system architecture

This is the architectural reference for SGRN. It describes the repository
structure, the runtime products, the data plane, the control plane, the
document/LLM path, and the boundaries between components.

## Architectural idea

SGRN separates deterministic plant interaction from storage, reasoning, and
deployment:

```text
plant protocols -> gateway/digital twin -> APIs and WAL
documents       -> datastore/indexing   -> full-text and vector retrieval
retrieval + telemetry -> prompt service -> answer or reviewable proposal
all components  -> supervisor           -> reproducible deployment
```

The gateway and datastore are not an LLM. The prompt service is not a PLC. The
semantic indexer does not decide permissions. Each component has a narrow
responsibility and communicates through HTTP, PostgreSQL, Garage, or generated
artifacts rather than through private implementation coupling.

## System layers

| Layer                   | Responsibility                                | Main implementation                      |
| ----------------------- | --------------------------------------------- | ---------------------------------------- |
| Plant/edge              | PLC protocols, simulators, process state      | S7, Modbus, OPC-UA adapters, simulations |
| Digital twin            | Typed live state, policies, telemetry APIs    | `gateway` C++ application                |
| Deterministic execution | Soft-PLC scripts, interlocks, replay          | `s7shell`, AngelScript, WAL tools        |
| Persistence             | Identity, documents, objects, indexing, audit | `sgrn_datastore`, PostgreSQL, Garage     |
| Semantic retrieval      | Chunking and embedding materialization        | `sgrn-semantic-index`, pgvector, Ollama  |
| AI/control plane        | Prompting, retrieval orchestration, proposals | Platform API and prompt Python services  |
| Delivery                | Build, asset assembly, lifecycle, models      | xmake and `sgrn` supervisor              |
| Public boundary         | TLS, routing, browser namespace               | Nginx                                    |

These layers can be installed together, but they remain separate processes.
The supervisor coordinates lifecycle; it does not turn the layers into a
single binary or a shared in-process object graph.

## Repository structure

```text
SGRN/
├── sgrn/
│   ├── apps/                  executable entry points and supervisor
│   ├── lib/
│   │   ├── gateway/           protocols, twin, policies, gateway HTTP APIs
│   │   ├── datastore/         API, identity, storage, indexing, migrations
│   │   ├── scl/               SCL AST parsing and typed memory layout
│   │   ├── s7shell/           soft-PLC and process simulation
│   │   ├── scripting/         AngelScript integration and sandboxing
│   │   ├── codecs/            wire/protocol codecs
│   │   └── core, utils, sdk/  shared runtime and client libraries
│   ├── python/
│   │   ├── prompt/            FastAPI prompt/RAG service
│   │   ├── platform/          control-plane API and dashboard
│   │   ├── semantic/          Garage -> chunks -> pgvector worker
│   │   └── sgrn/              Python gateway client and ML package
│   └── web/                   datastore, gateway, and prompt UIs
├── xmake/                     build options, packages, rules, tasks
├── scripts/                   installers, deployment helpers, generators
├── demos/                     simulator and local scenario entry points
├── experiments/               research pipelines and anomaly detection
├── documentation/             product/API/build documentation
└── docs/platform/             platform architecture and operations
```

### Where to make a change

| Change                          | Primary location                                       | Usually also requires                       |
| ------------------------------- | ------------------------------------------------------ | ------------------------------------------- |
| S7 field/schema behavior        | `sgrn/lib/scl`, `sgrn/lib/gateway`, `sgrn/lib/s7shell` | schema/tests and generated bindings         |
| Gateway endpoint or policy      | `sgrn/lib/gateway`                                     | gateway API/client docs and dashboard       |
| Datastore API or auth           | `sgrn/lib/datastore`                                   | migration, handler/service tests, API docs  |
| Document extraction/indexing    | datastore indexing services                            | migration or semantic worker compatibility  |
| Semantic model/chunking         | `sgrn/python/semantic`                                 | reindex workflow and dimension validation   |
| Prompt retrieval/agent behavior | `sgrn/python/prompt`                                   | prompt API/UI and identity behavior         |
| Dashboard behavior              | `sgrn/web/<product>`                                   | xmake asset target and runtime serving path |
| Deployment lifecycle            | `sgrn/apps/sgrn`, systemd templates                    | deployment guide and recovery procedure     |
| Package/build behavior          | `xmake/`, root `xmake.lua`                             | build guide and reproducibility check       |

## Runtime topology

```mermaid
flowchart TB
    Browser[Browser or API client]
    Nginx[Nginx TLS and routing]
    Platform[Platform API :8098]
    Prompt[Prompt API/UI :8099]
    Datastore[Datastore C++ :5000]
    Gateway[Gateway C++ :8000]
    PG[(PostgreSQL :5432)]
    Garage[(Garage S3 :3900)]
    Ollama[Ollama :11434]
    Timer[Semantic systemd timer]
    Worker[Semantic index worker]

    Browser --> Nginx
    Nginx --> Platform
    Nginx --> Prompt
    Nginx --> Datastore
    Nginx --> Gateway
    Platform --> Datastore
    Platform --> Gateway
    Prompt --> Datastore
    Prompt --> Gateway
    Datastore --> PG
    Datastore --> Garage
    Timer --> Worker
    Worker --> PG
    Worker --> Garage
    Worker --> Ollama
    Prompt --> Ollama
```

### Process responsibilities

#### Gateway

The gateway is the real-time edge process. It maps industrial protocols into
typed state, maintains a shadow digital twin, exposes telemetry, and applies
gateway-side policies. It may run with a simulator or a live protocol adapter.
It is independently deployable and, currently, must be started separately from
the supervisor-managed service stack.

#### Datastore

The datastore is the durable application backend. It owns users, sessions,
organisations, domains, files, document metadata, extracted content, ACLs,
full-text search, semantic vector metadata, and audit records. It uses
PostgreSQL for relational/index data and Garage for object content.

The datastore enforces access control at the search and document boundaries.
The prompt service must pass the caller's Bearer identity; it does not receive
a privileged bypass token for document retrieval.

#### Semantic index worker

The worker is a scheduled oneshot process, not part of the datastore request
path. It reads extracted document content from Garage, splits it into chunks,
calls the configured embedding provider, stores chunk objects in Garage, and
stores 1024-dimensional vectors in PostgreSQL/pgvector.

The worker records model, chunker, indexer version, count, timestamp, and
failure state. A model or chunker change automatically makes old documents
reindex candidates. The supervisor command
`sgrn reindex --embedding-model MODEL` updates both index and query embedding
configuration before starting the pass.

#### Prompt service

The prompt service provides the assistant API and dashboard. For a knowledge
query it:

1. authenticates or validates the caller's datastore session;
2. embeds the query using its configured embedding model;
3. sends the vector and caller token to the datastore search API;
4. fetches permitted chunk/document content;
5. combines retrieved evidence with optional gateway telemetry;
6. streams an answer or creates a human-reviewable proposal.

The prompt service does not directly query PostgreSQL or Garage. This keeps
ACL enforcement in the datastore and lets prompt remain independently
deployable.

#### Platform service

The native platform service is the control-plane web front and dashboard. It
reports service/model/deployment health and provides operator controls. Its
current compatibility control worker is private to localhost while its
handlers are migrated from Python; browsers never connect to that worker.
The platform is not the real-time gateway and does not replace the datastore's
identity or search authority.

## Data ownership and flows

### Telemetry flow

```text
PLC / simulator
      │ S7, Modbus, OPC-UA, HTTP, WebSocket
      ▼
gateway typed twin
      ├── live REST/WebSocket/OPC-UA views
      ├── policy and script evaluation
      └── WAL / replay path
              ▼
      dataset and ML experiments
```

The gateway's typed schema is derived from SCL and protocol definitions. The
schema is the semantic source for fields and layout; downstream consumers
should use field names/types and not duplicate byte offsets.

### Document flow

```text
upload -> Garage object + PostgreSQL file metadata
       -> extraction -> PostgreSQL content + tsvector
       -> semantic worker -> Garage chunk object + pgvector row
       -> permission-aware search -> prompt evidence
```

Extraction and semantic indexing are separate states. The important lifecycle
is:

```text
pending -> extracted -> semantic pending -> indexed
                         └───────────────> failed
```

Full-text and trigram search can work after extraction. Semantic search also
requires indexed chunks and a compatible query embedding model.

### Identity flow

```text
user sign-in -> datastore session
             -> Bearer token
             -> prompt/platform/gateway identity validation
             -> ACL/policy-scoped request
             -> audit record where applicable
```

The datastore is the identity provider in the bundled configuration. Gateway
and prompt can also run standalone with their own development configuration,
but that mode is not equivalent to the production bundled identity path.

## Build and asset architecture

```mermaid
flowchart LR
    Sources[C++ / Python / SQL / UI sources]
    Xmake[xmake dependency and target graph]
    Vite[Vite/Bun UI builds]
    Headers[Generated compressed asset headers]
    Native[Native binaries]
    PythonAssets[Embedded Python assets]
    Install[sgrn install]
    Runtime[Extracted files, venvs, systemd, Nginx]

    Sources --> Xmake
    Sources --> Vite
    Vite --> Headers
    Xmake --> Native
    Sources --> PythonAssets
    Headers --> Native
    Native --> Install
    PythonAssets --> Install
    Install --> Runtime
```

The datastore and gateway web applications are embedded into their native
binaries as compressed generated headers. The prompt dashboard is assembled
into `prompt_web_assets.hpp`, then extracted to the prompt runtime directory
because it is served by Python. Generated headers and Vite outputs are
regenerable build products, not source files.

The build therefore produces a coherent artifact set, while installation
still depends on PostgreSQL, Garage, Nginx, Ollama, systemd, credentials, and
the gateway's independent configuration.

## Security boundaries

| Boundary              | Responsibility                                               |
| --------------------- | ------------------------------------------------------------ |
| Nginx                 | TLS termination, public path routing, certificate boundary   |
| Datastore session     | User/service authentication and session revocation           |
| Datastore ACL         | Organisation/domain/file/chunk visibility                    |
| Gateway policy        | Telemetry/command authorization and plant-side policy        |
| Prompt execution flag | Controls whether approved proposals may execute              |
| Audit subsystem       | Records authentication, administration, and data actions     |
| Systemd sandbox       | Process user, filesystem, device, and privilege restrictions |

The LLM is advisory by default. Prompt execution is disabled in the default
configuration, and proposals are intended to remain reviewable before any
plant write. A document retrieval result is evidence, not an authorization to
issue a control command.

## Deployment architecture

The supervisor owns the shared data directory and renders the managed units:

```text
<data-dir>/
├── .env                         deployment secrets
├── semantic.env                 semantic model and storage credentials
├── prompt.env                   prompt model/provider settings
├── platform.env                 platform service settings
├── runtime/python/              extracted Python package sources
├── venv/                        platform/prompt/semantic environments
├── prompt/dashboard/            extracted prompt SPA
├── garage/                      Garage config and object data
├── nginx/                       rendered TLS and proxy config
├── systemd/                     rendered service units
└── var/deployment.state         resumable deployment journal
```

The lifecycle is:

```text
preflight -> initialize -> render -> deploy -> start -> models -> complete
```

The gateway is the one major runtime exception: the binary is built and Nginx
has a route, but the current supervisor does not start its process. A deployment
that needs telemetry or `/sgrn/gateway/` must configure and start it explicitly.

## Design invariants

1. Plant writes require an explicit actor and policy decision.
2. Document search is permission-scoped at the datastore boundary.
3. PostgreSQL metadata and Garage objects must be backed up together.
4. Embedding model and vector dimension must match between indexing and query.
5. Generated UI headers are build outputs, not hand-maintained source.
6. Service boundaries use public contracts; products do not read each other's
   private tables.
7. A healthy process does not imply a ready feature: semantic readiness also
   requires indexed documents, and gateway readiness requires a configured
   listener.

## Architecture status

The source and artifact composition path is implemented. The current open
architecture items are deployment-profile selection, a versioned platform
manifest, supervisor ownership of the gateway lifecycle, atomic model-versioned
vector cutover, and validation against a live plant. The current local/PC and
simulator scenarios are suitable for development and research, not evidence of
live-plant safety.

## Related references

- [Platform composition and deployment](composition.md)
- [Platform deployment operations](deployment.md)
- [Build and dependency guide](../../documentation/BUILD.md)
- [Web asset pipeline](../../sgrn/web/README.md)
- [Datastore architecture](../../documentation/datastore/architecture/overview.md)
- [Identity model](../identity.md)
- [PC document/LLM scenario](../../documentation/PC_DOCUMENT_LLM_SCENARIO.md)
