# sgrn/apps — entry points

One directory per executable or service: native apps use `main.cpp` +
`CMakeLists.txt` (+ `README.md`); Python services keep their launcher here and
implementation under `sgrn/python/`. Library code lives in `sgrn/lib/`; apps
only wire entrypoints to libraries. Or run
`scripts/scaffold.py app <name>` to generate this layout.

## Adding a new app

1. `sgrn/apps/<name>/main.cpp` — the entry point. Copy the closest
   existing app; keep the `runMain`/`main_cb` exit-code convention.
2. `sgrn/apps/<name>/CMakeLists.txt`:
   - `sgrn_add_component_executable(TARGET <name> SOURCES main.cpp ...)`
     (target name = binary name; user-facing, don't prefix).
   - `PRIVATE_LIBS` for everything it links; PCH is attached to multi-TU
     libraries in `sgrn/lib/` (`sgrn_pch_datastore`, `sgrn_pch_gateway`,
     `sgrn_pch_s7shell`, `sgrn_pch_ml`, `sgrn_pch_std`) — single-file apps
     should not enable `sgrn.pch`.
   - `sgrn_target(<name>)` then
     `sgrn_install_component_executable(TARGET <name> COMPONENT <comp>)`.
   - `target_include_directories` with `${CMAKE_SOURCE_DIR}`-absolute
     paths only — never `${CMAKE_CURRENT_SOURCE_DIR}/include` (there is
     no include tree here).
3. Gate the subdir in this file's list below on the same `SGRN_BUILD_*`
   option as the libraries it needs (`WIN_LIBS_LIST` and Threads are
   already provided here).
4. Packaging: add the target to the right `sgrn_package_runtime_dependencies`
   bundle at the bottom of this file (targets must exist first — that is
   why packaging lives here, not in the lib files).
5. If integration-tested, add the binary path to `tests/ts/src/GatewayProcess.ts`
   or `tests/run_tests.py` (binaries land in
   `.build/<preset>/sgrn/apps/<name>/<name>`).
6. Write `sgrn/apps/<name>/README.md`: role, usage (quote `--help`),
   config, dependencies.

Python service exception: keep the installable package and tests under
`sgrn/python/<name>/`, expose a small launcher in `sgrn/apps/<name>/`, and
document its independent environment and release artifact.

## Conventions

- One `main.cpp` per app; anything reusable belongs in `sgrn/lib/`.
- Generated sources (asset headers) stay with the producing library and are
  shared via `CACHE INTERNAL` dir variables (see `sgrn_datastore` precedent).

## Native platform supervisor

The `sgrn` binary is the outward-facing lifecycle controller for the bundled
platform. It keeps the gateway, datastore, prompt service, semantic worker,
Garage, PostgreSQL, and Nginx as separate processes while making their shared
data directory and service lifecycle one contract:

```bash
sgrn install --data-dir ~/.sgrn
sgrn start
sgrn status
sgrn index
sgrn reindex --embedding-model bge-m3
```

Nginx serves the authenticated `/sgrn/` namespace and routes the dashboard and
service APIs; `sgrn` owns starting and stopping that stack.

`reindex --embedding-model MODEL` pulls the embedding model, updates the
semantic worker and prompt query configuration, and starts a resumable pass.
Documents whose recorded model or chunker differs are automatically rebuilt.

`sgrn install` is phased and resumable. It records phase state in
`~/.sgrn/var/deployment.state` and rejects concurrent installs using
`~/.sgrn/var/deployment.lock`. The committed phases are `preflight`,
`initialize`, `render`, `deploy`, `start`, `models`, and `complete`; inspect
them with `sgrn status`.
