import { StrictMode, useEffect, useState } from "react";
import { createRoot } from "react-dom/client";
import {
  clearStoredToken,
  readStoredToken,
  saveStoredToken,
} from "../../shared/auth";
import "./style.css";

type Llm = {
  provider?: string;
  model?: string;
  state?: string;
  loaded?: boolean;
  available?: boolean;
  available_models?: string[];
  error?: string | null;
};
type Service = {
  name: string;
  state: string;
  status?: number;
  latency_ms?: number;
  error?: string;
  llm?: Llm;
};
type Health = {
  status: string;
  services: Service[];
  checked_at: number;
  llm?: Llm;
  deployment?: { state: string; values?: Record<string, string> };
};
type GatewayAdmin = {
  service: {
    state?: string;
    sub_state?: string;
    main_pid?: number;
    started_at?: string;
    error?: string;
  };
  runtime: Service;
  config_path: string;
  config_dir: string;
};
type Capabilities = {
  prompting: {
    enabled: boolean;
    service?: { state?: string; sub_state?: string };
  };
  semantic: {
    enabled: boolean;
    timer?: { state?: string; sub_state?: string };
    worker?: { state?: string; result?: string };
  };
};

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

async function signIn(email: string, password: string) {
  const r = await fetch("/api/v1/auth/user/signin", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ email, password }),
  });
  const body = await r.json();
  if (!r.ok) throw new Error(body.message ?? "Sign in failed");
  return (body.data ?? body).token as string;
}

