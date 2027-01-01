import {
  useCallback,
  useEffect,
  useMemo,
  useReducer,
  useRef,
  useState,
} from "react";
import type { FormEvent } from "react";
import {
  decideProposal,
  getHealth,
  listProposals,
  loadLlm,
  signIn,
  streamChat,
} from "./api";
import {
  clearStoredToken,
  readStoredToken,
  saveStoredToken,
  USER_KEY,
} from "../../shared/auth";
import {
  fetchCapabilities,
  type PlatformCapabilities,
} from "../../shared/capabilities";
import { createInitialPromptState, promptReducer } from "./state";
import type { ChatEvent, Proposal } from "./types";

const theme_key = "theme";
const THEMES = [
  { id: "light", name: "Light" },
  { id: "dark", name: "Dark" },
  { id: "jet-black", name: "Slate" },
  { id: "ayu-dark", name: "Ayu Dark" },
  { id: "nord", name: "Nord" },
  { id: "dracula", name: "Dracula" },
  { id: "catppuccin", name: "Catppuccin" },
  { id: "gruvbox", name: "Gruvbox" },
  { id: "tokyo-night", name: "Tokyo Night" },
  { id: "retro", name: "Retro" },
] as const;

type ThemeId = (typeof THEMES)[number]["id"];
const THEME_IDS: string[] = THEMES.map((t_t) => t_t.id);

function readTheme(): ThemeId {
  const saved = localStorage.getItem(theme_key);
  return saved && THEME_IDS.includes(saved) ? (saved as ThemeId) : "light";
}

function applyTheme(t_theme: ThemeId) {
  const root = document.documentElement;
  for (const id of THEME_IDS) root.classList.remove(id);
  root.classList.add(t_theme);
  root.dataset.theme = t_theme;
  root.style.colorScheme = t_theme === "light" ? "light" : "dark";
  localStorage.setItem(theme_key, t_theme);
}

applyTheme(readTheme());

function useClock() {
  const [now, setNow] = useState(() => new Date());
  useEffect(() => {
    const id = window.setInterval(() => setNow(new Date()), 1000);
    return () => window.clearInterval(id);
  }, []);
  const time_str = now.toLocaleTimeString([], {
    hour12: false,
    hour: "2-digit",
    minute: "2-digit",
    second: "2-digit",
  });
  const date_str = now
    .toLocaleDateString([], {
      weekday: "long",
      day: "2-digit",
      month: "short",
      year: "numeric",
    })
    .toUpperCase();
  return { timeStr: time_str, dateStr: date_str };
}

function ThemeSelect({
  theme: t_theme,
  onChange: t_on_change,
}: {
  theme: ThemeId;
  onChange: (next: ThemeId) => void;
}) {
  return (
    <select
      aria-label="Theme"
      className="sgrn-theme-select"
      value={t_theme}
      onChange={(t_e) => t_on_change(t_e.target.value as ThemeId)}
    >
      {THEMES.map((t_item) => (
        <option key={t_item.id} value={t_item.id}>
          {t_item.name}
        </option>
      ))}
    </select>
  );
}

function formatTime(t_timestamp: number): string {
  return new Intl.DateTimeFormat(undefined, {
    dateStyle: "medium",
    timeStyle: "short",
  }).format(t_timestamp * 1000);
}

function readUserLabel(): string {
  try {
    const user = JSON.parse(
      sessionStorage.getItem(USER_KEY) ??
        localStorage.getItem(USER_KEY) ??
        "null",
    );
    return user?.first_name || user?.email || "Operator";
  } catch {
    return "Operator";
  }
}

function useCapabilities(
  t_token: string,
  t_interval_ms = 15_000,
): PlatformCapabilities | null {
  const [capabilities, setCapabilities] = useState<PlatformCapabilities | null>(
    null,
  );
  useEffect(() => {
    if (!t_token) {
      setCapabilities(null);
      return;
    }
    const controller = new AbortController();
    let active = true;
    const load = async () => {
      const next = await fetchCapabilities(t_token, controller.signal);
      if (active && next) setCapabilities(next);
    };
    void load();
    const id = window.setInterval(() => {
      // Skip polling while the tab is in the background.
      if (!document.hidden) void load();
    }, t_interval_ms);
    return () => {
      active = false;
      controller.abort();
      window.clearInterval(id);
    };
  }, [t_token, t_interval_ms]);
  return capabilities;
}

