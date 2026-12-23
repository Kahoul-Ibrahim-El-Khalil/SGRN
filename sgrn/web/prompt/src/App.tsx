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
import type { ChatEvent, ChatMessage, Health, Proposal } from "./types";

const tokenKey = "SGRN-TOKEN";
const userKey = "user_info";

function formatTime(timestamp: number): string {
  return new Intl.DateTimeFormat(undefined, {
    dateStyle: "medium",
    timeStyle: "short",
  }).format(timestamp * 1000);
}

function App() {
  const [token, setToken] = useState(
    () =>
      sessionStorage.getItem(tokenKey) ?? localStorage.getItem(tokenKey) ?? "",
  );
  const [userLabel, setUserLabel] = useState(() => {
    try {
      const user = JSON.parse(
        sessionStorage.getItem(userKey) ??
          localStorage.getItem(userKey) ??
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
      sessionStorage.setItem(tokenKey, result.token);
      localStorage.setItem(tokenKey, result.token);
      document.cookie = `SGRN_SESSION=${encodeURIComponent(result.token)}; Path=/; Secure; SameSite=Strict`;
      if (result.user) {
        const serialized = JSON.stringify(result.user);
        sessionStorage.setItem(userKey, serialized);
        localStorage.setItem(userKey, serialized);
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
    sessionStorage.removeItem(tokenKey);
    localStorage.removeItem(tokenKey);
    sessionStorage.removeItem(userKey);
    localStorage.removeItem(userKey);
    document.cookie =
      "SGRN_SESSION=; Path=/; Max-Age=0; Secure; SameSite=Strict";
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
    <main className="app-shell">
      <header className="topbar">
        <div>
          <p className="eyebrow">SGRN / OPERATIONS PLATFORM</p>
          <h1>Welcome, {userLabel}</h1>
          <p className="subtitle">
            One authenticated workspace for plant state, documents, gateway
            control, and maintenance intelligence.
          </p>
        </div>
        <div className="topbar-actions">
          <nav className="platform-nav" aria-label="SGRN services">
            <a className="nav-active" href="/sgrn/prompt/">
              Prompt
            </a>
            <a href="/sgrn/gateway/">Gateway</a>
            <a href="/sgrn/datastore/drive">Datastore</a>
          </nav>
          <button className="button button-quiet" onClick={signOut}>
            Sign out
          </button>
        </div>
      </header>

      <section className="service-cards" aria-label="SGRN services">
        <a className="service-card service-card-active" href="/sgrn/prompt/">
          <span className="service-kicker">INTELLIGENCE</span>
          <strong>Prompt console</strong>
          <span>
            Search indexed maintenance records and ask about live plant state.
          </span>
        </a>
        <a className="service-card" href="/sgrn/gateway/">
          <span className="service-kicker">CONTROL</span>
          <strong>Gateway dashboard</strong>
          <span>
            Connect to plant scenarios, monitor signals, and supervise gateway
            activity.
          </span>
        </a>
        <a className="service-card" href="/sgrn/datastore/drive">
          <span className="service-kicker">KNOWLEDGE</span>
          <strong>Datastore drive</strong>
          <span>
            Upload documents, manage indexes, search records, and administer
            storage.
          </span>
        </a>
      </section>

      <div className="health-strip" aria-label="Service health">
        <HealthPill label="Prompt" active={!healthError} />
        <HealthPill
          label="Knowledge"
          active={health?.knowledge_base === true}
        />
        <HealthPill label="Gateway" active={health?.gateway === true} />
        <HealthPill label="Datastore" active={health?.datastore === true} />
      </div>

      <section className="control-bar" aria-label="Connection status">
        <div className="runtime-note">
          {healthError ? (
            <span className="status-bad">{healthError}</span>
          ) : health ? (
            `Execution ${health.execution_enabled ? "enabled" : "read-only"}`
          ) : (
            "Checking service…"
          )}
        </div>
        <div className="runtime-actions">
          {llmMessage && <span className="muted">{llmMessage}</span>}
          <button
            className="button button-quiet"
            onClick={handleLoadLlm}
            disabled={llmBusy || !token}
          >
            {llmBusy ? "Loading model…" : "Load model"}
          </button>
        </div>
      </section>

      <div className="workspace">
        <section
          className="conversation panel"
          aria-label="Plant assistant conversation"
        >
          <div className="panel-heading">
            <div>
              <p className="eyebrow">CONVERSATION</p>
              <h2>Plant assistant</h2>
            </div>
            {busy && (
              <button className="button button-quiet" onClick={stopMessage}>
                Stop
              </button>
            )}
          </div>
          <div className="transcript" aria-live="polite">
            {messages.length === 0 && (
              <div className="empty-state">
                <span className="empty-mark">?</span>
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
                <span className="message-label">
                  {message.role === "user" ? "YOU" : "SGRN"}
                </span>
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
              value={input}
              onChange={(event) => setInput(event.target.value)}
              placeholder={
                token
                  ? "Ask a question about the plant…"
                  : "Connect a token to begin…"
              }
              disabled={!token || busy}
              rows={3}
            />
            <div className="composer-footer">
              <span>Read-only by default · actions require approval</span>
              <button
                className="button button-primary"
                type="submit"
                disabled={!token || !input.trim() || busy}
              >
                Send question
              </button>
            </div>
          </form>
        </section>

        <aside className="side-column">
          <section className="panel trace-panel">
            <div className="panel-heading">
              <div>
                <p className="eyebrow">TRACE</p>
                <h2>Connected evidence</h2>
              </div>
              <span className="count-badge">{currentTrace.length}</span>
            </div>
            {currentTrace.length === 0 ? (
              <p className="muted">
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
          <section className="panel proposal-panel">
            <div className="panel-heading">
              <div>
                <p className="eyebrow">HUMAN GATE</p>
                <h2>Pending proposals</h2>
              </div>
              <span className="count-badge">{proposals.length}</span>
            </div>
            {proposals.length === 0 ? (
              <p className="muted">No pending plant actions.</p>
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
  );
}

function LoginScreen({
  email,
  password,
  busy,
  error,
  onEmail,
  onPassword,
  onSubmit,
}: {
  email: string;
  password: string;
  busy: boolean;
  error: string | null;
  onEmail: (value: string) => void;
  onPassword: (value: string) => void;
  onSubmit: (event: FormEvent) => void;
}) {
  return (
    <main className="login-shell">
      <section className="login-brand">
        <p className="eyebrow">SGRN / OPERATIONS PLATFORM</p>
        <h1>Plant intelligence, unified.</h1>
        <p>
          Securely move between the prompt service, gateway supervision, and
          indexed operational knowledge.
        </p>
        <div className="login-services">
          <span>Prompt</span>
          <span>Gateway</span>
          <span>Datastore</span>
        </div>
      </section>
      <form className="login-card" onSubmit={onSubmit}>
        <p className="eyebrow">SECURE ACCESS</p>
        <h2>Sign in to SGRN</h2>
        <label htmlFor="login-email">Email</label>
        <input
          id="login-email"
          type="email"
          value={email}
          onChange={(event) => onEmail(event.target.value)}
          autoComplete="username"
          required
        />
        <label htmlFor="login-password">Password</label>
        <input
          id="login-password"
          type="password"
          value={password}
          onChange={(event) => onPassword(event.target.value)}
          autoComplete="current-password"
          required
        />
        {error && (
          <p className="login-error" role="alert">
            {error}
          </p>
        )}
        <button
          className="button button-primary login-submit"
          type="submit"
          disabled={busy}
        >
          {busy ? "Signing in…" : "Sign in"}
        </button>
        <small>
          Authentication is provided by the SGRN datastore. Your session is
          shared with the other dashboards.
        </small>
      </form>
    </main>
  );
}

function HealthPill({ label, active }: { label: string; active: boolean }) {
  return (
    <span
      className={`health-pill ${active ? "health-active" : "health-inactive"}`}
    >
      <i aria-hidden="true" />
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
          className="button button-danger"
          disabled={busy}
          onClick={() => onDecide(proposal.id, "reject")}
        >
          Reject
        </button>
        <button
          className="button button-primary"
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