function App() {
  const [theme, setTheme] = useState<ThemeId>(readTheme);
  const [token, setToken] = useState(readStoredToken);
  const [health, setHealth] = useState<Health | null>(null);
  const [error, setError] = useState("");
  const [action, setAction] = useState("");
  const [llmModel, setLlmModel] = useState("");
  const [email, setEmail] = useState("");
  const [password, setPassword] = useState("");
  const [gateway, setGateway] = useState<GatewayAdmin | null>(null);
  const [gatewayConfig, setGatewayConfig] = useState("");
  const [gatewaySchema, setGatewaySchema] = useState("");
  const [capabilities, setCapabilities] = useState<Capabilities | null>(null);
  const [logs, setLogs] = useState("");
  const [activeLogService, setActiveLogService] = useState("");
  const { timeStr, dateStr } = useClock();

  function handleThemeChange(next: ThemeId) {
    setTheme(next);
    applyTheme(next);
  }

  async function refresh() {
    try {
      const r = await fetch("/sgrn/api/v1/status", {
        headers: { Authorization: `Bearer ${token}` },
      });
      if (!r.ok) throw new Error(`Status check failed: HTTP ${r.status}`);
      const next = await r.json();
      setHealth(next);
      const gatewayResponse = await fetch("/sgrn/api/v1/gateway", {
        headers: { Authorization: `Bearer ${token}` },
      });
      if (gatewayResponse.ok) setGateway(await gatewayResponse.json());
      const capabilitiesResponse = await fetch("/sgrn/api/v1/capabilities", {
        headers: { Authorization: `Bearer ${token}` },
      });
      if (capabilitiesResponse.ok)
        setCapabilities(await capabilitiesResponse.json());
      setLlmModel((current) => current || next.llm?.model || "");
      setError("");
    } catch (e) {
      setError(e instanceof Error ? e.message : "Status check failed");
    }
  }
  async function control(path: string, options: RequestInit = {}) {
    setAction("Working…");
    try {
      const r = await fetch(`/sgrn/api/v1/${path}`, {
        ...options,
        headers: {
          Authorization: `Bearer ${token}`,
          "Content-Type": "application/json",
          ...(options.headers ?? {}),
        },
      });
      const body = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(body.detail ?? `HTTP ${r.status}`);
      setAction(body.loaded ? `Loaded ${body.model}` : "Configuration saved");
      await refresh();
    } catch (e) {
      setAction(e instanceof Error ? e.message : "Action failed");
    }
  }
  async function loadGatewayFiles() {
    try {
      const headers = { Authorization: `Bearer ${token}` };
      const [configResponse, schemaResponse] = await Promise.all([
        fetch("/sgrn/api/v1/gateway/config", { headers }),
        fetch("/sgrn/api/v1/gateway/schema", { headers }),
      ]);
      if (!configResponse.ok)
        throw new Error(
          `Gateway config unavailable: HTTP ${configResponse.status}`,
        );
      setGatewayConfig(
        JSON.stringify((await configResponse.json()).config, null, 2),
      );
      if (schemaResponse.ok)
        setGatewaySchema((await schemaResponse.json()).content);
    } catch (e) {
      setAction(
        e instanceof Error ? e.message : "Unable to load gateway files",
      );
    }
  }
  async function gatewayAction(actionName: string) {
    await control(`gateway/${actionName}`, { method: "POST" });
  }
  async function serviceAction(
    service: "prompt" | "semantic" | "ollama",
    actionName: string,
  ) {
    await control(`services/${service}/${actionName}`, { method: "POST" });
  }
  async function restartApis() {
    if (!window.confirm("Restart datastore, gateway, and prompting services?"))
      return;
    setAction("Restarting APIs…");
    try {
      const started = await fetch("/sgrn/api/v1/restart-apis", {
        method: "POST",
        headers: {
          Authorization: `Bearer ${token}`,
          "Content-Type": "application/json",
        },
      });
      const body = await started.json().catch(() => ({}));
      if (!started.ok) throw new Error(body.detail ?? `HTTP ${started.status}`);
      const id = body.operation.id as string;
      for (let attempt = 0; attempt < 45; attempt += 1) {
        await new Promise((resolve) => window.setTimeout(resolve, 2000));
        const statusResponse = await fetch(`/sgrn/api/v1/operations/${id}`, {
          headers: { Authorization: `Bearer ${token}` },
        });
        if (!statusResponse.ok) continue;
        const status = await statusResponse.json();
        if (status.state === "completed") {
          setAction(
            "API restart complete — datastore, gateway, and prompting are back under supervision.",
          );
          await refresh();
          return;
        }
        if (status.state === "failed") {
          throw new Error(
            `API restart failed on ${status.failed_service}: ${status.error}`,
          );
        }
        setAction(
          `Restarting APIs… ${status.completed}/${status.total || 3} (${status.current ?? "starting"})`,
        );
      }
      throw new Error(
        "API restart is taking longer than expected; check service status.",
      );
    } catch (e) {
      setAction(e instanceof Error ? e.message : "API restart failed");
      await refresh();
    }
  }
  async function saveGatewayFile(kind: "config" | "schema") {
    try {
      const body =
        kind === "config"
          ? { config: JSON.parse(gatewayConfig) }
          : { content: gatewaySchema };
      const r = await fetch(`/sgrn/api/v1/gateway/${kind}`, {
        method: "PUT",
        headers: {
          Authorization: `Bearer ${token}`,
          "Content-Type": "application/json",
        },
        body: JSON.stringify(body),
      });
      const result = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(result.detail ?? `HTTP ${r.status}`);
      setAction(`${kind} saved. Restart the gateway to apply it.`);
      await refresh();
    } catch (e) {
      setAction(e instanceof Error ? e.message : `Unable to save ${kind}`);
    }
  }
  async function applyProfile(profile: "core" | "assistant" | "full") {
    await control(`profiles/${profile}`, { method: "POST" });
  }
  async function loadLogs(service: string) {
    try {
      const r = await fetch(`/sgrn/api/v1/services/${service}/logs?lines=120`, {
        headers: { Authorization: `Bearer ${token}` },
      });
      const body = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(body.detail ?? `HTTP ${r.status}`);
      setLogs(body.log ?? "No logs available");
      setActiveLogService(service);
      setAction(`Loaded ${service} logs`);
    } catch (e) {
      setAction(e instanceof Error ? e.message : "Unable to load logs");
    }
  }
  useEffect(() => {
    if (token) {
      void refresh();
      const id = window.setInterval(() => void refresh(), 10000);
      return () => window.clearInterval(id);
    }
    return undefined;
  }, [token]);
  async function login(e: React.FormEvent) {
    e.preventDefault();
    try {
      const next = await signIn(email, password);
      saveStoredToken(next);
      setToken(next);
    } catch (x) {
      setError(x instanceof Error ? x.message : "Unable to sign in");
    }
  }

  if (!token)
    return (
      <div className="sgrn-signin-root">
        <div className="sgrn-signin-window">
          <div className="sgrn-signin-titlebar">
            <span className="sgrn-signin-titlebar-label">
              <span className="sgrn-topbar-brand-mark">S</span>
              SGRN — Operator Sign In
            </span>
            <ThemeSelect theme={theme} onChange={handleThemeChange} />
          </div>
          <div className="sgrn-signin-body">
            <h1 className="sgrn-signin-brand-title">Sign in</h1>
            <p className="sgrn-signin-brand-desc">
              Access Platform, Datastore, and Prompt with one account.
            </p>
            <form className="sgrn-signin-form" onSubmit={login}>
              <div className="sgrn-signin-field">
                <label className="sgrn-signin-label" htmlFor="platform-email">
                  Email address
                </label>
                <input
                  id="platform-email"
                  className="sgrn-input"
                  type="email"
                  autoComplete="username"
                  placeholder="operator@domain.com"
                  value={email}
                  onChange={(e) => setEmail(e.target.value)}
                  required
                />
              </div>
              <div className="sgrn-signin-field">
                <label className="sgrn-signin-label" htmlFor="platform-password">
                  Password
                </label>
                <input
                  id="platform-password"
                  className="sgrn-input"
                  type="password"
                  autoComplete="current-password"
                  placeholder="••••••••••••"
                  value={password}
                  onChange={(e) => setPassword(e.target.value)}
                  required
                />
              </div>
              {error && (
                <p className="sgrn-signin-error" role="alert">
                  {error}
                </p>
              )}
              <button
                type="submit"
                className="sgrn-btn sgrn-btn-primary sgrn-signin-submit"
              >
                Sign in
              </button>
            </form>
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

  return (
    <>
      <header className="sgrn-topbar">
        <nav className="sgrn-topbar-nav" aria-label="SGRN services">
          <span className="sgrn-topbar-brand">
            <span className="sgrn-topbar-brand-mark">S</span>
            SGRN
          </span>
          <a
            className="sgrn-topbar-link active"
            href="/sgrn/"
            aria-current="page"
          >
            Platform
          </a>
          <a className="sgrn-topbar-link" href="/sgrn/prompt/">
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
          <button
            type="button"
            className="sgrn-btn"
            onClick={() => {
              clearStoredToken();
              setToken("");
            }}
          >
            Sign out
          </button>
        </div>
      </header>

      <main className="sgrn-page">
        <section className="sgrn-page-header">
          <div>
            <h1 className="sgrn-page-title">System status</h1>
            <p className="sgrn-page-subtitle">
              Service health, gateway control, and model runtime.
            </p>
          </div>
          <div className="actions">
            <button
              type="button"
              className="sgrn-btn"
              onClick={() => void loadLogs("datastore")}
            >
              Datastore logs
            </button>
            <button
              type="button"
              className="sgrn-btn"
              onClick={() => void restartApis()}
            >
              Restart APIs
            </button>
          </div>
        </section>

        <section className={`summary-bar ${health?.status ?? "unknown"}`}>
          <div className="actions">
            <span
              className={`sgrn-badge ${
                health?.status === "ok"
                  ? "sgrn-badge-ok"
                  : health?.status === "degraded"
                    ? "sgrn-badge-warn"
                    : ""
              }`}
            >
              {health?.status === "ok"
                ? "All OK"
                : health?.status === "degraded"
                  ? "Degraded"
                  : "Checking"}
            </span>
            <strong>
              {health?.status === "ok"
                ? "All services operational"
                : health?.status === "degraded"
                  ? "Attention required on one or more services"
                  : "Checking services…"}
            </strong>
          </div>
          <span className="summary-meta">
            Updated{" "}
            {health
              ? new Date(health.checked_at * 1000).toLocaleTimeString()
              : "—"}
          </span>
        </section>

        <section className="profile-bar">
          <div>
            <strong>Operating profile</strong>
            <p>Choose how much runtime and model capacity SGRN may use.</p>
          </div>
          <div className="actions">
            <button
              type="button"
              className="sgrn-btn"
              onClick={() => void applyProfile("core")}
            >
              Core
            </button>
            <button
              type="button"
              className="sgrn-btn"
              onClick={() => void applyProfile("assistant")}
            >
              Assistant
            </button>
            <button
              type="button"
              className="sgrn-btn sgrn-btn-primary"
              onClick={() => void applyProfile("full")}
            >
              Full AI
            </button>
          </div>
        </section>

        <h2 className="section-heading">Service Health</h2>
        <section className="service-grid">
          {(health?.services ?? []).map((s) => (
            <article className={`platform-card ${s.state}`} key={s.name}>
              <div className="platform-card-body">
                <div className="service-card-top">
                  <h2>{s.name}</h2>
                  <span
                    className={`sgrn-badge ${
                      s.state === "healthy"
                        ? "sgrn-badge-ok"
                        : s.state === "down" || s.state === "degraded"
                          ? "sgrn-badge-err"
                          : ""
                    }`}
                  >
                    {s.state}
                  </span>
                </div>
                <p>
                  {s.error ??
                    (s.status
                      ? `HTTP ${s.status} · ${s.latency_ms} ms`
                      : "Control-plane liveness")}
                </p>
              </div>
            </article>
          ))}
        </section>

        <h2 className="section-heading">Administration &amp; Runtimes</h2>
        <section className="control-grid">
          <article className="platform-card gateway-admin">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Gateway Administration</h2>
              <span
                className={`sgrn-badge ${
                  gateway?.service.state === "active"
                    ? "sgrn-badge-ok"
                    : gateway?.service.error
                      ? "sgrn-badge-err"
                      : ""
                }`}
              >
                {gateway?.service.state ?? "unknown"} ·{" "}
                {gateway?.service.sub_state ?? "—"}
              </span>
            </div>
            <div className="platform-card-body">
              <p>
                {gateway?.service.main_pid
                  ? `PID ${gateway.service.main_pid} · `
                  : ""}
                Runtime: {gateway?.runtime.state ?? "unavailable"}
              </p>
              {gateway?.service.error && (
                <p className="error">{gateway.service.error}</p>
              )}
              <div className="gateway-actions-row">
                <div className="action-group">
                  <span className="action-group-label">Service lifecycle</span>
                  <div className="actions">
                    <button
                      type="button"
                      className="sgrn-btn sgrn-btn-primary"
                      onClick={() => void gatewayAction("start")}
                    >
                      Start
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn sgrn-btn-danger"
                      onClick={() => void gatewayAction("stop")}
                    >
                      Stop
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() => void gatewayAction("restart")}
                    >
                      Restart
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() => void gatewayAction("reload")}
                    >
                      Reload policy
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() => void loadLogs("gateway")}
                    >
                      View logs
                    </button>
                  </div>
                </div>
                <div className="action-group">
                  <span className="action-group-label">Configuration &amp; schema</span>
                  <div className="actions">
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() => void loadGatewayFiles()}
                    >
                      Load config/schema
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() =>
                        void control("gateway/config/rollback", { method: "POST" })
                      }
                    >
                      Rollback config
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() =>
                        void control("gateway/schema/rollback", { method: "POST" })
                      }
                    >
                      Rollback schema
                    </button>
                  </div>
                </div>
              </div>
              <code>
                {gateway?.config_path ??
                  "Gateway configuration path unavailable"}
              </code>
              {gatewayConfig && (
                <>
                  <label htmlFor="gateway-config">
                    <span className="sgrn-kicker">CONFIGURATION JSON</span>
                  </label>
                  <textarea
                    id="gateway-config"
                    className="code-editor"
                    value={gatewayConfig}
                    onChange={(e) => setGatewayConfig(e.target.value)}
                  />
                  <div>
                    <button
                      type="button"
                      className="sgrn-btn sgrn-btn-primary"
                      onClick={() => void saveGatewayFile("config")}
                    >
                      Save configuration
                    </button>
                  </div>
                </>
              )}
              {gatewaySchema && (
                <>
                  <label htmlFor="gateway-schema">
                    <span className="sgrn-kicker">SCHEMA SCL</span>
                  </label>
                  <textarea
                    id="gateway-schema"
                    className="code-editor"
                    value={gatewaySchema}
                    onChange={(e) => setGatewaySchema(e.target.value)}
                  />
                  <div>
                    <button
                      type="button"
                      className="sgrn-btn sgrn-btn-primary"
                      onClick={() => void saveGatewayFile("schema")}
                    >
                      Save schema
                    </button>
                  </div>
                </>
              )}
            </div>
          </article>

          <article className="platform-card">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Optional Runtimes</h2>
              <span className="sgrn-kicker" style={{ margin: 0 }}>
                {capabilities?.prompting.enabled ? "ENABLED" : "OFFLINE"}
              </span>
            </div>
            <div className="platform-card-body">
              <h2>Prompting</h2>
              <p>
                LLM prompting and agent execution can be stopped when not in
                use.
              </p>
              <div className="actions">
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("prompt", "start")}
                >
                  Start prompting
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("prompt", "stop")}
                >
                  Stop prompting
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("prompt", "restart")}
                >
                  Restart prompting
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void loadLogs("prompt")}
                >
                  View logs
                </button>
              </div>
            </div>
          </article>

          <article className="platform-card">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Semantic Indexer</h2>
              <span className="sgrn-kicker" style={{ margin: 0 }}>
                {capabilities?.semantic.enabled ? "ENABLED" : "DISABLED"}
              </span>
            </div>
            <div className="platform-card-body">
              <h2>Semantic indexing</h2>
              <p>
                Timer: {capabilities?.semantic.timer?.state ?? "unknown"} ·
                worker: {capabilities?.semantic.worker?.state ?? "unknown"}
              </p>
              <div className="actions">
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("semantic", "enable")}
                >
                  Enable timer
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("semantic", "disable")}
                >
                  Disable timer
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("semantic", "run")}
                >
                  Run once
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void loadLogs("semantic-worker")}
                >
                  View logs
                </button>
              </div>
            </div>
          </article>

          <article className="platform-card">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Model Runtime</h2>
              {health?.llm?.state && (
                <span
                  className={`sgrn-badge ${
                    health.llm.state === "loaded" || health.llm.state === "available"
                      ? "sgrn-badge-ok"
                      : health.llm.state === "unreachable"
                        ? "sgrn-badge-err"
                        : "sgrn-badge-warn"
                  }`}
                >
                  {health.llm.state}
                </span>
              )}
            </div>
            <div className="platform-card-body">
              <h2>{health?.llm?.model ?? "LLM"}</h2>
              <p>
                {health?.llm?.provider ?? "—"} ·{" "}
                {health?.llm?.state ?? "unknown"}
              </p>
              {health?.llm?.state === "unreachable" && (
                <p className="error">
                  Ollama is unreachable. Start{" "}
                  <code>ollama.service</code> on the host to enable prompting.
                </p>
              )}
              <div className="model-row">
                {health?.llm?.available_models &&
                health.llm.available_models.length > 0 ? (
                  <select
                    aria-label="LLM model"
                    className="sgrn-input"
                    value={llmModel}
                    onChange={(e) => setLlmModel(e.target.value)}
                  >
                    {!health.llm.available_models.includes(llmModel) &&
                      llmModel && <option value={llmModel}>{llmModel}</option>}
                    {health.llm.available_models.map((m) => (
                      <option key={m} value={m}>
                        {m}
                      </option>
                    ))}
                  </select>
                ) : (
                  <input
                    aria-label="LLM model"
                    className="sgrn-input"
                    value={llmModel}
                    onChange={(e) => setLlmModel(e.target.value)}
                  />
                )}
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() =>
                    void control("config", {
                      method: "PUT",
                      body: JSON.stringify({ llm_model: llmModel }),
                    })
                  }
                >
                  Save model
                </button>
                <button
                  type="button"
                  className="sgrn-btn sgrn-btn-primary"
                  onClick={() => void control("llm/load", { method: "POST" })}
                >
                  Load LLM
                </button>
              </div>
              <div className="actions">
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("ollama", "start")}
                >
                  Start Ollama
                </button>
                <button
                  type="button"
                  className="sgrn-btn sgrn-btn-danger"
                  onClick={() => void serviceAction("ollama", "stop")}
                >
                  Stop Ollama
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void serviceAction("ollama", "restart")}
                >
                  Restart Ollama
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => void loadLogs("ollama")}
                >
                  View logs
                </button>
              </div>
            </div>
          </article>

          <article className="platform-card">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Deployment Journal</h2>
            </div>
            <div className="platform-card-body">
              <h2>{health?.deployment?.state ?? "unknown"}</h2>
              <p>
                {health?.deployment?.values?.phase ??
                  "No deployment phase reported"}{" "}
                · {health?.deployment?.values?.phase_status ?? "—"}
              </p>
              <code>{health?.deployment?.values?.phase_detail ?? ""}</code>
            </div>
          </article>
        </section>

        {logs && (
          <section className="sgrn-panel log-panel">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">
                Service Log{activeLogService ? ` — ${activeLogService}` : ""}
              </h2>
              <div className="actions">
                {activeLogService && (
                  <button
                    type="button"
                    className="sgrn-btn"
                    onClick={() => void loadLogs(activeLogService)}
                  >
                    Refresh
                  </button>
                )}
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => {
                    void navigator.clipboard?.writeText(logs);
                    setAction("Copied logs to clipboard");
                  }}
                >
                  Copy
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => {
                    setLogs("");
                    setActiveLogService("");
                  }}
                >
                  Close
                </button>
              </div>
            </div>
            <pre>{logs}</pre>
          </section>
        )}

        {action && <p className="banner">{action}</p>}
        {error && <p className="banner error">{error}</p>}
      </main>
    </>
  );
}

createRoot(document.getElementById("root")!).render(
  <StrictMode>
    <App />
  </StrictMode>,
);