function App() {
  const [state, dispatch] = useReducer(promptReducer<ThemeId>, undefined, () =>
    createInitialPromptState<ThemeId>(
      readTheme(),
      readStoredToken(),
      readUserLabel(),
    ),
  );
  const { theme, auth, runtime, chat, proposals } = state;
  const {
    token,
    userLabel: user_label,
    email,
    password,
    busy: login_busy,
    error: login_error,
  } = auth;
  const {
    health,
    healthError: health_error,
    llmBusy: llm_busy,
    llmMessage: llm_message,
  } = runtime;
  const { messages, events, input, busy, error } = chat;
  const abort_ref = useRef<AbortController | null>(null);
  const transcript_end_ref = useRef<HTMLDivElement>(null);
  const capabilities = useCapabilities(token);
  const prompting_disabled = capabilities?.prompting.enabled === false;
  const prompt_unavailable = prompting_disabled || Boolean(health_error);

  function handleThemeChange(t_next: ThemeId) {
    dispatch({ type: "theme/set", theme: t_next });
    applyTheme(t_next);
  }

  const refresh = useCallback(async () => {
    try {
      const next_health = await getHealth();
      const next_proposals = token
        ? (await listProposals(token)).proposals
        : undefined;
      dispatch({
        type: "runtime/health",
        health: next_health,
        proposals: next_proposals,
      });
    } catch (cause) {
      dispatch({
        type: "runtime/healthError",
        error:
          cause instanceof Error ? cause.message : "Prompt service unavailable",
      });
    }
  }, [token]);

  useEffect(() => {
    void refresh();
    const timer = window.setInterval(() => {
      // Skip polling while the tab is in the background.
      if (!document.hidden) void refresh();
    }, 30_000);
    return () => window.clearInterval(timer);
  }, [refresh]);

  useEffect(() => {
    transcript_end_ref.current?.scrollIntoView({
      behavior: "smooth",
      block: "end",
    });
  }, [messages, events]);

  const current_trace = useMemo(
    () =>
      events.filter(
        (t_event): t_event is Exclude<ChatEvent, { type: "done" }> =>
          t_event.type !== "done",
      ),
    [events],
  );

  async function handleLogin(t_event: FormEvent) {
    t_event.preventDefault();
    dispatch({ type: "auth/start" });
    try {
      const result = await signIn(email.trim(), password);
      saveStoredToken(result.token, result.user);
      dispatch({
        type: "auth/success",
        token: result.token,
        userLabel: result.user
          ? result.user.first_name || result.user.email || "Operator"
          : undefined,
      });
    } catch (cause) {
      dispatch({
        type: "auth/failure",
        error: cause instanceof Error ? cause.message : "Unable to sign in",
      });
    }
  }

  function signOut() {
    clearStoredToken();
    dispatch({ type: "auth/signOut" });
  }

  async function sendMessage(t_event: FormEvent) {
    t_event.preventDefault();
    const content = input.trim();
    if (!content || !token || busy) return;
    const history = [...messages, { role: "user" as const, content }];
    dispatch({ type: "chat/start", history });
    abort_ref.current = new AbortController();
    let answer = "";
    try {
      await streamChat(
        token,
        history,
        (t_next) => {
          dispatch({ type: "chat/event", event: t_next });
          if (t_next.type === "message") answer += t_next.content;
        },
        abort_ref.current.signal,
      );
      if (answer) {
        dispatch({ type: "chat/assistantMessage", content: answer });
      }
    } catch (cause) {
      if (!(cause instanceof DOMException && cause.name === "AbortError")) {
        dispatch({
          type: "chat/error",
          error: cause instanceof Error ? cause.message : "Chat request failed",
        });
      }
    } finally {
      dispatch({ type: "chat/finish" });
      abort_ref.current = null;
    }
  }

  function stopMessage() {
    abort_ref.current?.abort();
  }

  async function handleLoadLlm() {
    dispatch({ type: "runtime/llmStart" });
    try {
      const result = await loadLlm(token);
      dispatch({ type: "runtime/llmDone", message: `Loaded ${result.model}` });
    } catch (cause) {
      dispatch({
        type: "runtime/llmDone",
        message: cause instanceof Error ? cause.message : "Model load failed",
      });
    }
  }

  async function decide(t_id: string, t_decision: "approve" | "reject") {
    dispatch({ type: "proposals/busy", id: t_id });
    dispatch({ type: "chat/error", error: null });
    try {
      await decideProposal(token, t_id, t_decision);
      dispatch({ type: "proposals/remove", id: t_id });
    } catch (cause) {
      dispatch({
        type: "chat/error",
        error:
          cause instanceof Error ? cause.message : "Proposal decision failed",
      });
    } finally {
      dispatch({ type: "proposals/busy", id: null });
    }
  }

  if (!token)
    return (
      <LoginScreen
        theme={theme}
        onThemeChange={handleThemeChange}
        email={email}
        password={password}
        busy={login_busy}
        error={login_error}
        onEmail={(t_value) =>
          dispatch({ type: "auth/field", field: "email", value: t_value })
        }
        onPassword={(t_value) =>
          dispatch({ type: "auth/field", field: "password", value: t_value })
        }
        onSubmit={handleLogin}
      />
    );

  return (
    <>
      <header className="sgrn-topbar">
        <nav className="sgrn-topbar-nav" aria-label="SGRN services">
          <span className="sgrn-topbar-brand">
            <span className="sgrn-topbar-brand-mark">S</span>
            SGRN
          </span>
          <a className="sgrn-topbar-link" href="/sgrn/">
            Platform
          </a>
          <a
            className="sgrn-topbar-link active"
            href="/sgrn/prompt/"
            aria-current="page"
          >
            Prompt
          </a>
          <a className="sgrn-topbar-link" href="/sgrn/datastore/drive">
            Datastore
          </a>
          <a className="sgrn-topbar-link" href="/sgrn/gateway/">
            Gateway
          </a>
        </nav>
        <div className="sgrn-topbar-actions">
          <ThemeSelect theme={theme} onChange={handleThemeChange} />
          <div className="sgrn-topbar-sep" aria-hidden="true" />
          <div className="sgrn-topbar-user">
            <span className="sgrn-topbar-user-name">{user_label}</span>
            <span className="sgrn-topbar-user-role">Operator</span>
          </div>
          <button type="button" className="sgrn-btn" onClick={signOut}>
            Sign out
          </button>
        </div>
      </header>

      <main className="sgrn-page">
        <section className="sgrn-page-header">
          <div>
            <h1 className="sgrn-page-title">Plant assistant</h1>
            <p className="sgrn-page-subtitle">
              Search indexed maintenance records and ask about live plant state.
            </p>
          </div>
          <div className="runtime-bar">
            {llm_message && <span className="muted">{llm_message}</span>}
            <button
              type="button"
              className="sgrn-btn"
              onClick={handleLoadLlm}
              disabled={llm_busy || !token || prompt_unavailable}
            >
              {llm_busy ? "Loading model…" : "Load model"}
            </button>
          </div>
        </section>

        <section className="prompt-status-strip" aria-label="Service health">
          <div className="health-strip">
            <HealthPill label="Prompt" active={!health_error} />
            <HealthPill
              label="Knowledge"
              active={health?.knowledge_base === true}
            />
            <HealthPill label="Gateway" active={health?.gateway === true} />
            <HealthPill label="Datastore" active={health?.datastore === true} />
          </div>
          <div className="runtime-note">
            {health_error ? (
              <span className="status-bad">{health_error}</span>
            ) : health ? (
              `Execution ${health.execution_enabled ? "enabled" : "read-only"}`
            ) : (
              "Checking service…"
            )}
          </div>
        </section>

        {prompting_disabled && (
          <div
            className="sgrn-panel"
            role="status"
            style={{ padding: "12px 16px", marginBottom: 16 }}
          >
            <strong>Prompt service is turned off.</strong> Start it from{" "}
            <a href="/sgrn/">Platform</a> (or switch to the <em>assistant</em> /{" "}
            <em>full</em> profile) to send messages and load models.
          </div>
        )}

        <div className="workspace">
          <section
            className="sgrn-panel"
            aria-label="Plant assistant conversation"
          >
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Conversation</h2>
              {busy && (
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={stopMessage}
                >
                  Stop
                </button>
              )}
            </div>
            <div className="transcript" aria-live="polite">
              {messages.length === 0 && (
                <div className="empty-state">
                  <h3>Start with a plant question</h3>
                  <p>
                    Try “What is the current plant state?” or “Find previous
                    maintenance reports for pump 204.”
                  </p>
                </div>
              )}
              {messages.map((t_message, t_index) => (
                <article
                  className={`message message-${t_message.role}`}
                  key={`${t_message.role}-${t_index}`}
                >
                  <div className="message-header">
                    <span>
                      {t_message.role === "user"
                        ? "Operator"
                        : "SGRN Assistant"}
                    </span>
                    <span>{t_message.role === "user" ? "YOU" : "AI"}</span>
                  </div>
                  <p>{t_message.content}</p>
                </article>
              ))}
              {busy && (
                <div className="typing" role="status">
                  <span /> <span /> <span /> Consulting connected systems…
                </div>
              )}
              <div ref={transcript_end_ref} />
            </div>
            <form className="composer" onSubmit={sendMessage}>
              <label className="visually-hidden" htmlFor="question">
                Ask the plant assistant
              </label>
              <textarea
                id="question"
                className="sgrn-input"
                value={input}
                onChange={(t_event) =>
                  dispatch({ type: "chat/input", value: t_event.target.value })
                }
                onKeyDown={(t_event) => {
                  if (
                    t_event.key === "Enter" &&
                    !t_event.shiftKey &&
                    !t_event.nativeEvent.isComposing
                  ) {
                    t_event.preventDefault();
                    if (token && input.trim() && !busy && !prompt_unavailable) {
                      t_event.currentTarget.form?.requestSubmit();
                    }
                  }
                }}
                placeholder={
                  prompting_disabled
                    ? "Prompt service is currently turned off…"
                    : health_error
                      ? "Prompt service is unavailable…"
                      : token
                        ? "Ask a question about the plant…"
                        : "Connect a token to begin…"
                }
                disabled={!token || busy || prompt_unavailable}
                rows={3}
              />
              <div className="composer-footer">
                <span>Enter to send · Shift+Enter for new line</span>
                <button
                  className="sgrn-btn sgrn-btn-primary"
                  type="submit"
                  disabled={
                    !token || !input.trim() || busy || prompt_unavailable
                  }
                >
                  Send question
                </button>
              </div>
            </form>
          </section>

          <aside className="side-column">
            <section className="sgrn-panel">
              <div className="sgrn-panel-header">
                <h2 className="sgrn-panel-title">Connected Evidence</h2>
                <span className="count-badge">{current_trace.length}</span>
              </div>
              {current_trace.length === 0 ? (
                <p className="side-empty">
                  Tool calls and retrieval evidence will appear here.
                </p>
              ) : (
                <div className="trace-list">
                  {current_trace.map((t_event, t_index) => (
                    <TraceItem
                      event={t_event}
                      key={`${t_event.type}-${t_index}`}
                    />
                  ))}
                </div>
              )}
            </section>
            <section className="sgrn-panel">
              <div className="sgrn-panel-header">
                <h2 className="sgrn-panel-title">Pending Proposals</h2>
                <span className="count-badge">{proposals.items.length}</span>
              </div>
              {proposals.items.length === 0 ? (
                <p className="side-empty">No pending plant actions.</p>
              ) : (
                <div className="proposal-list">
                  {proposals.items.map((t_proposal) => (
                    <ProposalCard
                      key={t_proposal.id}
                      proposal={t_proposal}
                      busy={proposals.busyId === t_proposal.id}
                      onDecide={decide}
                    />
                  ))}
                </div>
              )}
            </section>
          </aside>
        </div>
        {error && (
          <div className="error-banner" role="alert">
            {error}
            <button
              onClick={() => dispatch({ type: "chat/error", error: null })}
              aria-label="Dismiss error"
            >
              ×
            </button>
          </div>
        )}
      </main>
    </>
  );
}

