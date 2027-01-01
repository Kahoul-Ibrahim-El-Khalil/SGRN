import type { ChatEvent, ChatMessage, Health, Proposal } from "./types";

export interface AuthState {
  token: string;
  userLabel: string;
  email: string;
  password: string;
  busy: boolean;
  error: string | null;
}

export interface RuntimeState {
  health: Health | null;
  healthError: string | null;
  llmBusy: boolean;
  llmMessage: string | null;
}

export interface ChatState {
  messages: ChatMessage[];
  events: ChatEvent[];
  input: string;
  busy: boolean;
  error: string | null;
}

export interface ProposalState {
  items: Proposal[];
  busyId: string | null;
}

export interface PromptState<TTheme extends string = string> {
  theme: TTheme;
  auth: AuthState;
  runtime: RuntimeState;
  chat: ChatState;
  proposals: ProposalState;
}

export type PromptAction<TTheme extends string = string> =
  | { type: "theme/set"; theme: TTheme }
  | { type: "auth/field"; field: "email" | "password"; value: string }
  | { type: "auth/start" }
  | { type: "auth/success"; token: string; userLabel?: string }
  | { type: "auth/failure"; error: string }
  | { type: "auth/signOut" }
  | { type: "runtime/health"; health: Health; proposals?: Proposal[] }
  | { type: "runtime/healthError"; error: string }
  | { type: "runtime/llmStart" }
  | { type: "runtime/llmDone"; message: string }
  | { type: "chat/input"; value: string }
  | { type: "chat/start"; history: ChatMessage[] }
  | { type: "chat/event"; event: ChatEvent }
  | { type: "chat/assistantMessage"; content: string }
  | { type: "chat/error"; error: string | null }
  | { type: "chat/finish" }
  | { type: "proposals/busy"; id: string | null }
  | { type: "proposals/remove"; id: string };

export function createInitialPromptState<TTheme extends string>(
  t_theme: TTheme,
  t_token: string,
  t_user_label: string,
): PromptState<TTheme> {
  return {
    theme: t_theme,
    auth: {
      token: t_token,
      userLabel: t_user_label,
      email: "",
      password: "",
      busy: false,
      error: null,
    },
    runtime: {
      health: null,
      healthError: null,
      llmBusy: false,
      llmMessage: null,
    },
    chat: {
      messages: [],
      events: [],
      input: "",
      busy: false,
      error: null,
    },
    proposals: {
      items: [],
      busyId: null,
    },
  };
}

export function promptReducer<TTheme extends string>(
  t_state: PromptState<TTheme>,
  t_action: PromptAction<TTheme>,
): PromptState<TTheme> {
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
        auth: { ...t_state.auth, busy: true, error: null },
      };
    case "auth/success":
      return {
        ...t_state,
        auth: {
          ...t_state.auth,
          token: t_action.token,
          userLabel: t_action.userLabel ?? t_state.auth.userLabel,
          password: "",
          busy: false,
          error: null,
        },
      };
    case "auth/failure":
      return {
        ...t_state,
        auth: { ...t_state.auth, busy: false, error: t_action.error },
      };
    case "auth/signOut":
      return {
        ...t_state,
        auth: { ...t_state.auth, token: "", error: null },
      };

    case "runtime/health":
      return {
        ...t_state,
        runtime: {
          ...t_state.runtime,
          health: t_action.health,
          healthError: null,
        },
        proposals: t_action.proposals
          ? { ...t_state.proposals, items: t_action.proposals }
          : t_state.proposals,
      };
    case "runtime/healthError":
      return {
        ...t_state,
        runtime: { ...t_state.runtime, healthError: t_action.error },
      };
    case "runtime/llmStart":
      return {
        ...t_state,
        runtime: { ...t_state.runtime, llmBusy: true, llmMessage: null },
      };
    case "runtime/llmDone":
      return {
        ...t_state,
        runtime: {
          ...t_state.runtime,
          llmBusy: false,
          llmMessage: t_action.message,
        },
      };

    case "chat/input":
      return { ...t_state, chat: { ...t_state.chat, input: t_action.value } };
    case "chat/start":
      return {
        ...t_state,
        chat: {
          ...t_state.chat,
          messages: t_action.history,
          input: "",
          events: [],
          error: null,
          busy: true,
        },
      };
    case "chat/event":
      return {
        ...t_state,
        chat: {
          ...t_state.chat,
          events: [...t_state.chat.events, t_action.event],
          error:
            t_action.event.type === "error"
              ? t_action.event.message
              : t_state.chat.error,
        },
      };
    case "chat/assistantMessage":
      return {
        ...t_state,
        chat: {
          ...t_state.chat,
          messages: [
            ...t_state.chat.messages,
            { role: "assistant", content: t_action.content },
          ],
        },
      };
    case "chat/error":
      return { ...t_state, chat: { ...t_state.chat, error: t_action.error } };
    case "chat/finish":
      return { ...t_state, chat: { ...t_state.chat, busy: false } };

    case "proposals/busy":
      return {
        ...t_state,
        proposals: { ...t_state.proposals, busyId: t_action.id },
      };
    case "proposals/remove":
      return {
        ...t_state,
        proposals: {
          ...t_state.proposals,
          items: t_state.proposals.items.filter(
            (t_p) => t_p.id !== t_action.id,
          ),
        },
      };
  }
}
