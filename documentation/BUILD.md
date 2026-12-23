# SGRN Build, Dependency & Deployment Guide

This document explains SGRN's **xmake** build system, dependency management, cross-compilation targets, and how to deploy and bootstrap `sgrn_datastore` on a target Linux host.

> **Note:** SGRN has migrated from CMake + Micromamba to **xmake**. No Micromamba/Conda environment or `aws-sdk-cpp` installation is required.

---

## Directory Layout

| Path                  | Purpose                                                                                          |
| :-------------------- | :----------------------------------------------------------------------------------------------- |
| `xmake.lua`           | Root build definition (toolchains, C++23 standard, rules, targets)                               |
| `deps-versions.lua`   | Centralized dependency version pins (`SGRN_DEPS`)                                                |
| `xmake/options.lua`   | Build options (`xmake f --name=value`)                                                           |
| `xmake/packages.lua`  | Third-party dependency declarations (`xmake-repo` + custom recipes)                              |
| `xmake/packages/`     | Custom xmake package recipes (`drogon`, `open62541`, `snap7`, `libpq`, etc.)                     |
| `xmake/rules.lua`     | Compiler policy, hardening flags, sanitizers, and PCH                                            |
| `xmake/tasks.lua`     | Custom tasks (`stage`, `generate-views`, `crud-generate`)                                        |
| `xmake/modules/sgrn/` | Lua modules for VFS asset compression, web bundling, and ORM/CRUD codegen                        |
| `sgrn/`               | SGRN libraries, apps, CRUD manifests, and web dashboards                                         |
| `.build/`             | xmake build artifacts, compiled binaries (`.build/<plat>/<arch>/<mode>/`), and generated headers |
| `.prefix/`            | Staged public headers (`.prefix/include/sgrn`) and cached LibTorch                               |

---

## 1. Prerequisites

### Build Prerequisites (Development / CI Host)