function LoginScreen({
  theme: t_theme,
  onThemeChange: t_on_theme_change,
  email: t_email,
  password: t_password,
  busy: t_busy,
  error: t_error,
  onEmail: t_on_email,
  onPassword: t_on_password,
  onSubmit: t_on_submit,
}: {
  theme: ThemeId;
  onThemeChange: (next: ThemeId) => void;
  email: string;
  password: string;
  busy: boolean;
  error: string | null;
  onEmail: (value: string) => void;
  onPassword: (value: string) => void;
  onSubmit: (event: FormEvent) => void;
}) {
  const { timeStr: time_str, dateStr: date_str } = useClock();

  return (
    <div className="sgrn-signin-root">
      <div className="sgrn-signin-window">
        <div className="sgrn-signin-titlebar">
          <span className="sgrn-signin-titlebar-label">
            <span className="sgrn-topbar-brand-mark">S</span>
            SGRN — Operator Sign In
          </span>
          <ThemeSelect theme={t_theme} onChange={t_on_theme_change} />
        </div>
        <div className="sgrn-signin-body">
          <h1 className="sgrn-signin-brand-title">Sign in</h1>
          <p className="sgrn-signin-brand-desc">
            Access Prompt, Datastore, and Platform with one account.
          </p>
          <form className="sgrn-signin-form" onSubmit={t_on_submit}>
            <div className="sgrn-signin-field">
              <label className="sgrn-signin-label" htmlFor="login-email">
                Email address
              </label>
              <input
                id="login-email"
                className="sgrn-input"
                type="email"
                placeholder="operator@domain.com"
                value={t_email}
                onChange={(t_event) => t_on_email(t_event.target.value)}
                autoComplete="username"
                disabled={t_busy}
                required
              />
            </div>
            <div className="sgrn-signin-field">
              <label className="sgrn-signin-label" htmlFor="login-password">
                Password
              </label>
              <input
                id="login-password"
                className="sgrn-input"
                type="password"
                placeholder="••••••••••••"
                value={t_password}
                onChange={(t_event) => t_on_password(t_event.target.value)}
                autoComplete="current-password"
                disabled={t_busy}
                required
              />
            </div>
            {t_error && (
              <p className="sgrn-signin-error" role="alert">
                {t_error}
              </p>
            )}
            <button
              className="sgrn-btn sgrn-btn-primary sgrn-signin-submit"
              type="submit"
              disabled={t_busy}
            >
              {t_busy ? "Signing in…" : "Sign in"}
            </button>
          </form>
          <small className="sgrn-signin-note">
            Authentication is provided by the SGRN datastore. Your session is
            shared with the other dashboards.
          </small>
        </div>
        <div className="sgrn-signin-statusbar">
          <span className="sgrn-signin-online">
            <span className="sgrn-signin-clock-dot" aria-hidden="true" />
            SYSTEM ONLINE
          </span>
          <span>
            {time_str} · {date_str}
          </span>
        </div>
      </div>
    </div>
  );
}

