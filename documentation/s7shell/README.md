# `s7shell` Documentation

`s7shell` is SGRN's **active industrial scripting and data connectivity runtime**. Powered by an AngelScript VM compiled directly against `sgrn_core`, `sgrn_gateway`, `sgrn_plcsim`, `sgrn_scl`, and `sgrn_datastore_client`, it pairs interactive PLC engineering with programmable OT/IT automation, HIL simulation, outbound HTTP/HTTPS, cloud WAL sync, and TLS-capable northbound serving.

---

## Documentation Index

| Document                                     | Scope                                                                                |
| -------------------------------------------- | ------------------------------------------------------------------------------------ |
| [Use Cases](./use-cases.md)                  | 16 end-to-end engineering, simulation, connectivity, and edge-IoT workflows          |
| [Runnable Examples](./examples.md)           | Annotated guides to `sgrn/lib/s7shell/simulations/*.as` and CLI/REPL patterns        |
| [Complete API Reference](./api-reference.md) | Every AngelScript object, method signature, callback, global, constant, and CLI flag |

Related source docs:

- [Library Reference & Embedded CLI Docs (`--help`)](../../sgrn/lib/s7shell/README.md)
- [Simulations & Synthetic ML Pipeline](../../sgrn/lib/s7shell/simulations/README.md)
- [Component Boundary Guide (`gateway` vs `s7shell`)](../MODULES.md)

---

## Quick Start

```bash
# 1. Inspect embedded documentation directly from the binary
s7shell --help
s7shell --man

# 2. Interactive commissioning against a PLC with SCL schema + typed handles
s7shell 192.168.0.10 -r 0 -s 1 --schema plant.scl

# 3. Single-file inline-schema HIL simulation (S7:1102 + HTTP/WS Dashboard :8080)
s7shell sgrn/lib/s7shell/simulations/live_reactor_hil.as

# 4. Autonomous Edge IoT agent (Timers + Persistence + HttpClient + DatastoreClient + TLS)
s7shell sgrn/lib/s7shell/simulations/edge_iot_telemetry.as

# 5. Low-level S7Area / DataBlock safety scan with live hex dumps
s7shell sgrn/lib/s7shell/simulations/raw_io_safety_interlock.as

# 6. Multi-rate factory cell simulation with fault scheduling
s7shell sgrn/lib/s7shell/simulations/multi_rate_orchestrator.as
```

---

## Core Architectural Pillars

1. **Schema-Driven Virtual Machine (`SchemaVM`)** — Compiling `.scl` files or inline `"""..."""` SCL strings dynamically injects native AngelScript types (`Db_<Name>`, `Udt<Name>`, `FieldProxy`), letting scripts manipulate PLC structures via checked assignments (`ReactorDB.temperature = 120.5f;`).
2. **Unified `PlcRuntime`** — Owns schema + thread-safe twin memory (`PlcMemory`), discrete `I`/`Q`/`M` tag arenas, dirty observers, and `markDirty` delta propagation across S7, OPC UA, HTTP, WebSocket, and `Persistence`.
3. **Gateway & `s7shell` Separation** — [`gateway`](../gateway/index.md) stays a passive, declarative daemon; `s7shell` reuses its adapters (`NorthboundServer`, `HttpAdapter`, `WebSocketAdapter`, `OpcUaServer`, `DatastoreClient`) programmatically when custom orchestration, simulation loops, or ad-hoc protocol bridging is needed.
4. **Embedded IDE Declarations** — `s7shell emit-as` emits `s7shell_api.as` and `<schema>_api.as` for external AngelScript language servers.
