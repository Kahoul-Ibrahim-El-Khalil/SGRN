export type Llm = {
  provider?: string;
  model?: string;
  state?: string;
  loaded?: boolean;
  available?: boolean;
  available_models?: string[];
  error?: string | null;
};

export type Service = {
  name: string;
  state: string;
  status?: number;
  latency_ms?: number;
  error?: string;
  llm?: Llm;
};

export type Health = {
  status: string;
  services: Service[];
  checked_at: number;
  llm?: Llm;
  deployment?: { state: string; values?: Record<string, string> };
};

export type GatewayAdmin = {
  service?: {
    service?: string;
    state?: string;
    sub_state?: string;
    main_pid?: number;
    started_at?: string;
    error?: string;
  };
  runtime?: Service;
  config_path?: string;
  config_dir?: string;
};

import type { PlatformCapabilities } from "../../shared/capabilities";

export type Capabilities = PlatformCapabilities;

export interface PlatformAuthState {
  token: string;
  email: string;
  password: string;
  busy: boolean;
  error: string;
}

export interface PlatformStatusState {
  health: Health | null;
  capabilities: Capabilities | null;
  action: string;
  llmModel: string;
}

export interface GatewayEditorState {
  admin: GatewayAdmin | null;
  config: string;
  schema: string;
}

export interface LogViewerState {
  service: string;
  content: string;
}

export interface PlatformState<TTheme extends string = string> {
  theme: TTheme;
  auth: PlatformAuthState;
  status: PlatformStatusState;
  gateway: GatewayEditorState;
  logs: LogViewerState;
}

export type PlatformAction<TTheme extends string = string> =
  | { type: "theme/set"; theme: TTheme }
  | { type: "auth/field"; field: "email" | "password"; value: string }
  | { type: "auth/start" }
  | { type: "auth/signIn"; token: string }
  | { type: "auth/signOut" }
  | { type: "auth/error"; error: string }
  | {
      type: "status/loaded";
      health: Health;
      gateway?: GatewayAdmin;
      capabilities?: Capabilities;
    }
  | { type: "status/action"; message: string }
  | { type: "status/llmModel"; model: string }
  | { type: "gateway/files"; config: string; schema?: string }
  | { type: "gateway/config"; value: string }
  | { type: "gateway/schema"; value: string }
  | { type: "logs/loaded"; service: string; content: string }
  | { type: "logs/clear" };

export function createInitialPlatformState<TTheme extends string>(
  theme: TTheme,
  token: string,
): PlatformState<TTheme> {
  return {
    theme,
    auth: { token, email: "", password: "", busy: false, error: "" },
    status: { health: null, capabilities: null, action: "", llmModel: "" },
    gateway: { admin: null, config: "", schema: "" },
    logs: { service: "", content: "" },
  };
}

export function platformReducer<TTheme extends string>(
  state: PlatformState<TTheme>,
  action: PlatformAction<TTheme>,
): PlatformState<TTheme> {
  switch (action.type) {
    case "theme/set":
      return { ...state, theme: action.theme };

    case "auth/field":
      return {
        ...state,
        auth: { ...state.auth, [action.field]: action.value },
      };
    case "auth/start":
      return {
        ...state,
        auth: { ...state.auth, busy: true, error: "" },
      };
    case "auth/signIn":
      return {
        ...state,
        auth: {
          ...state.auth,
          token: action.token,
          password: "",
          busy: false,
          error: "",
        },
      };
    case "auth/signOut":
      return {
        ...state,
        auth: { ...state.auth, token: "", busy: false, error: "" },
      };
    case "auth/error":
      return {
        ...state,
        auth: { ...state.auth, busy: false, error: action.error },
      };

    case "status/loaded":
      return {
        ...state,
        auth: { ...state.auth, error: "" },
        status: {
          ...state.status,
          health: action.health,
          capabilities: action.capabilities ?? state.status.capabilities,
          llmModel: state.status.llmModel || action.health.llm?.model || "",
        },
        gateway: action.gateway
          ? { ...state.gateway, admin: action.gateway }
          : state.gateway,
      };
    case "status/action":
      return { ...state, status: { ...state.status, action: action.message } };
    case "status/llmModel":
      return { ...state, status: { ...state.status, llmModel: action.model } };

    case "gateway/files":
      return {
        ...state,
        gateway: {
          ...state.gateway,
          config: action.config,
          schema: action.schema ?? state.gateway.schema,
        },
      };
    case "gateway/config":
      return { ...state, gateway: { ...state.gateway, config: action.value } };
    case "gateway/schema":
      return { ...state, gateway: { ...state.gateway, schema: action.value } };

    case "logs/loaded":
      return {
        ...state,
        logs: { service: action.service, content: action.content },
        status: { ...state.status, action: `Loaded ${action.service} logs` },
      };
    case "logs/clear":
      return { ...state, logs: { service: "", content: "" } };
  }
}