- **xmake** `>= 2.8.5` (on Ubuntu: `sudo add-apt-repository -y ppa:xmake-io/xmake && sudo apt install -y xmake`; on Debian Trixie+: `sudo apt install -y xmake`)
- **C++23 compiler**: `gcc` / `g++` (recommended on Linux; locked by `xmake.lua`) or `clang`
- **ccache** (recommended on Linux; used automatically when installed, with a normal compiler fallback)
- **Python 3** (for ORM/CRUD codegen and asset generation)
- **[Bun](https://bun.sh/)** (builds the React/Svelte web dashboards; pass `--web=n` to reuse existing `dist`/`build` outputs)
- **Rust/Cargo** (stable toolchain; builds the Docling FFI library automatically)
- **System dev packages (native Linux — used as prebuilt libraries by `xmake/packages.lua`)**:
  ```bash
  # Debian / Ubuntu
  sudo apt install build-essential cmake ninja-build pkg-config git \
    autoconf automake libtool bison flex \
    libssl-dev zlib1g-dev libzstd-dev libsqlite3-dev libc-ares-dev uuid-dev \
    libpq-dev libdrogon-dev libtrantor-dev libjsoncpp-dev \
    libreadline-dev libncurses-dev zstd python3 perl ccache
  ```
  `libdrogon-dev` (>= **1.9.11**) and `libpq-dev` are needed for the datastore
  backend; `libdrogon-dev` pulls in `libtrantor-dev`. `libjsoncpp-dev` is
  required alongside it because jsoncpp is part of Drogon's public API: when
  the system Drogon is linked, xmake links the matching system jsoncpp instead
  of building a pinned copy from source. Ubuntu 26.04+ ships a
  suitable Drogon (1.9.11); Ubuntu 24.04 ships 1.8.7 and Debian 13/Trixie ships
  1.9.0, both of which are too old — on those releases `xmake` automatically
  builds Drogon from source instead (see §4). `perl` is required when OpenSSL is
  built from source for cross targets.
- **Cross-compilation toolchains (optional)**:
  - Windows x64: `x86_64-w64-mingw32-gcc` / `x86_64-w64-mingw32-g++` (`mingw-w64`)
  - Linux ARM64: `aarch64-linux-gnu-gcc` / `aarch64-linux-gnu-g++` (`g++-aarch64-linux-gnu`)

### Runtime Prerequisites (Target Linux Deployment Host)

On a target machine running `sgrn_datastore`:

- **PostgreSQL** (`sudo apt install postgresql` / `dnf install postgresql-server`) — managed by system `postgresql.service`
- **NGINX** (`sudo apt install nginx` / `dnf install nginx`) — started by `SGRN-nginx.service` with SGRN's own `nginx.conf`
- **Garage v2.x** — single binary placed on `PATH` (e.g., `/usr/local/bin/garage` or alongside `sgrn_datastore` in `SGRN_BIN_DIR`)

---

## 2. Building SGRN

All third-party dependencies are resolved and cached automatically by `xmake` on first configure (`xmake/packages.lua`). Docling is enabled by default: xmake clones `docling.rs` into `third_party/docling`, builds its FFI library with Cargo, and downloads the ONNX models when they are missing. The checkout is Git-ignored. The default release is self-contained with static Docling linkage; use `--docling_static=n` only when intentionally packaging `lib/libdocling_ffi.so` beside the binary.

### Native Linux (Static Release — Default)

On native Linux, `xmake` links the system Drogon (`libdrogon-dev`) when the
installed version is **>= 1.9.11**. If no system Drogon is found, or the
installed one is older (e.g. Debian 13/Trixie 1.9.0, Ubuntu 24.04 1.8.7), Drogon
is built from source automatically. Cross builds always build Drogon from
source.

```bash
xmake f -p linux -m release -y
xmake
```

The default native build includes the datastore and gateway binaries and
builds their embedded dashboards. It also builds the prompt React artifact via
the `sgrn_prompt_dashboard` target; the prompt Python service itself is not
linked into either C++ binary.

The web/source assembly path is:

```text
React source -> Vite build -> xmake asset compressor
             -> prompt_web_assets.hpp -> sgrn install
             -> ~/.sgrn/prompt/dashboard/
```

The platform, prompt, and semantic Python packages follow the same principle:
their sources are packaged as supervisor assets, extracted into separate
runtime directories, and installed into separate virtual environments. The
bundle is reproducible at the source/artifact level while retaining
independent runtime processes.

The complete boundary between build composition and host deployment is
documented in [Platform composition](../docs/platform/composition.md).
The component and data-flow architecture is documented in
[Platform architecture](../docs/platform/architecture.md).

To build products individually:

```bash
xmake build sgrn_datastore        # datastore + embedded dashboard + prompt artifact
xmake build gateway               # gateway + embedded dashboard
xmake build sgrn_prompt_dashboard # prompt React artifact only
```

To disable the optional Docling provisioning for a minimal build:

```bash
xmake f --docling=n
```

Outputs:

- Binaries (apps & tests): `.build/linux/x86_64/release/` (`sgrn_datastore`, `gateway`, `s7shell`, `mbproxy`, `sgrn_replay`, `sgrn_dataset`, `sclc`, `sgrn_wal_dump`, `datastore_shell`, etc.)
- Generated assets & ORM headers: `.build/gen/`

### Native Linux (Debug with Shared Libraries)

```bash
xmake f -p linux -m debug -k shared -y
xmake
```

### Cross-Compilation

> `datastore` and `torch` are automatically disabled on `mingw`, `windows`, and `cross` targets (`xmake/options.lua`).

```bash
# Windows x86_64 (MinGW, static runtime) -> .build/mingw/x86_64/release/
xmake f -p mingw -a x86_64 -m release -y
xmake -j"$(nproc)"

# Linux ARM64 -> .build/cross/arm64/release/
xmake f -p cross -a arm64 --cross=aarch64-linux-gnu- -m release -y
xmake -j"$(nproc)"
```

### Running Tests

Tests are enabled and compiled by default (`--tests=y`):

```bash
xmake -j"$(nproc)"
xmake test -v -j"$(nproc)"

# Focused suites:
xmake test -g tests/unit -v
xmake test -g tests/integration -v
xmake test -g tests/database -v
```

---

## 3. Build Options & Custom Tasks

Configure options with `xmake f --<option>=<value>`:

| Option             | Default            | Description                                                                                              |
| :----------------- | :----------------- | :------------------------------------------------------------------------------------------------------- |
| `datastore`        | `y` (native Linux) | Build the datastore backend (Drogon / PostgreSQL)                                                        |
| `torch`            | `y` (non-Windows)  | Build LibTorch ML targets (`--torch=n` to disable)                                                       |
| `torch_dir`        | `""`               | Custom LibTorch root (else `$LIBTORCH`, `$TORCH_DIR`, conda, or auto-downloaded to `.prefix/libtorch-*`) |
| `opc`              | `y`                | Enable OPC UA support in `s7shell`                                                                       |
| `tests`            | `y`                | Build test executables (compiled by default; run via `xmake test`)                                       |
| `pch`              | `y`                | Enable precompiled headers (`xmake/pch/`); use `--pch=n` for low-memory builds                           |
| `native`           | `y` (native)       | Pass `-march=native` in release builds                                                                   |
| `web`              | `y`                | Rebuild web dashboards with Bun (`n` = reuse existing build output)                                      |
| `prompt_dashboard` | `y`                | Build the React prompt dashboard used by the Python prompt service                                       |
| `sanitize`         | `""`               | Sanitizers: `asan`, `ubsan`, `tsan`, or `asan,ubsan`                                                     |
| `auto_codegen`     | `y`                | Auto-regenerate ORM/CRUD views when SQL or manifests change (`xmake/modules/sgrn/codegen.lua`)           |

Custom tasks:

```bash
xmake stage            # Copy public headers into .prefix/include/sgrn
xmake generate-views   # Regenerate Drogon ORM models and CRUD views
xmake crud-generate    # Regenerate CRUD handlers from YAML manifests
```

---

## 4. Dependency Management

Dependencies are pinned in `deps-versions.lua` and declared in `xmake/packages.lua`:

- C++ and version-pinned packages (`fmt`, `jsoncpp`, `cxxopts`, `unordered_dense`, `glaze`, `crow`, `asio`, `cpp-httplib`, `ixwebsocket`) come from `xmake-repo` with `{shared = false}`.
- Native Linux uses system packages for `openssl`, `zlib`, `sqlite3` and `libuuid` (their `-dev` packages are required — there is no automatic fallback to `xmake-repo` when they are missing). `zstd` and `c-ares` are always built from source on native because distro versions are older than the releases pinned in `deps-versions.lua`.
- Drogon and libpq are special-cased: `libpq` comes from the system on native Linux, while Drogon uses the system `libdrogon-dev` only when it is **>= 1.9.11** and otherwise builds from source. This decision is made at configure time in `xmake/packages.lua`.
- Cross-compilation (`mingw`/`windows`/`cross`) always builds target-arch static libraries from source, because xmake does not support system packages in cross mode.
- Custom/niche packages (`snap7`, `angelscript`, `opener`, `sqlite_modern_cpp`, `open62541`, `drogon`, `libmodbus`, `xml_h`, `reproc`, `libpq`, `readline`, `sgrn_torch`) live in `xmake/packages/*.lua`.
- S3 operations use the built-in `NativeS3Client` (Drogon `HttpClient` + OpenSSL SigV4) — `aws-sdk-cpp` is no longer used.

---

## 5. Deploying & Bootstrapping `sgrn_datastore`

`sgrn_datastore` embeds the React datastore dashboard, flattened PostgreSQL
schema, NGINX configs, and systemd unit templates. The prompt dashboard is a
separate static artifact and the prompt backend is a separate Python package.
This keeps the services independently deployable while allowing the datastore
deployment flow to install the complete platform.

### Quick Start on a Target Machine

The current bundled deployment uses the native `sgrn` supervisor and defaults
to `~/.sgrn`. Follow the [platform deployment guide](../docs/platform/deployment.md)
for the authoritative service graph, installation order, optional Python
services, lifecycle commands, and recovery procedures. The datastore-specific
commands below are retained for build and migration reference.

```bash
# 1. Install system runtime dependencies
sudo apt install postgresql nginx    # or dnf install postgresql-server nginx
# Ensure `garage` (v2.x) is in /usr/local/bin/ (or the same directory as sgrn_datastore)

# 2. Copy the binary
sudo cp .dist/linux-static/bin/sgrn_datastore /usr/local/bin/

# 3. Initialize secrets, configs, self-signed TLS certs, and PostgreSQL schema
#    (Add --non-interactive to auto-generate all secrets without prompts)
sudo sgrn_datastore --init

# 4. Install the prompt runtime and dashboard built by xmake/Bun
python3 scripts/install_prompt.py --data-dir ~/.sgrn
python3 scripts/install_prompt_dashboard.py --data-dir ~/.sgrn

# 5. Deploy and start the unified systemd/Nginx platform
sudo sgrn_datastore --config-systemd

# 5. Verify installation & listening ports
sgrn_datastore --verify-install --allow-insecure
```

### How Bootstrapping Works

- **Operation directory**: The supervisor defaults to `~/.sgrn` for the invoking user (`SUDO_USER` is respected when invoked via `sudo`).
- **PostgreSQL**: Uses the system `postgresql.service` on `127.0.0.1:5432`. When `--init` or `--init-db` runs via `sudo` without `POSTGRES_SUPERUSER_PASSWORD`, it automatically bootstraps via Unix socket `peer` auth as the system `postgres` user (`su -s /bin/sh postgres`), requiring no manual `createuser` or `pg_hba.conf` edits.
- **NGINX**: `SGRN-nginx.service` runs `/usr/bin/env nginx` using SGRN's staged `${SGRN_DATA_DIR}/nginx/nginx.conf`, with temp buffers (`client_body_temp_path`, `proxy_temp_path`, etc.) directed inside `${SGRN_DATA_DIR}/var/tmp/nginx/` so non-root NGINX works under systemd `ProtectSystem=strict`.
- **Systemd units deployed**:
  - `SGRN-datastore.service` (`:5000`, requires `postgresql.service`, `SGRN-garage.service`, `SGRN-nginx.service`)
  - `SGRN-garage.service` (`:3900` S3, `:3903` admin)
  - `SGRN-nginx.service` (`:80` redirect, `:443` TLS reverse proxy)
  - `SGRN-platform.service` (`:8098`, authenticated control-plane front at `/sgrn/`)
  - `SGRN-prompt.service` (`:8099`, public UI only through `/sgrn/prompt/`)
  - `sgrn.service` (umbrella unit)

The public dashboard namespace is:

```text
https://host/sgrn/
https://host/sgrn/gateway/
https://host/sgrn/datastore/
```

The prompt sign-in uses the datastore session endpoint. The same Bearer
session is reused by the datastore and gateway dashboards. Legacy public
dashboard paths (`/prompt/`, `/gateway/`, `/datastore/`) return 404.

### Useful Maintenance Flags

```bash
sgrn_datastore --generate-config        # Re-render staged configs & systemd templates without touching .env secrets
sudo sgrn_datastore --init-db --force   # Drop & recreate database from embedded schema
sgrn_datastore --rotate POSTGRES_PASSWORD --rotate JWT_SECRET
sgrn_datastore --backup-db              # pg_dump backup into ~/.sgrn/backup/
sgrn_datastore --backup-garage          # S3 object backup with SHA-512 verification
```
