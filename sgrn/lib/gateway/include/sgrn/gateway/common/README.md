# Gateway `common/` — adapter glue

This directory holds small helpers that are shared by the gateway's protocol
adapters but still depend on gateway/twin types. Anything that does **not**
need a gateway type lives in the lower layers instead:

| Concern                     | Home                                                         |
| --------------------------- | ------------------------------------------------------------ |
| Adapter lifecycle (CRTP)    | `sgrn/common/AdapterBase.hpp`                                |
| Topic ↔ PLC path conversion | `sgrn/common/path-utils.hpp`                                 |
| Memory / security ports     | `sgrn/common/MemoryPort.hpp`, `sgrn/common/SecurityPort.hpp` |
| Hierarchical paths          | `sgrn/common/TreePath.hpp`                                   |
| Error severity vocabulary   | `sgrn/common/ErrorClass.hpp`                                 |
| Ordered publish/subscribe   | `sgrn/utils/event-bus.hpp`                                   |
| IO runtime (context + pool) | `sgrn/utils/io-runtime.hpp`                                  |

## What lives here

### `ErrorClass.hpp`

Maps a `twin::PlcMemoryError` onto the protocol-agnostic
`sgrn::common::ErrorClass` that every adapter's wire-code translator switches
on (HTTP status, UA status code, CIP general-status byte, Modbus exception
code). Kept gateway-side because it names `twin::PlcMemoryError`; `sgrn/common`
must stay independent of `sgrn_gateway_twin`.

### `SecurityHelper.hpp`

Thin `authorizeRead` / `authorizeWrite` / `authorizeConnection` wrappers over
`SecurityManager`, so adapters do not repeat the `authorizeField(...)` call
shape.

### `SchemaResolver.hpp`

Resolves a topic/PLC path to `{db_number, field_path}` via `PlcSchemaStore`,
with `Result`-based error reporting.

### `JsonLeafVisitor.hpp`

Walks a nested JSON object and emits `(path, value)` leaves — used by the
adapters that need to fan a document out into per-path operations.

## Adding an adapter

1. Inherit from `sgrn::common::AdapterBase<YourAdapter>` for lifecycle.
2. Convert paths with `sgrn::common::path_utils`.
3. Authorize with `SecurityHelper`.
4. Resolve schema with `SchemaResolver`.
5. Talk to the twin only through the ports in `sgrn/common` (see
   `gateway/adapters/ports/TwinPorts.hpp` for the production bindings).

This keeps adapters buildable and testable without the gateway daemon, and
keeps `sgrn/common` free of gateway dependencies.
