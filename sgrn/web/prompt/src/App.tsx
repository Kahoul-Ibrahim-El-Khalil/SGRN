import { useCallback, useEffect, useMemo, useRef, useState } from "react";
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
import type { ChatEvent, ChatMessage, Health, Proposal } from "./types";

const themeKey = "theme";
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
const THEME_IDS: string[] = THEMES.map((t) => t.id);

function readTheme(): ThemeId {
  const saved = localStorage.getItem(themeKey);
  return saved && THEME_IDS.includes(saved) ? (saved as ThemeId) : "light";
}

function applyTheme(theme: ThemeId) {
  const root = document.documentElement;
  for (const id of THEME_IDS) root.classList.remove(id);
  root.classList.add(theme);
  root.dataset.theme = theme;
  root.style.colorScheme = theme === "light" ? "light" : "dark";
  localStorage.setItem(themeKey, theme);
}

applyTheme(readTheme());

function useClock() {
  const [now, setNow] = useState(() => new Date());
  useEffect(() => {
    const id = window.setInterval(() => setNow(new Date()), 1000);
    return () => window.clearInterval(id);
  }, []);
  const timeStr = now.toLocaleTimeString([], {
    hour12: false,
    hour: "2-digit",
    minute: "2-digit",
    second: "2-digit",
  });
  const dateStr = now
    .toLocaleDateString([], {
      weekday: "long",
      day: "2-digit",
      month: "short",
      year: "numeric",
    })
    .toUpperCase();
  return { timeStr, dateStr };
}

function ThemeSelect({
  theme,
  onChange,
}: {
  theme: ThemeId;
  onChange: (next: ThemeId) => void;
}) {
  return (
    <select
      aria-label="Theme"
      className="sgrn-theme-select"
      value={theme}
      onChange={(e) => onChange(e.target.value as ThemeId)}
    >
      {THEMES.map((item) => (
        <option key={item.id} value={item.id}>
          {item.name}
        </option>
      ))}
    </select>
  );
}

function formatTime(timestamp: number): string {
  return new Intl.DateTimeFormat(undefined, {
    dateStyle: "medium",
    timeStyle: "short",
  }).format(timestamp * 1000);
}

