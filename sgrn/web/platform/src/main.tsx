import { StrictMode, useEffect, useState } from "react";
import { createRoot } from "react-dom/client";
import "./style.css";

type Llm = {
  provider?: string;
  model?: string;
  state?: string;
  loaded?: boolean;
  available?: boolean;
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
const tokenKey = "SGRN-TOKEN";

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
  const [token, setToken] = useState(
    sessionStorage.getItem(tokenKey) ?? localStorage.getItem(tokenKey) ?? "",
  );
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
    service: "prompt" | "semantic",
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
      sessionStorage.setItem(tokenKey, next);
      localStorage.setItem(tokenKey, next);
      document.cookie = `SGRN_SESSION=${encodeURIComponent(next)}; Path=/; Secure; SameSite=Strict`;
      setToken(next);
    } catch (x) {
      setError(x instanceof Error ? x.message : "Unable to sign in");
    }
  }
  if (!token)
    return (
      <main className="login">
        <section>
          <small>SGRN / CONTROL PLANE</small>
          <h1>One front door for the plant.</h1>
          <p>
            Authenticate once, then inspect the health of every independently
            deployable service.
          </p>
        </section>
        <form onSubmit={login}>
          <small>SECURE ACCESS</small>
          <h2>Sign in to SGRN</h2>
          <input
            type="email"
            placeholder="Email"
            value={email}
            onChange={(e) => setEmail(e.target.value)}
            required
          />
          <input
            type="password"
            placeholder="Password"
            value={password}
            onChange={(e) => setPassword(e.target.value)}
            required
          />
          {error && <p className="error">{error}</p>}
          <button>Sign in</button>
        </form>
      </main>
    );
  return (
    <main className="shell">
      <header>
        <div>
          <small>SGRN / CONTROL PLANE</small>
          <h1>System status</h1>
          <p>
            Unified visibility for deployment, gateway, datastore, prompt
            service and model runtime.
          </p>
        </div>
        <div className="actions">
          <button onClick={() => void restartApis()}>Restart APIs</button>
          <a href="/sgrn/prompt/">Prompt</a>
          <a href="/sgrn/gateway/">Gateway</a>
          <a href="/sgrn/datastore/drive">Datastore drive</a>
          <button
            onClick={() => {
              sessionStorage.removeItem(tokenKey);
              localStorage.removeItem(tokenKey);
              document.cookie = "SGRN_SESSION=; Path=/; Max-Age=0";
              setToken("");
            }}
          >
            Sign out
          </button>
        </div>
      </header>
      <section className={`summary ${health?.status ?? "unknown"}`}>
        <strong>
          {health?.status === "ok"
            ? "All services operational"
            : health?.status === "degraded"
              ? "Attention required"
              : "Checking services…"}
        </strong>
        <span>
          Updated{" "}
          {health
            ? new Date(health.checked_at * 1000).toLocaleTimeString()
            : "—"}
        </span>
      </section>
      <section className="card profile-bar">
        <div>
          <small>OPERATING PROFILE</small>
          <p>Choose how much runtime and model capacity SGRN may use.</p>
        </div>
        <div className="actions">
          <button onClick={() => void applyProfile("core")}>Core</button>
          <button onClick={() => void applyProfile("assistant")}>
            Assistant
          </button>
          <button onClick={() => void applyProfile("full")}>Full AI</button>
        </div>
      </section>
      <section className="grid">
        {(health?.services ?? []).map((s) => (
          <article className={`card ${s.state}`} key={s.name}>
            <div>
              <span className="dot" />
              <small>{s.state.toUpperCase()}</small>
            </div>
            <h2>{s.name}</h2>
            <p>
              {s.error ??
                (s.status
                  ? `HTTP ${s.status} · ${s.latency_ms} ms`
                  : "Control-plane liveness")}
            </p>
          </article>
        ))}
      </section>
      <section className="control-grid">
        <article className="card gateway-admin">
          <small>GATEWAY ADMINISTRATION</small>
          <h2>
            {gateway?.service.state ?? "unknown"} ·{" "}
            {gateway?.service.sub_state ?? "—"}
          </h2>
          <p>
            {gateway?.service.main_pid
              ? `PID ${gateway.service.main_pid} · `
              : ""}
            {gateway?.runtime.state ?? "runtime unavailable"}
          </p>
          {gateway?.service.error && (
            <p className="error">{gateway.service.error}</p>
          )}
          <div className="actions">
            <button onClick={() => void gatewayAction("start")}>Start</button>
            <button onClick={() => void gatewayAction("stop")}>Stop</button>
            <button onClick={() => void gatewayAction("restart")}>
              Restart
            </button>
            <button onClick={() => void gatewayAction("reload")}>
              Reload policy
            </button>
            <button onClick={() => void loadGatewayFiles()}>
              Load config/schema
            </button>
            <button
              onClick={() =>
                void control("gateway/config/rollback", { method: "POST" })
              }
            >
              Rollback config
            </button>
            <button
              onClick={() =>
                void control("gateway/schema/rollback", { method: "POST" })
              }
            >
              Rollback schema
            </button>
          </div>
          <p>
            <code>
              {gateway?.config_path ?? "Gateway configuration path unavailable"}
            </code>
          </p>
          {gatewayConfig && (
            <>
              <label htmlFor="gateway-config">
                <small>CONFIGURATION JSON</small>
              </label>
              <textarea
                id="gateway-config"
                value={gatewayConfig}
                onChange={(e) => setGatewayConfig(e.target.value)}
              />
              <button onClick={() => void saveGatewayFile("config")}>
                Save configuration
              </button>
            </>
          )}
          {gatewaySchema && (
            <>
              <label htmlFor="gateway-schema">
                <small>SCHEMA SCL</small>
              </label>
              <textarea
                id="gateway-schema"
                value={gatewaySchema}
                onChange={(e) => setGatewaySchema(e.target.value)}
              />
              <button onClick={() => void saveGatewayFile("schema")}>
                Save schema
              </button>
            </>
          )}
        </article>
        <article className="card">
          <small>OPTIONAL RUNTIMES</small>
          <h2>
            Prompting ·{" "}
            {capabilities?.prompting.enabled ? "enabled" : "offline"}
          </h2>
          <p>
            LLM prompting and agent execution can be stopped when not in use.
          </p>
          <div className="actions">
            <button onClick={() => void serviceAction("prompt", "start")}>
              Start prompting
            </button>
            <button onClick={() => void serviceAction("prompt", "stop")}>
              Stop prompting
            </button>
            <button onClick={() => void serviceAction("prompt", "restart")}>
              Restart prompting
            </button>
            <button onClick={() => void loadLogs("prompt")}>View logs</button>
          </div>
        </article>
        <article className="card">
          <small>SEMANTIC INDEXER</small>
          <h2>
            Semantic indexing ·{" "}
            {capabilities?.semantic.enabled ? "enabled" : "disabled"}
          </h2>
          <p>
            Timer: {capabilities?.semantic.timer?.state ?? "unknown"} · worker:{" "}
            {capabilities?.semantic.worker?.state ?? "unknown"}
          </p>
          <div className="actions">
            <button onClick={() => void serviceAction("semantic", "enable")}>
              Enable timer
            </button>
            <button onClick={() => void serviceAction("semantic", "disable")}>
              Disable timer
            </button>
            <button onClick={() => void serviceAction("semantic", "run")}>
              Run once
            </button>
          </div>
        </article>
        <article className="card">
          <small>MODEL RUNTIME</small>
          <h2>{health?.llm?.model ?? "LLM"}</h2>
          <p>
            {health?.llm?.provider ?? "—"} · {health?.llm?.state ?? "unknown"}
          </p>
          <div className="actions">
            <input
              aria-label="LLM model"
              value={llmModel}
              onChange={(e) => setLlmModel(e.target.value)}
            />
            <button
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
              onClick={() => void control("llm/load", { method: "POST" })}
            >
              Load LLM
            </button>
          </div>
        </article>
        <article className="card">
          <small>DEPLOYMENT JOURNAL</small>
          <h2>{health?.deployment?.state ?? "unknown"}</h2>
          <p>
            {health?.deployment?.values?.phase ??
              "No deployment phase reported"}{" "}
            · {health?.deployment?.values?.phase_status ?? "—"}
          </p>
          <code>{health?.deployment?.values?.phase_detail ?? ""}</code>
        </article>
      </section>
      {logs && (
        <section className="card log-panel">
          <div className="actions">
            <small>SERVICE LOG</small>
            <button onClick={() => setLogs("")}>Close</button>
          </div>
          <pre>{logs}</pre>
        </section>
      )}
      {action && <p className="banner">{action}</p>}
      {error && <p className="error banner">{error}</p>}
    </main>
  );
}
createRoot(document.getElementById("root")!).render(
  <StrictMode>
    <App />
  </StrictMode>,
);
