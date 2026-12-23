# SGRN

[![CI](https://github.com/Kahoul-Ibrahim-El-Khalil/SGRN/actions/workflows/ci.yml/badge.svg)](https://github.com/Kahoul-Ibrahim-El-Khalil/SGRN/actions/workflows/ci.yml)

**SGRN** is an open-source C++ and Python framework that connects industrial control systems to AI through one typed, schema-driven model of the plant. It provides a multi-protocol gateway with a digital twin, a soft-PLC and plant simulator, and tools for storing, replaying and analysing plant data.

SGRN eliminates the brittle, manual byte-offset mapping common in industrial telemetry integration by using **declarative SCL (Structured Control Language) schemas as the single source of truth**. The same schema gives every signal its name, unit, range and permitted operations, so that AI systems built on top can be checked against it.

![SGRN architecture: a deterministic harness (gateway, datastore, S7Shell) with an AI layer that proposes actions and a checker that validates them](documentation/images/architecture.png)

_Blue boxes exist today, orange are prototypes, red dotted are to build, and gray dotted (plant, operator) are external to the project._

> [!TIP]
> **Research experiments:** for plant anomaly detection, split-conformal uncertainty quantification and the pipeline orchestrator, see [**`experiments/`**](./experiments/README.md) and [**`experiments/flare/`**](./experiments/flare/README.md).

---

## Status

| Works today                                                                                      | In progress / not yet validated                                     |
| :----------------------------------------------------------------------------------------------- | :------------------------------------------------------------------ |
| Gateway with typed digital twin and embedded web dashboard                                       | LLM agent                                                           |
| Datastore with document storage, indexing, search, and audit                                     | Live-plant validation                                               |
| S7Shell soft-PLC and plant simulator                                                             | S7Shell as the runtime through which approved actions reach a plant |
| Composable native supervisor, dashboards, platform/prompt services, and semantic indexing worker | Production-scale indexing and model operations                      |
| Autoencoder and split-conformal detector (simulated data)                                        |                                                                     |

All results so far use simulated plant data and Siemens PLCSIM Advanced. SGRN has not been validated on a live plant.

---

## Key Capabilities & Objectives

- **Declarative memory coupling:** parses Siemens S7 SCL schemas into dynamic memory maps and protocol ASTs, removing hardcoded byte offsets from edge middleware.
- **Protocol convergence:** ingests and normalizes multi-protocol telemetry (Siemens S7, Modbus, OPC-UA, HTTP/JSON, WebSockets) into an in-memory shadow digital twin.
- **Deterministic edge execution:** an AngelScript-driven soft-PLC (`s7shell`) executes control logic, simulates thermodynamic processes and enforces safety interlocks with low-latency, predictable timing.
- **High-throughput write-ahead logging (WAL):** records atomic state changes into compressed Zstandard archives for loss-tolerant edge buffering and exact historical replay.
- **Uncertainty-aware ML:** PyTorch autoencoders with split-conformal calibration (`sgrn.ml`) detect process drift. The conformal guarantee assumes exchangeable data, which industrial time series only approximate.

---

## Codebase Architecture

The detailed architecture reference is [**`docs/platform/architecture.md`**](./docs/platform/architecture.md).
It explains the repository layers, runtime topology, data ownership, document
and telemetry flows, identity boundaries, and deployment model.

The repository is organized into distinct, cohesive layers:

```
SGRN/
├── sgrn/                       # Core C++ libraries and runtime modules
│   ├── apps/                   # Executable entry points (gateway, s7shell, replay, dataset)
│   ├── lib/
│   │   ├── scl/                # Industrial SCL schema AST parser and memory layout generator
│   │   ├── gateway/            # Shadow memory digital twin, policy engine, OPC-UA/HTTP/WS hub
│   │   ├── s7shell/            # AngelScript soft-PLC runtime and process simulator
│   │   ├── datastore/          # Resilient time-series buffer and storage adapters
│   │   ├── scripting/          # AngelScript C++ bindings and sandboxing
│   │   ├── core/ & utils/      # Thread pools, allocators, IPC, and logging
│   │   └── sdk/                # C++ client SDK for external IT integrations
│   └── python/                 # Python package (sgrn)
│       ├── gateway.py          # Python client bindings for the gateway REST/WS APIs
│       └── sgrn/ml/            # Manifold ML, device abstraction, conformal UQ, and pipelines
├── experiments/                # Research benchmark suite & pipeline orchestrator
│   ├── flare/                  # Self-contained gas dehydration & blocked-flare experiment
│   └── orchestrate.py          # Pipeline orchestrator (ingestion -> training -> evaluation)
├── demos/                      # Interactive gateway scenarios, soft-PLC simulations, and live twins
├── documentation/              # Technical specifications, build manuals, and architecture guides
└── actions/ & scripts/         # Automated database setup, web packaging, and code generation
```

---

## Core Utilities & Binaries

Building the project produces several core binaries:

| Utility            | Description                 | Primary Role                                                                                                                                                            |
| :----------------- | :-------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **`gateway`**      | Real-time telemetry hub     | Ingests PLC telemetry into a mutex-protected shadow digital twin; exposes OPC-UA, WebSockets and HTTP APIs; enforces security policies; serves embedded web dashboards. |
| **`s7shell`**      | Soft-PLC & scripting engine | Runs AngelScript against shadow memory; executes process physics and PDU-optimized read/write batching.                                                                 |
| **`sgrn_replay`**  | WAL replayer                | Replays compressed `.jsonl.zst` or `.bin.zst` archives into running gateways with adjustable speed and pacing.                                                          |
| **`sgrn_dataset`** | Feature extraction tool     | Decodes raw write-ahead logs against an SCL schema into CSV/Parquet datasets for ML pipelines.                                                                          |
| **`datastore`**    | Edge persistence engine     | Buffers, spools and forwards telemetry to PostgreSQL or S3-compatible storage.                                                                                          |

---

## Primary Use Cases

### 1. Unified multi-protocol edge convergence

Factories often have separate protocol silos (S7 for PLCs, Modbus for ancillary sensors, OPC-UA for SCADA). SGRN serves as a single edge hub: it ingests heterogeneous streams, normalizes them into one shadow memory, and projects the state over standard REST, WebSocket or OPC-UA endpoints.

### 2. Declarative PLC integration (no recompilation)

When an automation engineer updates a PLC DataBlock (for example adding a sensor or changing a UDT), traditional gateways need code updates, offset recalculation and redeployment. With SGRN, the engineer updates the `.scl` schema, and the runtime updates memory offsets, REST routes and OPC-UA node hierarchies without recompiling or restarting edge services.

### 3. Edge soft-PLC control

Instead of streaming high-frequency data to a remote server for simple control decisions, `s7shell` runs AngelScript scripts directly against shadow memory and batches writes into PDU-optimized packets, for edge-level interlocks and closed-loop control.

### 4. Resilient edge historian and replay

During network partitions, SGRN buffers process updates into compressed write-ahead logs (`.zst`). When connectivity returns, data streams forward without gaps. Past incidents can be replayed into a twin gateway with `sgrn_replay`.

### 5. Plant supervision research

Coupling SGRN's telemetry with `sgrn.ml` enables unsupervised manifold anomaly detection. By extracting multi-dimensional process trajectories and calibrating non-conformity scores with split-conformal prediction, the detector flags faults early. In the simulated blocked-flare scenario it raises a warning well before the simulated shutdown (see `experiments/flare/`).

### 6. Embedded observability

`gateway` and `datastore` embed compiled web dashboards (Svelte/React,
compressed with Zstandard, baked into C++ binary headers). The prompt React
dashboard is built by xmake and served by the separate Python prompt service.
The authenticated platform front is `/sgrn/`; it reports health and links to
the independently deployable `/sgrn/prompt/`, `/sgrn/gateway/`, and
`/sgrn/datastore/` applications.

## Optional features

### docling — Document conversion for the storage index

The `--docling=y/n` option enables document conversion via the docling.rs C FFI, allowing PDFs, Office documents, and other formats to be converted to Markdown/text for indexing in the storage layer.

- `--docling=y/n` (default: enabled; the dependency is expected under `third_party/docling` or via an explicit root).
- `--docling_dir=/path` — Explicit docling-cpp checkout root (else `$DOCLING_DIR`/`$DOCLING_ROOT`).
- `--docling_models_dir=/path` — ONNX models directory (default: `<docling_dir>/.models`).
- `--docling_build=y/n` — Build `libdocling_ffi.a` with cargo when missing (default: true).
- `--docling_static=y/n` — Statically embed Docling (default: true; use `n` for a bundled `libdocling_ffi.so`).
- `--docling_fetch=y/n` — Clone `docling.rs` into `third_party/docling` when missing (default: true).
- `--docling_download_models=y/n` — Download the ~867 MB ONNX models automatically (default: true).

If docling is enabled but cargo is unavailable and no prebuilt `libdocling_ffi.a` is present, the configure step will error. The docling-cpp source is at <https://github.com/docling-project/docling.rs>.

---

## Building SGRN

SGRN uses **[xmake](https://xmake.io/)** with automatic dependency resolution (`xmake/packages.lua` and `deps-versions.lua`). No Micromamba or Conda environment is required.

### Build Prerequisites

- **Linux x86_64** (Debian 12+/13, Ubuntu 22.04+, Fedora, Arch, etc.)
- **xmake** (`>= 2.8.5`) and a **C++23** compiler (`gcc >= 13` or `clang`)
- **Rust/Cargo** (stable; xmake builds the Docling FFI automatically)
- **Python 3**, **`zstd`** CLI (for VFS asset compression), and **[Bun](https://bun.sh/)** (for web dashboards; skip with `--web=n`)
- **Toolchain / build helpers**: `git`, `cmake`, `ninja-build`, `pkg-config`, `autoconf`, `automake`, `libtool`, `bison`, `flex`, `perl` (a full `build-essential` set plus these is recommended)
- **System libraries for native Linux datastore**: `libpq-dev`, `libdrogon-dev` (>= **1.9.11**, pulls `libtrantor-dev`), `libjsoncpp-dev` (headers for the jsoncpp that system Drogon links against), `libssl-dev`, `zlib1g-dev`, `libsqlite3-dev`, `uuid-dev`, `libzstd-dev`, `libc-ares-dev`

> On native Linux, Drogon is linked from the system (`libdrogon-dev`) when it is >= 1.9.11; otherwise (for example Debian 13/Trixie 1.9.0 or Ubuntu 24.04 1.8.7) it is built from source automatically. Cross builds always compile Drogon from source.

### Build

```bash
git clone <repository-url>
cd SGRN

# Native static release build (outputs to .dist/linux-static/bin/)
xmake f -p linux -m release -y
xmake
```

Docling is enabled by default. During the first build, xmake clones `docling.rs` into the Git-ignored `third_party/docling/`, builds its FFI library with Cargo, and downloads the ONNX models. Disable this for a minimal build with `xmake f --docling=n`.

> [!NOTE]
> For debug/shared builds, cross-compilation (**Windows x64** via MinGW, **Linux ARM64**), build options, and adding new dependencies, see [**`documentation/BUILD.md`**](./documentation/BUILD.md) and [**`xmake/README.md`**](./xmake/README.md).

---

## Installing the SGRN stack

The supported installation path is the native `sgrn` supervisor. It assembles
separate components; it does not merge them into one process.

| Component        | Installation/runtime role                                                |
| ---------------- | ------------------------------------------------------------------------ |
| `sgrn`           | Supervisor, deployment journal, lifecycle commands, model provisioning   |
| `sgrn_datastore` | C++ API, identity, documents, storage, search, audit, embedded dashboard |
| Garage           | S3-compatible object storage for uploaded files and derived content      |
| PostgreSQL       | Host-managed relational database and vector/full-text indexes            |
| Nginx            | TLS termination and `/sgrn/*` reverse-proxy boundary                     |
| `gateway`        | Separate C++ telemetry/digital-twin process on `127.0.0.1:8000`          |
| Platform API     | Optional Python control plane on `127.0.0.1:8098`                        |
| Prompt service   | Optional Python assistant/UI on `127.0.0.1:8099`                         |
| Semantic worker  | Optional Python indexing worker scheduled by systemd                     |
| Ollama           | External local chat and embedding runtime                                |

### 1. Prepare the target host

Install these before running the supervisor:

- Linux with systemd and sudo
- PostgreSQL with `pgvector` available, and the system `postgresql.service` running
- Nginx and `curl`
- Garage v2.x available as `garage` on the systemd service `PATH`
- Ollama, if prompt or semantic indexing is required
- Python 3, `venv`, and pip for the optional Python services

The build machine prerequisites are listed above; the complete target-host
requirements are in the [platform deployment guide](docs/platform/deployment.md).

### 2. Build the native artifacts

```bash
xmake f -p linux -m release -y
xmake
```

The release artifacts are staged under `.dist/linux-static/bin/`, including
`sgrn`, `sgrn_datastore`, `gateway`, `s7shell`, replay/dataset tools, and
related utilities. Keep `sgrn` and `sgrn_datastore` together when deploying.

### 3. Install the core stack

Run the supervisor as the regular deployment user:

```bash
.dist/linux-static/bin/sgrn install --data-dir "$HOME/.sgrn"
.dist/linux-static/bin/sgrn status
```

The first install creates secrets/configuration, initializes the database,
stages TLS and service configuration, deploys Garage/Nginx/datastore units,
starts the managed stack, and pulls the configured Ollama models.

Garage bootstrap is performed by `sgrn install`: it discovers the local node,
applies the single-node layout, imports the configured SGRN access key, creates
the upload bucket, and grants its permissions. If Garage is reachable but
reports `503`, the supervisor performs this bootstrap before starting the
datastore.

### 4. Add optional platform services

The platform, prompt, and semantic Python package sources are embedded as
compressed assets in the native `sgrn` supervisor. `sgrn install` extracts them
atomically, creates their venvs, installs the packages, and stages their
configuration. The standalone installer scripts remain available for
development or partial installations:

```bash
DATA_DIR="$HOME/.sgrn"
python3 scripts/install_platform.py --data-dir "$DATA_DIR"
python3 scripts/install_platform_dashboard.py --data-dir "$DATA_DIR"
python3 scripts/install_prompt.py --data-dir "$DATA_DIR"
python3 scripts/install_prompt_dashboard.py --data-dir "$DATA_DIR"
python3 scripts/install_semantic_indexer.py --data-dir "$DATA_DIR"

# Reconcile their systemd units after installing the runtimes.
sudo .dist/linux-static/bin/sgrn_datastore --config-systemd
sudo .dist/linux-static/bin/sgrn start
```

Start the `gateway` separately with its gateway configuration when telemetry
or gateway routes are needed. It is intentionally not started by the current
`sgrn` service stack.

### What is assembled, and what remains deployment-specific?

The repository has a composable source-to-artifact path: xmake builds the C++
binaries, embeds their web/configuration assets, builds the prompt React
dashboard into `prompt_web_assets.hpp`, and packages the Python service
sources for extraction by `sgrn install`. This produces a coherent bundle of
build artifacts.

The bundle is not a complete appliance. Deployment still supplies PostgreSQL
with pgvector, Garage, Nginx, Ollama and its models, systemd, secrets, and a
gateway configuration/process. The gateway is the main remaining lifecycle
ambiguity: it is built and routed by Nginx, but the current supervisor does not
start it. Treat gateway enablement, optional Python services, model/provider
selection, and database migrations as explicit deployment choices.

See [the deployment guide](docs/platform/deployment.md) for the service graph,
composition boundary, and operational definition of done.

### 5. Track and recover deployment

Installation is resumable and recorded atomically in:

```text
$HOME/.sgrn/var/deployment.state
```

The phases are:

```text
preflight → initialize → render → deploy → start → models → complete
```

The journal also records binary fingerprints, Docling model SHA-256 values,
individual Ollama model status, and the generated systemd service set. Use:

```bash
.dist/linux-static/bin/sgrn status
cat "$HOME/.sgrn/var/deployment.state"
```

If installation stops, rerun the same `sgrn install` command. Existing
`.env` configuration causes database initialization to be skipped, preserving
the database. Do not use datastore `--init` or `--init-db` for routine service
restarts; those are initialization paths and can be destructive.

For the complete service graph, data ownership, backup requirements, Garage
setup, and troubleshooting, see [platform deployment](docs/platform/deployment.md).

---

## Quick Verification & Demos

### Run the interactive gateway demo

To verify the build, list and launch one of the built-in simulated plants (soft-PLC skids). The data comes from the simulator, not from a live plant:

```bash
python3 demos/gateway.py --list
python3 demos/gateway.py simple_skid
```

Open the unified platform at `https://localhost/sgrn/` after deployment.
The prompt workspace links to the gateway and datastore dashboards.

**If the gateway does not start:** in this scenario `s7shell` and the gateway talk over the S7 protocol on port 102, which is a privileged port on Linux. Either run the demo with elevated rights:

```bash
sudo python3 demos/gateway.py simple_skid
```

or allow unprivileged programs to bind ports from 102 upward until the next reboot, then run the demo normally:

```bash
sudo sysctl -w net.ipv4.ip_unprivileged_port_start=102
python3 demos/gateway.py simple_skid
```

### Run the anomaly-detection experiment

To run the end-to-end plant anomaly-detection experiment on simulated data, with live progress:

```bash
python3 experiments/flare check
python3 experiments/flare run --output-dir scratch/quick_test
```

---

## License

This project is licensed under the **GNU Affero General Public License v3 (AGPLv3)**. See the [`LICENSE`](./LICENSE) file for details.
