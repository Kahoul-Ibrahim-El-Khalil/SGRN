import {
  Component,
  StrictMode,
  useEffect,
  useReducer,
  useState,
  type ReactNode,
} from "react";
import { createRoot } from "react-dom/client";
import {
  clearStoredToken,
  readStoredToken,
  saveStoredToken,
} from "../../shared/auth";
import {
  createInitialPlatformState,
  platformReducer,
  type Service,
} from "./state";
import "./style.css";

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

async function signIn(
  t_email: string,
  t_password: string,
): Promise<{ token: string; user?: Record<string, unknown> }> {
  const r = await fetch("/api/v1/auth/user/signin", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ email: t_email, password: t_password }),
  });
  const body = await r.json().catch(() => ({}));
  if (!r.ok)
    throw new Error(body.message ?? `Sign in failed: HTTP ${r.status}`);
  const payload = body.data ?? body;
  return { token: payload.token as string, user: payload.user };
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
  error: string;
  onEmail: (value: string) => void;
  onPassword: (value: string) => void;
  onSubmit: (event: React.FormEvent) => void;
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
            Access Platform, Datastore, and Prompt with one account.
          </p>
          <form className="sgrn-signin-form" onSubmit={t_on_submit}>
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
                value={t_email}
                onChange={(t_e) => t_on_email(t_e.target.value)}
                disabled={t_busy}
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
                value={t_password}
                onChange={(t_e) => t_on_password(t_e.target.value)}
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
              type="submit"
              className="sgrn-btn sgrn-btn-primary sgrn-signin-submit"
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