function HealthPill({
  label: t_label,
  active: t_active,
}: {
  label: string;
  active: boolean;
}) {
  return (
    <span className={`sgrn-badge ${t_active ? "sgrn-badge-ok" : ""}`}>
      {t_label}
    </span>
  );
}

function TraceItem({
  event: t_event,
}: {
  event: Exclude<ChatEvent, { type: "done" }>;
}) {
  if (t_event.type === "tool_call")
    return (
      <div className="trace-item">
        <span className="trace-kind">CALL</span>
        <strong>{t_event.name}</strong>
        <code>{JSON.stringify(t_event.args)}</code>
      </div>
    );
  if (t_event.type === "tool_result")
    return (
      <div className="trace-item">
        <span className="trace-kind trace-result">RESULT</span>
        <strong>{t_event.name}</strong>
        <p>{t_event.content}</p>
      </div>
    );
  if (t_event.type === "error")
    return (
      <div className="trace-item trace-error">
        <span className="trace-kind">ERROR</span>
        <p>{t_event.message}</p>
      </div>
    );
  return null;
}

function ProposalCard({
  proposal: t_proposal,
  busy: t_busy,
  onDecide: t_on_decide,
}: {
  proposal: Proposal;
  busy: boolean;
  onDecide: (id: string, decision: "approve" | "reject") => void;
}) {
  return (
    <article className="proposal-card">
      <div className="proposal-top">
        <span className="proposal-status">PENDING</span>
        <time dateTime={new Date(t_proposal.created_at * 1000).toISOString()}>
          {formatTime(t_proposal.created_at)}
        </time>
      </div>
      <h3>{t_proposal.tag}</h3>
      <dl>
        <div>
          <dt>Observed</dt>
          <dd>{String(t_proposal.observed)}</dd>
        </div>
        <div>
          <dt>Proposed</dt>
          <dd>{String(t_proposal.value)}</dd>
        </div>
      </dl>
      <p>{t_proposal.reason}</p>
      <small>By {t_proposal.created_by}</small>
      <div className="proposal-actions">
        <button
          className="sgrn-btn sgrn-btn-danger"
          disabled={t_busy}
          onClick={() => t_on_decide(t_proposal.id, "reject")}
        >
          Reject
        </button>
        <button
          className="sgrn-btn sgrn-btn-primary"
          disabled={t_busy}
          onClick={() => t_on_decide(t_proposal.id, "approve")}
        >
          Approve
        </button>
      </div>
    </article>
  );
}

export default App;
