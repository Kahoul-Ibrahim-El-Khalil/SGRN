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
  theme: TTheme,
  token: string,
  userLabel: string,
): PromptState<TTheme> {
  return {
    theme,
    auth: {
      token,
      userLabel,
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
  state: PromptState<TTheme>,
  action: PromptAction<TTheme>,
): PromptState<TTheme> {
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
        auth: { ...state.auth, busy: true, error: null },
      };
    case "auth/success":
      return {
        ...state,
        auth: {
          ...state.auth,
          token: action.token,
          userLabel: action.userLabel ?? state.auth.userLabel,
          password: "",
          busy: false,
          error: null,
        },
      };
    case "auth/failure":
      return {
        ...state,
        auth: { ...state.auth, busy: false, error: action.error },
      };
    case "auth/signOut":
      return {
        ...state,
        auth: { ...state.auth, token: "", error: null },
      };

    case "runtime/health":
      return {
        ...state,
        runtime: { ...state.runtime, health: action.health, healthError: null },
        proposals: action.proposals
          ? { ...state.proposals, items: action.proposals }
          : state.proposals,
      };
    case "runtime/healthError":
      return {
        ...state,
        runtime: { ...state.runtime, healthError: action.error },
      };
    case "runtime/llmStart":
      return {
        ...state,
        runtime: { ...state.runtime, llmBusy: true, llmMessage: null },
      };
    case "runtime/llmDone":
      return {
        ...state,
        runtime: {
          ...state.runtime,
          llmBusy: false,
          llmMessage: action.message,
        },
      };

    case "chat/input":
      return { ...state, chat: { ...state.chat, input: action.value } };
    case "chat/start":
      return {
        ...state,
        chat: {
          ...state.chat,
          messages: action.history,
          input: "",
          events: [],
          error: null,
          busy: true,
        },
      };
    case "chat/event":
      return {
        ...state,
        chat: {
          ...state.chat,
          events: [...state.chat.events, action.event],
          error:
            action.event.type === "error"
              ? action.event.message
              : state.chat.error,
        },
      };
    case "chat/assistantMessage":
      return {
        ...state,
        chat: {
          ...state.chat,
          messages: [
            ...state.chat.messages,
            { role: "assistant", content: action.content },
          ],
        },
      };
    case "chat/error":
      return { ...state, chat: { ...state.chat, error: action.error } };
    case "chat/finish":
      return { ...state, chat: { ...state.chat, busy: false } };

    case "proposals/busy":
      return { ...state, proposals: { ...state.proposals, busyId: action.id } };
    case "proposals/remove":
      return {
        ...state,
        proposals: {
          ...state.proposals,
          items: state.proposals.items.filter((p) => p.id !== action.id),
        },
      };
  }
}
