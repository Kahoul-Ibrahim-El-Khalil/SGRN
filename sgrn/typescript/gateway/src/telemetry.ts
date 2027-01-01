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
  private raw_listeners: Set<RawMessageCallback> = new Set();
  private status_listeners: Set<StatusCallback> = new Set();
  private reconnect_interval = 5000;
  private reconnect_timer: ReturnType<typeof setTimeout> | null = null;
  private url: string;

  constructor(t_url: string) {
    this.url = t_url;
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
      // A second connect() must not open a second socket.
      if (this.socket) return { data: undefined };
      if (this.reconnect_timer) clearTimeout(this.reconnect_timer);
      this.reconnect_timer = null;

      this.socket = new WebSocket(parsed.toString());

      this.socket.onopen = () => {
        this.connected = true;
        this.notifyStatus("CONNECTED");
        this.subscriptions.forEach((t_path) => this.subscribe(t_path, true));
      };

      this.socket.onclose = () => {
        this.connected = false;
        this.socket = null;
        this.notifyStatus("DISCONNECTED");
        this.reconnect_timer = setTimeout(
          () => this.connect(),
          this.reconnect_interval,
        );
      };

      this.socket.onerror = (t_err: Event) => {
        this.notifyStatus("ERROR: Connection Refused or SSL Blocked");
        console.error("S7Gateway WebSocket Error:", t_err);
      };

      this.socket.onmessage = (t_event: MessageEvent<string>) => {
        try {
          const data: unknown = JSON.parse(t_event.data);
          this.raw_listeners.forEach((t_cb) => t_cb(data));
          if (data && typeof data === "object") {
            const d = data as Record<string, unknown>;
            if (d["updates"] && Array.isArray(d["updates"])) {
              (d["updates"] as unknown[]).forEach((t_u) =>
                this.notifyUpdate(t_u),
              );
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
          const safe_preview = String(t_event.data)
            .replace(/[\r\n\x00-\x1f\x7f]/g, " ")
            .slice(0, 200);
          console.warn("Non-JSON message received:", safe_preview);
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

  /** Closes the socket and stops reconnecting. */
  disconnect(): void {
    if (this.reconnect_timer) clearTimeout(this.reconnect_timer);
    this.reconnect_timer = null;
    if (this.socket) {
      this.socket.onclose = null;
      this.socket.close();
      this.socket = null;
    }
    this.connected = false;
    this.notifyStatus("DISCONNECTED");
  }

  subscribe(t_path: string, t_force = false): SgrnResult<void> {
    if (!t_force && this.subscriptions.has(t_path)) return { data: undefined };
    this.subscriptions.add(t_path);
    if (!this.socket || !this.connected) {
      return { data: undefined };
    }
    try {
      this.socket.send(JSON.stringify({ command: "subscribe", path: t_path }));
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to send subscribe: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  unsubscribe(t_path: string): SgrnResult<void> {
    this.subscriptions.delete(t_path);
    if (!this.socket || !this.connected) {
      return { data: undefined };
    }
    try {
      this.socket.send(
        JSON.stringify({ command: "unsubscribe", path: t_path }),
      );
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
      return { data: undefined };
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

  sendMessage(t_msg: Record<string, unknown>): SgrnResult<void> {
    if (!this.socket || !this.connected) {
      return { error: "WebSocket is not connected", scope: ErrorScope.Network };
    }
    try {
      this.socket.send(JSON.stringify(t_msg));
      return { data: undefined };
    } catch (e) {
      return {
        error: `Failed to send message: ${e instanceof Error ? e.message : String(e)}`,
        scope: ErrorScope.Runtime,
      };
    }
  }

  onRawMessage(t_callback: RawMessageCallback): () => boolean {
    this.raw_listeners.add(t_callback);
    return () => this.raw_listeners.delete(t_callback);
  }

  onUpdate(t_callback: UpdateCallback): () => boolean {
    this.listeners.add(t_callback);
    return () => this.listeners.delete(t_callback);
  }

  onStatusChange(t_callback: StatusCallback): () => boolean {
    this.status_listeners.add(t_callback);
    t_callback(this.connected ? "CONNECTED" : "DISCONNECTED");
    return () => this.status_listeners.delete(t_callback);
  }

  private notifyUpdate(t_data: unknown): void {
    this.listeners.forEach((t_cb) => t_cb(t_data));
  }

  private notifyStatus(t_status: string): void {
    this.status_listeners.forEach((t_cb) => t_cb(t_status));
  }
}
