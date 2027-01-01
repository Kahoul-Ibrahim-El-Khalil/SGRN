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
  t_theme: TTheme,
  t_token: string,
): PlatformState<TTheme> {
  return {
    theme: t_theme,
    auth: { token: t_token, email: "", password: "", busy: false, error: "" },
    status: { health: null, capabilities: null, action: "", llmModel: "" },
    gateway: { admin: null, config: "", schema: "" },
    logs: { service: "", content: "" },
  };
}

export function platformReducer<TTheme extends string>(
  t_state: PlatformState<TTheme>,
  t_action: PlatformAction<TTheme>,
): PlatformState<TTheme> {
  switch (t_action.type) {
    case "theme/set":
      return { ...t_state, theme: t_action.theme };

    case "auth/field":
      return {
        ...t_state,
        auth: { ...t_state.auth, [t_action.field]: t_action.value },
      };
    case "auth/start":
      return {
        ...t_state,
        auth: { ...t_state.auth, busy: true, error: "" },
      };
    case "auth/signIn":
      return {
        ...t_state,
        auth: {
          ...t_state.auth,
          token: t_action.token,
          password: "",
          busy: false,
          error: "",
        },
      };
    case "auth/signOut":
      return {
        ...t_state,
        auth: { ...t_state.auth, token: "", busy: false, error: "" },
      };
    case "auth/error":
      return {
        ...t_state,
        auth: { ...t_state.auth, busy: false, error: t_action.error },
      };

    case "status/loaded":
      return {
        ...t_state,
        auth: { ...t_state.auth, error: "" },
        status: {
          ...t_state.status,
          health: t_action.health,
          capabilities: t_action.capabilities ?? t_state.status.capabilities,
          llmModel: t_state.status.llmModel || t_action.health.llm?.model || "",
        },
        gateway: t_action.gateway
          ? { ...t_state.gateway, admin: t_action.gateway }
          : t_state.gateway,
      };
    case "status/action":
      return {
        ...t_state,
        status: { ...t_state.status, action: t_action.message },
      };
    case "status/llmModel":
      return {
        ...t_state,
        status: { ...t_state.status, llmModel: t_action.model },
      };

    case "gateway/files":
      return {
        ...t_state,
        gateway: {
          ...t_state.gateway,
          config: t_action.config,
          schema: t_action.schema ?? t_state.gateway.schema,
        },
      };
    case "gateway/config":
      return {
        ...t_state,
        gateway: { ...t_state.gateway, config: t_action.value },
      };
    case "gateway/schema":
      return {
        ...t_state,
        gateway: { ...t_state.gateway, schema: t_action.value },
      };

    case "logs/loaded":
      return {
        ...t_state,
        logs: { service: t_action.service, content: t_action.content },
        status: {
          ...t_state.status,
          action: `Loaded ${t_action.service} logs`,
        },
      };
    case "logs/clear":
      return { ...t_state, logs: { service: "", content: "" } };
  }
}
