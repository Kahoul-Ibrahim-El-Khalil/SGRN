import { writable } from "svelte/store";

export const packets = writable(0);
export const rate = writable(0);
export const statusText = writable("OFFLINE");
export const statusDotClass = writable("offline"); // offline, connected, error
export const debugLog = writable<{ msg: string; color: string }[]>([]);
export const liveTelemetryValues = writable<
  Record<string, { value: unknown; ts: number }>
>({});

let worker_ref: { postMessage: (msg: any) => void } | null = null;

export function setWorkerRef(t_w: any) {
  worker_ref = t_w;
}

export function sendWorkerCommand(t_command: string, t_args: any) {
  if (worker_ref) {
    worker_ref.postMessage({ command: t_command, args: t_args });
  }
}
