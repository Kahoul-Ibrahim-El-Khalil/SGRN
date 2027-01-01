import {
  packets,
  rate,
  statusText,
  statusDotClass,
  debugLog,
  liveTelemetryValues,
  setWorkerRef,
} from "./telemetryStore";
import { fetchRegistryHeaders, ws } from "@sgrn/gateway";

// Shared telemetry boot for both dashboard variants (gateway App and
// replay ReplayApp). A replay dashboard inherits this — same worker,
// same /ws telemetry — but never imports the docs components.
export async function bootTelemetry(): Promise<void> {
  try {
    const registry = await fetchRegistryHeaders();

    const worker = new Worker(new URL("../worker.ts", import.meta.url), {
      type: "module",
    });
    setWorkerRef(worker);

    const ws_url = ws("/ws");
    worker.postMessage({
      command: "connect",
      args: { url: ws_url },
    });

    if (registry.dbs) {
      registry.dbs.forEach((t_db) => {
        worker.postMessage({
          command: "subscribe",
          args: { path: t_db.name },
        });
      });
    }

    let last_packet_time = Date.now();

    worker.onmessage = (t_e) => {
      const msg = t_e.data;
      if (msg.type === "status") {
        statusText.set(msg.status);
        if (msg.status === "CONNECTED") {
          statusDotClass.set("connected");
        } else if (msg.status.startsWith("ERROR")) {
          statusDotClass.set("error");
        } else {
          statusDotClass.set("offline");
        }
      } else if (msg.type === "debug") {
        debugLog.update((t_logs) => [...t_logs.slice(-99), msg.args]);
      } else if (msg.type === "batch") {
        const now = Date.now();
        const elapsed = now - last_packet_time;
        last_packet_time = now;
        if (elapsed > 0) {
          const hz = Math.round(1000 / elapsed);
          rate.set(hz);
        }
        liveTelemetryValues.update((t_values) => {
          const next = { ...t_values };
          let count = 0;
          for (const key in msg.updates) {
            next[key] = msg.updates[key];
            count++;
          }
          packets.update((t_p) => t_p + count);
          return next;
        });
      }
    };
  } catch (err) {
    console.error("Telemetry initialization failed:", err);
  }
}