function App() {
  const [state, dispatch] = useReducer(
    platformReducer<ThemeId>,
    undefined,
    () => createInitialPlatformState<ThemeId>(readTheme(), readStoredToken()),
  );
  const {
    theme,
    auth,
    status,
    gateway: gateway_editor,
    logs: log_viewer,
  } = state;
  const { token, email, password, busy: login_busy, error } = auth;
  const { health, capabilities, action, llmModel } = status;
  const {
    admin: gateway,
    config: gateway_config,
    schema: gateway_schema,
  } = gateway_editor;
  const { service: active_log_service, content: logs } = log_viewer;

  function handleThemeChange(t_next: ThemeId) {
    dispatch({ type: "theme/set", theme: t_next });
    applyTheme(t_next);
  }

  async function refresh() {
    try {
      const r = await fetch("/sgrn/api/v1/status", {
        headers: { Authorization: `Bearer ${token}` },
      });
      if (!r.ok) throw new Error(`Status check failed: HTTP ${r.status}`);
      const next = await r.json();
      const [gateway_response, capabilities_response] = await Promise.all([
        fetch("/sgrn/api/v1/gateway", {
          headers: { Authorization: `Bearer ${token}` },
        }),
        fetch("/sgrn/api/v1/capabilities", {
          headers: { Authorization: `Bearer ${token}` },
        }),
      ]);
      const next_gateway = gateway_response.ok
        ? await gateway_response.json()
        : undefined;
      const next_capabilities = capabilities_response.ok
        ? await capabilities_response.json()
        : undefined;
      dispatch({
        type: "status/loaded",
        health: next,
        gateway: next_gateway,
        capabilities: next_capabilities,
      });
    } catch (e) {
      dispatch({
        type: "auth/error",
        error: e instanceof Error ? e.message : "Status check failed",
      });
    }
  }
  async function control(t_path: string, t_options: RequestInit = {}) {
    dispatch({ type: "status/action", message: "Working…" });
    try {
      const r = await fetch(`/sgrn/api/v1/${t_path}`, {
        ...t_options,
        headers: {
          Authorization: `Bearer ${token}`,
          "Content-Type": "application/json",
          ...(t_options.headers ?? {}),
        },
      });
      const body = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(body.detail ?? `HTTP ${r.status}`);
      dispatch({
        type: "status/action",
        message: body.loaded ? `Loaded ${body.model}` : "Configuration saved",
      });
      await refresh();
    } catch (e) {
      dispatch({
        type: "status/action",
        message: e instanceof Error ? e.message : "Action failed",
      });
    }
  }
  async function loadGatewayFiles() {
    try {
      const headers = { Authorization: `Bearer ${token}` };
      const [config_response, schema_response] = await Promise.all([
        fetch("/sgrn/api/v1/gateway/config", { headers }),
        fetch("/sgrn/api/v1/gateway/schema", { headers }),
      ]);
      if (!config_response.ok)
        throw new Error(
          `Gateway config unavailable: HTTP ${config_response.status}`,
        );
      const config = JSON.stringify(
        (await config_response.json()).config,
        null,
        2,
      );
      const schema = schema_response.ok
        ? (await schema_response.json()).content
        : undefined;
      dispatch({ type: "gateway/files", config, schema });
    } catch (e) {
      dispatch({
        type: "status/action",
        message:
          e instanceof Error ? e.message : "Unable to load gateway files",
      });
    }
  }
  async function gatewayAction(t_action_name: string) {
    await control(`gateway/${t_action_name}`, { method: "POST" });
  }
  async function serviceAction(
    t_service: "prompt" | "semantic" | "ollama",
    t_action_name: string,
  ) {
    await control(`services/${t_service}/${t_action_name}`, { method: "POST" });
  }
  async function restartApis() {
    if (!window.confirm("Restart datastore, gateway, and prompting services?"))
      return;
    dispatch({ type: "status/action", message: "Restarting APIs…" });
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
        await new Promise((t_resolve) => window.setTimeout(t_resolve, 2000));
        const status_response = await fetch(`/sgrn/api/v1/operations/${id}`, {
          headers: { Authorization: `Bearer ${token}` },
        });
        if (!status_response.ok) continue;
        const op_status = await status_response.json();
        if (op_status.state === "completed") {
          dispatch({
            type: "status/action",
            message:
              "API restart complete — datastore, gateway, and prompting are back under supervision.",
          });
          await refresh();
          return;
        }
        if (op_status.state === "failed") {
          throw new Error(
            `API restart failed on ${op_status.failed_service}: ${op_status.error}`,
          );
        }
        dispatch({
          type: "status/action",
          message: `Restarting APIs… ${op_status.completed}/${op_status.total || 3} (${op_status.current ?? "starting"})`,
        });
      }
      throw new Error(
        "API restart is taking longer than expected; check service status.",
      );
    } catch (e) {
      dispatch({
        type: "status/action",
        message: e instanceof Error ? e.message : "API restart failed",
      });
      await refresh();
    }
  }
  async function saveGatewayFile(t_kind: "config" | "schema") {
    try {
      const body =
        t_kind === "config"
          ? { config: JSON.parse(gateway_config) }
          : { content: gateway_schema };
      const r = await fetch(`/sgrn/api/v1/gateway/${t_kind}`, {
        method: "PUT",
        headers: {
          Authorization: `Bearer ${token}`,
          "Content-Type": "application/json",
        },
        body: JSON.stringify(body),
      });
      const result = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(result.detail ?? `HTTP ${r.status}`);
      dispatch({
        type: "status/action",
        message: `${t_kind} saved. Restart the gateway to apply it.`,
      });
      await refresh();
    } catch (e) {
      dispatch({
        type: "status/action",
        message: e instanceof Error ? e.message : `Unable to save ${t_kind}`,
      });
    }
  }
  async function applyProfile(t_profile: "core" | "assistant" | "full") {
    await control(`profiles/${t_profile}`, { method: "POST" });
  }
  async function loadLogs(t_service: string) {
    try {
      const r = await fetch(
        `/sgrn/api/v1/services/${t_service}/logs?lines=120`,
        {
          headers: { Authorization: `Bearer ${token}` },
        },
      );
      const body = await r.json().catch(() => ({}));
      if (!r.ok) throw new Error(body.detail ?? `HTTP ${r.status}`);
      dispatch({
        type: "logs/loaded",
        service: t_service,
        content: body.log ?? "No logs available",
      });
    } catch (e) {
      dispatch({
        type: "status/action",
        message: e instanceof Error ? e.message : "Unable to load logs",
      });
    }
  }
  useEffect(() => {
    if (token) {
      void refresh();
      const id = window.setInterval(() => {
        // Skip polling while the tab is in the background.
        if (!document.hidden) void refresh();
      }, 10000);
      return () => window.clearInterval(id);
    }
    return undefined;
  }, [token]);
  async function login(t_e: React.FormEvent) {
    t_e.preventDefault();
    dispatch({ type: "auth/start" });
    try {
      const result = await signIn(email.trim(), password);
      saveStoredToken(result.token, result.user);
      dispatch({ type: "auth/signIn", token: result.token });
    } catch (x) {
      dispatch({
        type: "auth/error",
        error: x instanceof Error ? x.message : "Unable to sign in",
      });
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
        error={error}
        onEmail={(t_value) =>
          dispatch({ type: "auth/field", field: "email", value: t_value })
        }
        onPassword={(t_value) =>
          dispatch({ type: "auth/field", field: "password", value: t_value })
        }
        onSubmit={login}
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
          <a
            className="sgrn-topbar-link active"
            href="/sgrn/"
            aria-current="page"
          >
            Platform
          </a>
          {capabilities?.prompting?.enabled !== false && (
            <a className="sgrn-topbar-link" href="/sgrn/prompt/">
              Prompt
            </a>
          )}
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
              dispatch({ type: "auth/signOut" });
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
          {(Array.isArray(health?.services) ? health.services : []).map(
            (t_s) => (
              <article className={`platform-card ${t_s.state}`} key={t_s.name}>
                <div className="platform-card-body">
                  <div className="service-card-top">
                    <h2>{t_s.name}</h2>
                    <span
                      className={`sgrn-badge ${
                        t_s.state === "healthy"
                          ? "sgrn-badge-ok"
                          : t_s.state === "down" || t_s.state === "degraded"
                            ? "sgrn-badge-err"
                            : ""
                      }`}
                    >
                      {t_s.state}
                    </span>
                  </div>
                  <p>
                    {t_s.error ??
                      (t_s.status
                        ? `HTTP ${t_s.status} · ${t_s.latency_ms} ms`
                        : "Control-plane liveness")}
                  </p>
                </div>
              </article>
            ),
          )}
        </section>

        <h2 className="section-heading">Administration &amp; Runtimes</h2>
        <section className="control-grid">
          <article className="platform-card gateway-admin">
            <div className="sgrn-panel-header">
              <h2 className="sgrn-panel-title">Gateway Administration</h2>
              <span
                className={`sgrn-badge ${
                  gateway?.service?.state === "active"
                    ? "sgrn-badge-ok"
                    : gateway?.service?.error
                      ? "sgrn-badge-err"
                      : ""
                }`}
              >
                {gateway?.service?.state ?? "unknown"} ·{" "}
                {gateway?.service?.sub_state ?? "—"}
              </span>
            </div>
            <div className="platform-card-body">
              <p>
                {gateway?.service?.main_pid
                  ? `PID ${gateway.service.main_pid} · `
                  : ""}
                Runtime:{" "}
                {gateway?.runtime?.state ??
                  gateway?.service?.state ??
                  "unavailable"}
              </p>
              {gateway?.service?.error && (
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
                  <span className="action-group-label">
                    Configuration &amp; schema
                  </span>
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
                        void control("gateway/config/rollback", {
                          method: "POST",
                        })
                      }
                    >
                      Rollback config
                    </button>
                    <button
                      type="button"
                      className="sgrn-btn"
                      onClick={() =>
                        void control("gateway/schema/rollback", {
                          method: "POST",
                        })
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
              {gateway_config && (
                <>
                  <label htmlFor="gateway-config">
                    <span className="sgrn-kicker">CONFIGURATION JSON</span>
                  </label>
                  <textarea
                    id="gateway-config"
                    className="code-editor"
                    value={gateway_config}
                    onChange={(t_e) =>
                      dispatch({
                        type: "gateway/config",
                        value: t_e.target.value,
                      })
                    }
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
              {gateway_schema && (
                <>
                  <label htmlFor="gateway-schema">
                    <span className="sgrn-kicker">SCHEMA SCL</span>
                  </label>
                  <textarea
                    id="gateway-schema"
                    className="code-editor"
                    value={gateway_schema}
                    onChange={(t_e) =>
                      dispatch({
                        type: "gateway/schema",
                        value: t_e.target.value,
                      })
                    }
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
                {capabilities?.prompting?.enabled ? "ENABLED" : "OFFLINE"}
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
                {capabilities?.semantic?.enabled ? "ENABLED" : "DISABLED"}
              </span>
            </div>
            <div className="platform-card-body">
              <h2>Semantic indexing</h2>
              <p>
                Timer: {capabilities?.semantic?.timer?.state ?? "unknown"} ·
                worker: {capabilities?.semantic?.worker?.state ?? "unknown"}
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
                    health.llm.state === "loaded" ||
                    health.llm.state === "available"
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
                  Ollama is unreachable. Start <code>ollama.service</code> on
                  the host to enable prompting.
                </p>
              )}
              <div className="model-row">
                {health?.llm?.available_models &&
                health.llm.available_models.length > 0 ? (
                  <select
                    aria-label="LLM model"
                    className="sgrn-input"
                    value={llmModel}
                    onChange={(t_e) =>
                      dispatch({
                        type: "status/llmModel",
                        model: t_e.target.value,
                      })
                    }
                  >
                    {!health.llm.available_models.includes(llmModel) &&
                      llmModel && <option value={llmModel}>{llmModel}</option>}
                    {health.llm.available_models.map((t_m) => (
                      <option key={t_m} value={t_m}>
                        {t_m}
                      </option>
                    ))}
                  </select>
                ) : (
                  <input
                    aria-label="LLM model"
                    className="sgrn-input"
                    value={llmModel}
                    onChange={(t_e) =>
                      dispatch({
                        type: "status/llmModel",
                        model: t_e.target.value,
                      })
                    }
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
                Service Log
                {active_log_service ? ` — ${active_log_service}` : ""}
              </h2>
              <div className="actions">
                {active_log_service && (
                  <button
                    type="button"
                    className="sgrn-btn"
                    onClick={() => void loadLogs(active_log_service)}
                  >
                    Refresh
                  </button>
                )}
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => {
                    void navigator.clipboard?.writeText(logs);
                    dispatch({
                      type: "status/action",
                      message: "Copied logs to clipboard",
                    });
                  }}
                >
                  Copy
                </button>
                <button
                  type="button"
                  className="sgrn-btn"
                  onClick={() => {
                    dispatch({ type: "logs/clear" });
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

class ErrorBoundary extends Component<
  { children: ReactNode },
  { error: Error | null }
> {
  state: { error: Error | null } = { error: null };

  static getDerivedStateFromError(t_error: Error) {
    return { error: t_error };
  }

  render() {
    if (this.state.error) {
      return (
        <main className="sgrn-page">
          <div className="sgrn-panel" role="alert" style={{ padding: 20 }}>
            <h1 className="sgrn-page-title">Platform UI Error</h1>
            <p className="error">{this.state.error.message}</p>
            <pre style={{ whiteSpace: "pre-wrap", fontSize: 12 }}>
              {this.state.error.stack}
            </pre>
            <button
              type="button"
              className="sgrn-btn"
              onClick={() => window.location.reload()}
            >
              Reload
            </button>
          </div>
        </main>
      );
    }
    return this.props.children;
  }
}

createRoot(document.getElementById("root")!).render(
  <StrictMode>
    <ErrorBoundary>
      <App />
    </ErrorBoundary>
  </StrictMode>,
);
