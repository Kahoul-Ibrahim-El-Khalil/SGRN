// ─────────────────────────────────────────────────────────────────────────────
// worker.ts — SGRN Industrial Telemetry Worker
// Handles high-frequency WebSocket data in a background thread.
// ─────────────────────────────────────────────────────────────────────────────
import {
  GatewayClient,
  type WorkerCommand,
  type WorkerMessage,
} from "@sgrn/gateway";

let valid_keys: Set<string> | null = null;
let client: GatewayClient | null = null;
const update_buffer: Map<string, { value: unknown; ts: number }> = new Map();
let FLUSH_INTERVAL = 32; // ~30 Hz flush rate for UI smoothness
let flush_timer: ReturnType<typeof setTimeout> | null = null;
const active_subscriptions = new Set<string>();

// ── Dictionary-mode state ─────────────────────────────────────────────────
let dictionary_mode = false;
let id_to_path = new Map<number, string>();

/** Convert a dotted PLC path (ReactorCore.rods.position_pct) to the
 *  registry key format (ReactorCore-rods/position_pct). */
function toRegistryKey(t_path: string): string {
  const dot_idx = t_path.indexOf(".");
  if (dot_idx < 0) return t_path;
  const db = t_path.substring(0, dot_idx);
  const field = t_path.substring(dot_idx + 1).replace(/\./g, "/");
  return `${db}-${field}`;
}

/** Convert a dotted PLC path to slash-separated format for subscription matching. */
function toSlashPath(t_path: string): string {
  return t_path.replace(/\./g, "/");
}

/** Checks if a given db or db/path is covered by any active subscription. */
function isSubscribed(t_db: string, t_path: string): boolean {
  if (active_subscriptions.size === 0) return false;

  const full_path = t_path ? `${t_db}/${t_path}` : t_db;
  if (active_subscriptions.has(full_path)) return true;

  for (const sub of active_subscriptions) {
    if (full_path.startsWith(sub + "/") || sub === t_db) {
      return true;
    }
  }
  return false;
}

/** Recursively flattens nested telemetry objects into a flat key-value map. */
function flattenTelemetry(
  t_db: string,
  t_path: string,
  t_value: unknown,
  t_ts: number,
): void {
  const full_key = `${t_db}-${t_path}`;
  if (t_value === null || t_value === undefined) {
    if (!isSubscribed(t_db, t_path)) return;
    if (t_path !== "" && valid_keys && !valid_keys.has(full_key)) return;
    update_buffer.set(full_key, { value: null, ts: t_ts });
    return;
  }
  if (Array.isArray(t_value)) {
    for (let i = 0; i < t_value.length; i++) {
      const sub_path = t_path ? `${t_path}/[${i}]` : `[${i}]`;
      flattenTelemetry(t_db, sub_path, t_value[i], t_ts);
    }
  } else if (typeof t_value === "object") {
    for (const k in t_value as Record<string, unknown>) {
      const sub_path = t_path ? `${t_path}/${k}` : k;
      flattenTelemetry(
        t_db,
        sub_path,
        (t_value as Record<string, unknown>)[k],
        t_ts,
      );
    }
  } else {
    if (!isSubscribed(t_db, t_path)) return;
    if (t_path !== "" && valid_keys && !valid_keys.has(full_key)) return;
    update_buffer.set(full_key, { value: t_value, ts: t_ts });
  }
}

function flush(): void {
  if (update_buffer.size === 0) return;

  const updates: Record<string, { value: unknown; ts: number }> = {};
  update_buffer.forEach((t_v, t_k) => {
    updates[t_k] = t_v;
  });

  const msg: WorkerMessage = { type: "batch", updates };
  self.postMessage(msg);
  update_buffer.clear();
}