function App() {
  const [theme, setTheme] = useState<ThemeId>(readTheme);
  const [token, setToken] = useState(readStoredToken);
  const [userLabel, setUserLabel] = useState(() => {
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
  });
  const [email, setEmail] = useState("");
  const [password, setPassword] = useState("");
  const [loginBusy, setLoginBusy] = useState(false);
  const [loginError, setLoginError] = useState<string | null>(null);
  const [health, setHealth] = useState<Health | null>(null);
  const [healthError, setHealthError] = useState<string | null>(null);
  const [messages, setMessages] = useState<ChatMessage[]>([]);
  const [input, setInput] = useState("");
  const [events, setEvents] = useState<ChatEvent[]>([]);
  const [proposals, setProposals] = useState<Proposal[]>([]);
  const [busy, setBusy] = useState(false);
  const [proposalBusy, setProposalBusy] = useState<string | null>(null);
  const [llmBusy, setLlmBusy] = useState(false);
  const [llmMessage, setLlmMessage] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const abortRef = useRef<AbortController | null>(null);
  const transcriptEndRef = useRef<HTMLDivElement>(null);

  function handleThemeChange(next: ThemeId) {
    setTheme(next);
    applyTheme(next);
  }

  const refresh = useCallback(async () => {
    try {
      const nextHealth = await getHealth();
      setHealth(nextHealth);
      setHealthError(null);
      if (token) setProposals((await listProposals(token)).proposals);
    } catch (cause) {
      setHealthError(
        cause instanceof Error ? cause.message : "Prompt service unavailable",
      );
    }
  }, [token]);

  useEffect(() => {
    void refresh();
    const timer = window.setInterval(() => void refresh(), 30_000);
    return () => window.clearInterval(timer);
  }, [refresh]);

  useEffect(() => {
    transcriptEndRef.current?.scrollIntoView({
      behavior: "smooth",
      block: "end",
    });
  }, [messages, events]);

  const currentTrace = useMemo(
    () =>
      events.filter(
        (event): event is Exclude<ChatEvent, { type: "done" }> =>
          event.type !== "done",
      ),
    [events],
  );

  async function handleLogin(event: FormEvent) {
    event.preventDefault();
    setLoginBusy(true);
    setLoginError(null);
    try {
      const result = await signIn(email.trim(), password);
      setToken(result.token);
      saveStoredToken(result.token, result.user);
      if (result.user) {
        setUserLabel(result.user.first_name || result.user.email || "Operator");
      }
      setPassword("");
    } catch (cause) {
      setLoginError(
        cause instanceof Error ? cause.message : "Unable to sign in",
      );
    } finally {
      setLoginBusy(false);
    }
  }

  function signOut() {
    clearStoredToken();
    setToken("");
  }

  async function sendMessage(event: FormEvent) {
    event.preventDefault();
    const content = input.trim();
    if (!content || !token || busy) return;
    const history = [...messages, { role: "user" as const, content }];
    setMessages(history);
    setInput("");
    setEvents([]);
    setError(null);
    setBusy(true);
    abortRef.current = new AbortController();
    let answer = "";
    try {
      await streamChat(
        token,
        history,
        (next) => {
          setEvents((current) => [...current, next]);
          if (next.type === "message") answer += next.content;
          if (next.type === "error") setError(next.message);
        },
        abortRef.current.signal,
      );
      if (answer)
        setMessages((current) => [
          ...current,
          { role: "assistant", content: answer },
        ]);
    } catch (cause) {
      if (!(cause instanceof DOMException && cause.name === "AbortError")) {
        setError(
          cause instanceof Error ? cause.message : "Chat request failed",
        );
      }
    } finally {
      setBusy(false);
      abortRef.current = null;
    }
  }

  function stopMessage() {
    abortRef.current?.abort();
  }

  async function handleLoadLlm() {
    setLlmBusy(true);
    setLlmMessage(null);
    try {
      const result = await loadLlm(token);
      setLlmMessage(`Loaded ${result.model}`);
    } catch (cause) {
      setLlmMessage(
        cause instanceof Error ? cause.message : "Model load failed",
      );
    } finally {
      setLlmBusy(false);
    }
  }

  async function decide(id: string, decision: "approve" | "reject") {
    setProposalBusy(id);
    setError(null);
    try {
      await decideProposal(token, id, decision);
      setProposals((current) =>
        current.filter((proposal) => proposal.id !== id),
      );
    } catch (cause) {
      setError(
        cause instanceof Error ? cause.message : "Proposal decision failed",
      );
    } finally {
      setProposalBusy(null);
    }
  }

  if (!token)
    return (
      <LoginScreen
        theme={theme}
        onThemeChange={handleThemeChange}
        email={email}
        password={password}
        busy={loginBusy}
        error={loginError}
        onEmail={setEmail}
        onPassword={setPassword}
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
            <span className="sgrn-topbar-user-name">{userLabel}</span>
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
            {llmMessage && <span className="muted">{llmMessage}</span>}
            <button
              type="button"
              className="sgrn-btn"
              onClick={handleLoadLlm}
              disabled={llmBusy || !token}
            >
              {llmBusy ? "Loading model…" : "Load model"}
            </button>
          </div>
        </section>

        <section className="prompt-status-strip" aria-label="Service health">
          <div className="health-strip">
            <HealthPill label="Prompt" active={!healthError} />
            <HealthPill
              label="Knowledge"
              active={health?.knowledge_base === true}
            />
            <HealthPill label="Gateway" active={health?.gateway === true} />
            <HealthPill label="Datastore" active={health?.datastore === true} />
          </div>
          <div className="runtime-note">
            {healthError ? (
              <span className="status-bad">{healthError}</span>
            ) : health ? (
              `Execution ${health.execution_enabled ? "enabled" : "read-only"}`
            ) : (
              "Checking service…"
            )}
          </div>
        </section>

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
              {messages.map((message, index) => (
                <article
                  className={`message message-${message.role}`}
                  key={`${message.role}-${index}`}
                >
                  <div className="message-header">
                    <span>{message.role === "user" ? "Operator" : "SGRN Assistant"}</span>
                    <span>{message.role === "user" ? "YOU" : "AI"}</span>
                  </div>
                  <p>{message.content}</p>
                </article>
              ))}
              {busy && (
                <div className="typing" role="status">
                  <span /> <span /> <span /> Consulting connected systems…
                </div>
              )}
              <div ref={transcriptEndRef} />
            </div>
            <form className="composer" onSubmit={sendMessage}>
              <label className="visually-hidden" htmlFor="question">
                Ask the plant assistant
              </label>
              <textarea
                id="question"
                className="sgrn-input"
                value={input}
                onChange={(event) => setInput(event.target.value)}
                onKeyDown={(event) => {
                  if (
                    event.key === "Enter" &&
                    !event.shiftKey &&
                    !event.nativeEvent.isComposing
                  ) {
                    event.preventDefault();
                    if (token && input.trim() && !busy) {
                      event.currentTarget.form?.requestSubmit();
                    }
                  }
                }}
                placeholder={
                  token
                    ? "Ask a question about the plant…"
                    : "Connect a token to begin…"
                }
                disabled={!token || busy}
                rows={3}
              />
              <div className="composer-footer">
                <span>Enter to send · Shift+Enter for new line</span>
                <button
                  className="sgrn-btn sgrn-btn-primary"
                  type="submit"
                  disabled={!token || !input.trim() || busy}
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
                <span className="count-badge">{currentTrace.length}</span>
              </div>
              {currentTrace.length === 0 ? (
                <p className="side-empty">
                  Tool calls and retrieval evidence will appear here.
                </p>
              ) : (
                <div className="trace-list">
                  {currentTrace.map((event, index) => (
                    <TraceItem event={event} key={`${event.type}-${index}`} />
                  ))}
                </div>
              )}
            </section>
            <section className="sgrn-panel">
              <div className="sgrn-panel-header">
                <h2 className="sgrn-panel-title">Pending Proposals</h2>
                <span className="count-badge">{proposals.length}</span>
              </div>
              {proposals.length === 0 ? (
                <p className="side-empty">No pending plant actions.</p>
              ) : (
                <div className="proposal-list">
                  {proposals.map((proposal) => (
                    <ProposalCard
                      key={proposal.id}
                      proposal={proposal}
                      busy={proposalBusy === proposal.id}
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
            <button onClick={() => setError(null)} aria-label="Dismiss error">
              ×
            </button>
          </div>
        )}
      </main>
    </>
  );
}

function LoginScreen({
  theme,
  onThemeChange,
  email,
  password,
  busy,
  error,
  onEmail,
  onPassword,
  onSubmit,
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
  const { timeStr, dateStr } = useClock();

  return (
    <div className="sgrn-signin-root">
      <div className="sgrn-signin-window">
        <div className="sgrn-signin-titlebar">
          <span className="sgrn-signin-titlebar-label">
            <span className="sgrn-topbar-brand-mark">S</span>
            SGRN — Operator Sign In
          </span>
          <ThemeSelect theme={theme} onChange={onThemeChange} />
        </div>
        <div className="sgrn-signin-body">
          <h1 className="sgrn-signin-brand-title">Sign in</h1>
          <p className="sgrn-signin-brand-desc">
            Access Prompt, Datastore, and Platform with one account.
          </p>
          <form className="sgrn-signin-form" onSubmit={onSubmit}>
            <div className="sgrn-signin-field">
              <label className="sgrn-signin-label" htmlFor="login-email">
                Email address
              </label>
              <input
                id="login-email"
                className="sgrn-input"
                type="email"
                placeholder="operator@domain.com"
                value={email}
                onChange={(event) => onEmail(event.target.value)}
                autoComplete="username"
                disabled={busy}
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
                value={password}
                onChange={(event) => onPassword(event.target.value)}
                autoComplete="current-password"
                disabled={busy}
                required
              />
            </div>
            {error && (
              <p className="sgrn-signin-error" role="alert">
                {error}
              </p>
            )}
            <button
              className="sgrn-btn sgrn-btn-primary sgrn-signin-submit"
              type="submit"
              disabled={busy}
            >
              {busy ? "Signing in…" : "Sign in"}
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
            {timeStr} · {dateStr}
          </span>
        </div>
      </div>
    </div>
  );
}

function HealthPill({ label, active }: { label: string; active: boolean }) {
  return (
    <span className={`sgrn-badge ${active ? "sgrn-badge-ok" : ""}`}>
      {label}
    </span>
  );
}

function TraceItem({ event }: { event: Exclude<ChatEvent, { type: "done" }> }) {
  if (event.type === "tool_call")
    return (
      <div className="trace-item">
        <span className="trace-kind">CALL</span>
        <strong>{event.name}</strong>
        <code>{JSON.stringify(event.args)}</code>
      </div>
    );
  if (event.type === "tool_result")
    return (
      <div className="trace-item">
        <span className="trace-kind trace-result">RESULT</span>
        <strong>{event.name}</strong>
        <p>{event.content}</p>
      </div>
    );
  if (event.type === "error")
    return (
      <div className="trace-item trace-error">
        <span className="trace-kind">ERROR</span>
        <p>{event.message}</p>
      </div>
    );
  return null;
}

function ProposalCard({
  proposal,
  busy,
  onDecide,
}: {
  proposal: Proposal;
  busy: boolean;
  onDecide: (id: string, decision: "approve" | "reject") => void;
}) {
  return (
    <article className="proposal-card">
      <div className="proposal-top">
        <span className="proposal-status">PENDING</span>
        <time dateTime={new Date(proposal.created_at * 1000).toISOString()}>
          {formatTime(proposal.created_at)}
        </time>
      </div>
      <h3>{proposal.tag}</h3>
      <dl>
        <div>
          <dt>Observed</dt>
          <dd>{String(proposal.observed)}</dd>
        </div>
        <div>
          <dt>Proposed</dt>
          <dd>{String(proposal.value)}</dd>
        </div>
      </dl>
      <p>{proposal.reason}</p>
      <small>By {proposal.created_by}</small>
      <div className="proposal-actions">
        <button
          className="sgrn-btn sgrn-btn-danger"
          disabled={busy}
          onClick={() => onDecide(proposal.id, "reject")}
        >
          Reject
        </button>
        <button
          className="sgrn-btn sgrn-btn-primary"
          disabled={busy}
          onClick={() => onDecide(proposal.id, "approve")}
        >
          Approve
        </button>
      </div>
    </article>
  );
}

export default App;
