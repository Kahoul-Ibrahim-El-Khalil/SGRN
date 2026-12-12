import type { SgrnResult } from "./types";
import { ErrorScope } from "./types";

type RawMessageCallback = (data: unknown) => void;
type UpdateCallback = (data: unknown) => void;
type StatusCallback = (status: string) => void;

export class GatewayClient {
  private socket: WebSocket | null = null;
  private connected = false;
  private subscriptions: Set<string> = new Set();
  private listeners: Set<UpdateCallback> = new Set();
  private rawListeners: Set<RawMessageCallback> = new Set();
  private statusListeners: Set<StatusCallback> = new Set();
  private reconnectInterval = 5000;
  private url: string;

  constructor(url: string) {
    this.url = url;
  }

  connect(): SgrnResult<void> {
    try {
      const parsed = new URL(this.url);
      if (parsed.protocol !== "ws:" && parsed.protocol !== "wss:") {
        return {
          error: `Unsupported WebSocket protocol: ${parsed.protocol}`,
          scope: ErrorScope.Network,
        };
      }
      this.socket = new WebSocket(parsed.toString());

      this.socket.onopen = () => {
        this.connected = true;
        this.notifyStatus("CONNECTED");
        this.subscriptions.forEach((path) => this.subscribe(path, true));
      };

      this.socket.onclose = () => {
        this.connected = false;
        this.socket = null;
        this.notifyStatus("DISCONNECTED");
        setTimeout(() => this.connect(), this.reconnectInterval);
      };

      this.socket.onerror = (err: Event) => {
        this.notifyStatus("ERROR: Connection Refused or SSL Blocked");
        console.error("S7Gateway WebSocket Error:", err);
      };

      this.socket.onmessage = (event: MessageEvent<string>) => {
        try {
          const data: unknown = JSON.parse(event.data);
          this.rawListeners.forEach((cb) => cb(data));
          if (data && typeof data === "object") {
            const d = data as Record<string, unknown>;
            if (d["updates"] && Array.isArray(d["updates"])) {
              (d["updates"] as unknown[]).forEach((u) => this.notifyUpdate(u));
              return;
            }
            if (
              d["event"] === "update" ||
              (d["db"] !== undefined && d["value"] !== undefined)
            ) {
              this.notifyUpdate(data);
            }
          }
        } catch {
          const safePreview = String(event.data)
            .replace(/[\r\n\x00-\x1f\x7f]/g, " ")
            .slice(0, 200);
          console.warn("Non-JSON message received:", safePreview);
        }
      };

      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to initialize WebSocket: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Network,
      };
    }
  }

  subscribe(path: string, force = false): SgrnResult<void> {
    if (!force && this.subscriptions.has(path)) return { data: undefined };
    this.subscriptions.add(path);
    if (!this.socket || !this.connected) {
      return { data: undefined };
    }
    try {
      this.socket.send(JSON.stringify({ command: "subscribe", path }));
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to send subscribe: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  unsubscribe(path: string): SgrnResult<void> {
    this.subscriptions.delete(path);
    if (!this.socket || !this.connected) {
      return { error: "WebSocket is not connected", scope: ErrorScope.Network };
    }
    try {
      this.socket.send(JSON.stringify({ command: "unsubscribe", path }));
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to send unsubscribe: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  clearSubscriptions(): SgrnResult<void> {
    this.subscriptions.clear();
    if (!this.socket || !this.connected) {
      return { error: "WebSocket is not connected", scope: ErrorScope.Network };
    }
    try {
      this.socket.send(JSON.stringify({ command: "clear_subscriptions" }));
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to clear subscriptions: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  sendMessage(msg: Record<string, unknown>): SgrnResult<void> {
    if (!this.socket || !this.connected) {
      return { error: "WebSocket is not connected", scope: ErrorScope.Network };
    }
    try {
      this.socket.send(JSON.stringify(msg));
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to send message: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  onRawMessage(callback: RawMessageCallback): () => boolean {
    this.rawListeners.add(callback);
    return () => this.rawListeners.delete(callback);
  }

  onUpdate(callback: UpdateCallback): () => boolean {
    this.listeners.add(callback);
    return () => this.listeners.delete(callback);
  }

  onStatusChange(callback: StatusCallback): () => boolean {
    this.statusListeners.add(callback);
    callback(this.connected ? "CONNECTED" : "DISCONNECTED");
    return () => this.statusListeners.delete(callback);
  }

  private notifyUpdate(data: unknown): void {
    this.listeners.forEach((cb) => cb(data));
  }

  private notifyStatus(status: string): void {
    this.statusListeners.forEach((cb) => cb(status));
  }
}