(self as unknown as Worker).onmessage = function (
  t_e: MessageEvent<WorkerCommand>,
): void {
  // Reject cross-origin messages; dedicated worker messages have empty origin.
  if (t_e.origin && t_e.origin !== self.location.origin) {
    return;
  }
  const { command, args } = t_e.data;

  if (command === "connect") {
    let parsed_url: URL;
    try {
      parsed_url = new URL(args.url, self.location.href);
    } catch {
      return;
    }
    if (
      (parsed_url.protocol !== "ws:" && parsed_url.protocol !== "wss:") ||
      parsed_url.host !== self.location.host
    ) {
      return;
    }
    client = new GatewayClient(parsed_url.toString());
    valid_keys = null;
    dictionary_mode = false;
    id_to_path.clear();

    client.onRawMessage((t_data: unknown) => {
      const debug_msg: WorkerMessage = {
        type: "debug",
        args: {
          msg: `RAW RX: ${JSON.stringify(t_data).substring(0, 80)}...`,
          color: "#666",
        },
      };
      self.postMessage(debug_msg);

      if (!t_data || typeof t_data !== "object") return;
      const ts = Date.now();

      // Handle dictionary line from the server
      if (
        "type" in (t_data as Record<string, unknown>) &&
        (t_data as Record<string, unknown>).type === "dictionary"
      ) {
        const dict_data = t_data as {
          type: string;
          leaves: { id: number; path: string }[];
        };
        if (dict_data.leaves && Array.isArray(dict_data.leaves)) {
          id_to_path.clear();
          for (const leaf of dict_data.leaves) {
            id_to_path.set(leaf.id, leaf.path);
          }
          // Enable dictionary mode on the server
          client?.sendMessage({ command: "setDictionaryMode", enabled: true });
          dictionary_mode = true;
          const dict_msg: WorkerMessage = {
            type: "debug",
            args: {
              msg: `Dictionary mode enabled (${id_to_path.size} leaves)`,
              color: "var(--accent)",
            },
          };
          self.postMessage(dict_msg);
        }
        return;
      }

      // Dictionary-mode: flat id-keyed batch from server
      if (dictionary_mode && id_to_path.size > 0) {
        for (const id_str in t_data as Record<string, unknown>) {
          const id = Number(id_str);
          if (isNaN(id)) continue;

          const path = id_to_path.get(id);
          if (!path) continue;

          // Convert dotted path to registry key format: ReactorCore-rods/position_pct
          const full_key = toRegistryKey(path);
          const slash_path = toSlashPath(path);
          const dot_idx = path.indexOf(".");
          const db = dot_idx > 0 ? path.substring(0, dot_idx) : path;

          if (!isSubscribed(db, slash_path)) continue;
          if (valid_keys && !valid_keys.has(full_key)) continue;

          const entry = (t_data as Record<string, unknown>)[id_str];
          let value: unknown;
          let entry_ts = ts;
          if (
            entry &&
            typeof entry === "object" &&
            !Array.isArray(entry) &&
            "value" in (entry as Record<string, unknown>)
          ) {
            value = (entry as { value: unknown }).value;
            entry_ts = (entry as { ts: number }).ts || ts;
          } else {
            value = entry;
          }
          if (Array.isArray(value)) {
            // Array-of-struct leaves arrive as one value per element: fan out
            // to per-element keys matching the legacy flatten format
            // (Db-field/[i]/leaf), so seed and deltas share key space.
            // NOTE: this assumes the value array covers elements [0..N) of
            // the array field that owns the leaf (server-side contract).
            for (let i = 0; i < value.length; i++) {
              const parts = full_key.split("/");
              const leaf = parts.pop() as string;
              const elem_key = [...parts, `[${i}]`, leaf].join("/");
              if (valid_keys && !valid_keys.has(elem_key)) continue;
              update_buffer.set(elem_key, { value: value[i], ts: entry_ts });
            }
          } else {
            update_buffer.set(full_key, { value, ts: entry_ts });
          }
        }
      } else {
        // Legacy mode: nested DB-object map
        for (const db_name in t_data as Record<string, unknown>) {
          const db_data = (t_data as Record<string, unknown>)[db_name];
          if (typeof db_data !== "object" || db_data === null) continue;
          flattenTelemetry(db_name, "", db_data, ts);
        }
      }

      if (flush_timer !== null) clearTimeout(flush_timer);
      flush_timer = setTimeout(flush, FLUSH_INTERVAL);
    });

    client.onStatusChange((t_status: string) => {
      if (t_status === "CONNECTED") {
        dictionary_mode = false;
        id_to_path.clear();
      }
      const msg: WorkerMessage = { type: "status", status: t_status };
      self.postMessage(msg);
    });

    client.connect();

    const connect_msg: WorkerMessage = {
      type: "debug",
      args: { msg: `Worker connecting to ${url}`, color: "var(--accent)" },
    };
    self.postMessage(connect_msg);
  } else if (command === "subscribe") {
    const path = String(args.path);
    active_subscriptions.add(path);
    const debug_msg: WorkerMessage = {
      type: "debug",
      args: { msg: `Subscribing to ${path}`, color: "#fff" },
    };
    self.postMessage(debug_msg);
    client?.subscribe(path);
  } else if (command === "unsubscribe") {
    const path = String(args.path);
    active_subscriptions.delete(path);
    client?.unsubscribe(path);
  } else if (command === "clear_subscriptions") {
    active_subscriptions.clear();
    client?.clearSubscriptions();
    update_buffer.clear();
  } else if (command === "setFlushInterval") {
    const ms = Math.max(8, Math.min(1000, args.ms));
    FLUSH_INTERVAL = ms;
    const msg: WorkerMessage = {
      type: "debug",
      args: {
        msg: `Flush interval → ${ms}ms (~${Math.round(1000 / ms)} Hz)`,
        color: "var(--accent)",
      },
    };
    self.postMessage(msg);
  }
};
