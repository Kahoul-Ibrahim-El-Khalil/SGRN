#!/usr/bin/env bun
/**
 * sgrn/web/datastore/dev.ts
 *
 * `bun run dev` entry point for the datastore dashboard.
 *
 * On first run (dev state absent):
 *   1. Creates `sgrn_dev` PostgreSQL database
 *   2. Applies the full schema (same SQL sequence as --init-db, always current)
 *   3. Runs dev/seed.sql (extra test users / data)
 *   4. Provisions a persistent dev Garage (credentials, layout, bucket)
 *
 * On subsequent runs everything is REUSED (persistent, zero disk churn):
 * the database check is skipped and the Garage boots from its existing
 * data dir with the same credentials/key/bucket. Shutdown keeps both.
 *
 * `--fresh` (or SGRN_FRESH_DEV=1) wipes the old dev database and Garage
 * data dir and re-initializes both from the current source SQL/secrets —
 * the "init a new one, drop the old" switch.
 *
 * Then starts sgrn_datastore (port 5001) and the Vite HMR server (port 5173).
 * Kills both cleanly on Ctrl-C.
 *
 * Set SGRN_NO_GARAGE=1 to disable the dev Garage entirely (falls back to
 * whatever endpoint the config points at).
 *
 * Flags:
 *   --fresh                    wipe dev DB + Garage data, then re-init
 *
 * Env var overrides:
 *   SGRN_BUILD_DIR             path to build output dir       (default: <root>/.build/linux/x86_64/{release,debug})
 *   SGRN_DEV_CONFIG            path to Drogon dev JSON        (default: sgrn/lib/datastore/configs/sgrn.dev.json)
 *   SGRN_DEV_PORT              backend listen port            (default: 5001)
 *   SGRN_DEV_DB                dev PostgreSQL database name   (default: sgrn_dev)
 *   SGRN_FRESH_DEV             same as --fresh                (default: keep state)
 *   SGRN_DEV_GARAGE_DIR        dev Garage data dir            (default: ~/.sgrn/Garage/dev)
 *   SGRN_NO_GARAGE             skip the dev Garage            (default: start one)
 *   SGRN_DEV_S3_PORT           dev Garage base S3 port        (default: 3900; RPC/admin shift up)
 *   POSTGRES_HOST              PostgreSQL host (empty => local Unix socket/peer auth)
 *   POSTGRES_PORT              PostgreSQL port                (default: 5432)
 *   POSTGRES_SUPERUSER         superuser for DB creation      (default: postgres)
 *   POSTGRES_SUPERUSER_PASSWORD superuser password (optional)
 *   POSTGRES_USER              app role name                  (default: sgrn_datastore)
 *   POSTGRES_PASSWORD          app role password              (default: sgrn_datastore)
 *   JWT_SECRET                 JWT signing secret             (default: dev-jwt-secret-not-for-production)
 */

import path from "path";
import { mkdtemp, writeFile, unlink, mkdir, rm } from "fs/promises";
import { homedir, tmpdir, userInfo } from "os";
import { randomBytes } from "crypto";

// ── Paths ─────────────────────────────────────────────────────────────────────
const ROOT = path.resolve(import.meta.dir, "../../..");
const DEV_CONFIG = process.env.SGRN_DEV_CONFIG ?? path.join(ROOT, "sgrn/lib/datastore/configs/sgrn.dev.json");
const DEV_PORT = process.env.SGRN_DEV_PORT ?? "5001";

async function resolveDatastoreBinary(): Promise<string> {
    const exe = process.platform === "win32" ? "sgrn_datastore.exe" : "sgrn_datastore";
    const candidates: string[] = [];
    if (process.env.SGRN_BUILD_DIR) {
        candidates.push(path.join(process.env.SGRN_BUILD_DIR, exe), path.join(process.env.SGRN_BUILD_DIR, "sgrn/apps/datastore", exe));
    }
    const arch = process.arch === "arm64" ? "arm64" : "x86_64";
    const plat = process.platform === "darwin" ? "macosx" : process.platform === "win32" ? "windows" : "linux";
    candidates.push(
        path.join(ROOT, `.build/${plat}/${arch}/release/${exe}`),
        path.join(ROOT, `.build/${plat}/${arch}/debug/${exe}`),
        path.join(ROOT, `.build/linux-static-release/sgrn/apps/datastore/${exe}`),
    );
    for (const c of candidates) {
        if (await Bun.file(c).exists()) return c;
    }
    return candidates[0];
}
const BINARY = await resolveDatastoreBinary();

// ── Database config ───────────────────────────────────────────────────────────
// Superuser: scripts/db.py runs initdb WITHOUT -U, so the cluster superuser is
// the OS user (e.g. "odahim") — not "postgres". Override with POSTGRES_SUPERUSER
// for clusters initialized differently.
// Empty host => local Unix socket (peer auth, no password). Set POSTGRES_HOST
// to force TCP (e.g. a remote/managed cluster).
const PG_HOST = process.env.POSTGRES_HOST ?? "";
const PG_PORT = process.env.POSTGRES_PORT ?? "5432";
const PG_SUPERUSER = process.env.POSTGRES_SUPERUSER ?? userInfo().username;
const PG_SU_PASS = process.env.POSTGRES_SUPERUSER_PASSWORD ?? "";
const DEV_DB = process.env.SGRN_DEV_DB ?? "sgrn_dev";
const APP_USER = process.env.POSTGRES_USER ?? "sgrn_datastore";
const APP_PASS = process.env.POSTGRES_PASSWORD ?? "sgrn_datastore";
const JWT_SECRET = process.env.JWT_SECRET ?? "dev-jwt-secret-not-for-production";
// Dev state (Postgres DB + Garage dir) is persistent: created once, reused on
// every run. `--fresh` / SGRN_FRESH_DEV=1 wipes both and re-initializes from
// the current source SQL/secrets.
const FRESH = process.argv.includes("--fresh") || process.env.SGRN_FRESH_DEV === "1";
const GARAGE_DEV_DIR = process.env.SGRN_DEV_GARAGE_DIR ?? path.join(homedir(), ".sgrn", "Garage", "dev");

// SQL source directories
const PG_SRC = path.join(ROOT, "sgrn/lib/datastore/postgres");
const DEV_SEED = path.join(ROOT, "sgrn/web/datastore/dev/seed.sql");

// ── Validate binary ───────────────────────────────────────────────────────────
if (!(await Bun.file(BINARY).exists())) {
    console.error(`\nerror: Binary not found: ${BINARY}`);
    console.error(`    Build it first:  xmake build sgrn_datastore\n`);
    process.exit(1);
}

// ── DB helpers ────────────────────────────────────────────────────────────────
function pgConnArgs(): string[] {
    // No -h => Unix socket + peer auth (no password prompt for the OS user).
    return PG_HOST ? ["-h", PG_HOST, "-p", PG_PORT] : ["-p", PG_PORT];
}

function psqlEnv(): Record<string, string> {
    const e: Record<string, string> = { ...(process.env as Record<string, string>) };
    if (PG_SU_PASS) e["PGPASSWORD"] = PG_SU_PASS;
    return e;
}

async function runPsql(t_sql_file: string, t_database = "postgres", t_cwd?: string): Promise<boolean> {
    const proc = Bun.spawn(["psql", ...pgConnArgs(), "-U", PG_SUPERUSER, "-d", t_database, "-v", "ON_ERROR_STOP=1", "-f", t_sql_file], {
        stdout: "inherit",
        stderr: "inherit",
        env: psqlEnv(),
        ...(t_cwd ? { cwd: t_cwd } : {}),
    });
    const code = await proc.exited;
    return code === 0;
}

async function dbExists(t_name: string): Promise<boolean> {
    const proc = Bun.spawn(
        ["psql", ...pgConnArgs(), "-U", PG_SUPERUSER, "-d", "postgres", "-tAc", `SELECT 1 FROM pg_database WHERE datname='${t_name}'`],
        { stdout: "pipe", stderr: "pipe", env: psqlEnv() },
    );
    const text = await new Response(proc.stdout).text();
    await proc.exited;
    return text.trim() === "1";
}

// ── Dev database lifecycle ────────────────────────────────────────────────────
//
// The dev database is persistent: owned by this dev environment, created once
// and reused on every `bun run dev` (only re-initialized when --fresh wipes
// it or it does not yet exist).

/**
 * Recursively inline a SQL script: \i / \ir targets are expanded in place
 * (kept relative to their including file, matching the tree layout) and
 * every file's ${...} placeholders are substituted on the way. `seen` de-dupes
 * files pulled in from multiple branches. psql then executes one flat script,
 * so include-dir resolution quirks between psql builds cannot bite.
 */
async function buildSql(t_sql_path: string, t_seen: Set<string>): Promise<string> {
    if (t_seen.has(t_sql_path)) {
        return `-- (${t_sql_path.replace(PG_SRC, "postgres")} already inlined\n)`;
    }
    t_seen.add(t_sql_path);
    const rendered = renderConfig(await Bun.file(t_sql_path).text());
    const chunks: string[] = [`-- ================ ${t_sql_path.replace(ROOT, ".")} ================`];
    for (const line of rendered.split("\n")) {
        const m = line.match(/^\s*\\i(?:r)?\s+(\S+)\s*$/);
        if (!m) {
            chunks.push(line);
            continue;
        }
        const target = path.resolve(path.dirname(t_sql_path), m[1]);
        chunks.push(await buildSql(target, t_seen));
    }
    return chunks.join("\n");
}

/**
 * Render ${VAR} placeholders (both SQL and JSON sources use this style).
 * Injects the dev-stack credentials; unknown vars fall back to the process
 * environment (GARAGE_* keys for the Dev S3). Any placeholder that survives
 * rendering is reported so misconfigured sources fail loudly here instead of
 * at connection time ("role \"${POSTGRES_USER}\" does not exist").
 */
function renderConfig(t_raw: string): string {
    const values: Record<string, string> = {
        POSTGRES_DB: DEV_DB,
        POSTGRES_USER: APP_USER,
        POSTGRES_PASSWORD: APP_PASS,
        JWT_SECRET: JWT_SECRET,
        GARAGE_ACCESS_KEY: process.env.GARAGE_ACCESS_KEY ?? "",
        GARAGE_SECRET_KEY: process.env.GARAGE_SECRET_KEY ?? "",
    };
    const rendered = t_raw.replace(/\$\{([A-Za-z_][A-Za-z0-9_]*)\}/g, (t_match, t_name) => {
        const value = values[t_name] ?? process.env[t_name];
        return value !== undefined ? value : t_match;
    });
    const leftovers = new Set(rendered.match(/\$\{[A-Za-z_][A-Za-z0-9_]*\}/g) ?? []);
    if (leftovers.size > 0) {
        console.warn(`warning: Unresolved placeholders: ${[...leftovers].join(", ")}`);
    }
    return rendered;
}

async function initDevDatabase(): Promise<void> {
    // `--fresh`: wipe the old database first so we start from a clean slate.
    if (FRESH && (await dbExists(DEV_DB))) {
        console.log(`\n--fresh: dropping old dev database '${DEV_DB}'...\n`);
        await resetDevDatabase();
    }

    // Persistent mode: reuse if present (init.sql force-drops/recreates its
    // objects, but re-running the whole tree costs time we can skip); init
    // from source SQL otherwise. Crashed runs can only leave the DB half
    // built when CREATE DATABASE succeeded before later statements failed —
    // `--fresh` clears that in one shot.
    console.log(`\nChecking dev database '${DEV_DB}'...`);
    if (await dbExists(DEV_DB)) {
        console.log(`   Already exists — reusing (--fresh to wipe and re-init)\n`);
        return;
    }
    console.log(`   Not found — initialising from source SQL...\n`);

    // Recursively inline the SQL include tree (postgres/init.sql -> schemas,
    // views, functions, seeds -> their own \i / \ir siblings) into ONE flat
    // script, substituting ${...} placeholders at every level. Deliberately
    // NOT relying on psql \i semantics: this psql build resolves bare \i
    // against the process CWD, which breaks nested includes. A flat script
    // works on any psql build.
    const stage = await mkdtemp(path.join(tmpdir(), "sgrn-dev-"));
    STAGE_DIRS.push(stage);
    const bootstrap =
        "\\set ON_ERROR_STOP true\n" +
        (await buildSql(path.join(PG_SRC, "init.sql"), new Set())) +
        "\n" +
        (await buildSql(DEV_SEED, new Set()));

    const sql_path = path.join(stage, "bootstrap.sql");
    await writeFile(sql_path, bootstrap, "utf8");

    const ok = await runPsql(sql_path, "postgres", stage);
    await unlink(sql_path).catch(() => {});

    if (!ok) {
        console.error(`\nerror: Database initialisation failed.`);
        console.error(`    Fix the error above, then re-run bun run dev.`);
        console.error(`    (The '${DEV_DB}' database was NOT created, so next run will retry.)\n`);
        process.exit(1);
    }

    console.log(`   Dev database '${DEV_DB}' ready\n`);
}

// Drop the dev database (--fresh pre-init). `WITH (FORCE)` terminates
// lingering backend connections (PG >= 13) — needed because sgrn_datastore's
// shutdown may lag ours by a beat. In persistent mode this is never called on
// shutdown.
async function resetDevDatabase(): Promise<void> {
    console.log(`Dropping dev database '${DEV_DB}'...`);
    const proc = Bun.spawn(
        [
            "psql",
            ...pgConnArgs(),
            "-U",
            PG_SUPERUSER,
            "-d",
            "postgres",
            "-v",
            "ON_ERROR_STOP=1",
            "-c",
            `DROP DATABASE IF EXISTS ${DEV_DB} WITH (FORCE);`,
        ],
        { stdout: "inherit", stderr: "inherit", env: psqlEnv() },
    );
    const code = await proc.exited;
    if (code !== 0) {
        console.warn(`   (drop failed — '${DEV_DB}' left in place; next run will init from it)\n`);
    } else {
        console.log(`   '${DEV_DB}' dropped — next run re-initializes\n`);
    }
}

// ── Persistent dev Garage (S3) ────────────────────────────────────────────────
//
// A single-node Garage server backing upload/VFS development. PERSISTENT:
// credentials, node identity, layout and the 'sgrn-uploads' bucket live in
// ~/.sgrn/Garage/dev (override: SGRN_DEV_GARAGE_DIR) and are reused on every
// run — no per-run disk churn, stable key/bucket. First run provisions;
// later runs just boot. `--fresh` wipes the data dir and re-provisions.
// Layout mirrors documentation/datastore/storage.md and scripts/deploy.py
// provisioning. SGRN_NO_GARAGE=1 disables; SGRN_DEV_S3_PORT sets the base
// S3 port.

const NO_GARAGE = process.env.SGRN_NO_GARAGE === "1";

let garage_proc: Bun.Subprocess | null = null;
let garage_dir: string | null = null;
let garage_s3_endpoint = "http://127.0.0.1:3900"; // matches sgrn.dev.json default
// Temp staging dirs (bootstrap SQL / rendered config) wiped on shutdown.
const STAGE_DIRS: string[] = [];

// Wipe every staging dir this session created (best effort).
async function cleanStaging(): Promise<void> {
    while (STAGE_DIRS.length > 0) {
        const dir = STAGE_DIRS.pop()!;
        await rm(dir, { recursive: true, force: true }).catch(() => {});
    }
}

async function isPortFree(t_port: number): Promise<boolean> {
    try {
        const probe = Bun.listen({
            port: t_port,
            hostname: "127.0.0.1",
            socket: { data() {}, close() {}, error() {}, open() {} },
        });
        probe.stop(true);
        return true;
    } catch {
        return false;
    }
}

function garageCli(t_cfg_path: string, t_args: string[]): Promise<{ ok: boolean; out: string }> {
    return new Promise((t_resolve) => {
        const proc = Bun.spawn(["garage", "-c", t_cfg_path, ...t_args], {
            stdout: "pipe",
            stderr: "pipe",
        });
        Promise.all([new Response(proc.stdout).text(), new Response(proc.stderr).text()]).then(([t_out, t_err]) =>
            proc.exited.then((t_code) => t_resolve({ ok: t_code === 0, out: t_out + t_err })),
        );
    });
}

async function startDevGarage(): Promise<void> {
    if (NO_GARAGE) {
        console.log("Garage disabled (SGRN_NO_GARAGE=1) — uploads/VFS degraded\n");
        return;
    }
    const exe = Bun.which("garage");
    if (!exe) {
        console.error("\nerror: `garage` binary not found on PATH (need v2.x, S3-compatible object store).");
        console.error("    Install it or set SGRN_NO_GARAGE=1 to run degraded without S3.\n");
        process.exit(1);
    }

    // Find a free (s3, rpc, admin) port triple, probing upward from 3900 so
    // a concurrently running production Garage never blocks the dev stack.
    const S3_PORT = Number(process.env.SGRN_DEV_S3_PORT ?? 3900);
    let base = 0;
    for (let i = 0; i < 50; i++) {
        if (
            await Promise.all([isPortFree(S3_PORT + i), isPortFree(S3_PORT + i + 1), isPortFree(S3_PORT + i + 3)]).then((t_r) =>
                t_r.every(Boolean),
            )
        ) {
            base = i;
            break;
        }
    }
    if (base > 0) {
        console.warn(
            `warning: Default Garage ports busy — shifted to ${S3_PORT + base}/${S3_PORT + base + 1}/${S3_PORT + base + 3} (S3/RPC/admin)`,
        );
        garage_s3_endpoint = `http://127.0.0.1:${S3_PORT + base}`;
    }
    const S3P = S3_PORT + base,
        RPCP = S3P + 1,
        ADMP = S3P + 3;

    // ── Stage data dirs + config ─────────────────────────────────────────────
    // Persistent install: reuse the existing data dir and credentials every
    // run (stable node identity, key, bucket — no per-run churn). `--fresh`
    // wipes the dir and re-provisions from scratch.
    if (FRESH) {
        await rm(GARAGE_DEV_DIR, { recursive: true, force: true }).catch(() => {});
    }
    await mkdir(path.join(GARAGE_DEV_DIR, "meta"), { recursive: true });
    await mkdir(path.join(GARAGE_DEV_DIR, "data"), { recursive: true });
    garage_dir = GARAGE_DEV_DIR;

    const creds_path = path.join(GARAGE_DEV_DIR, "credentials.json");
    const existing = (await Bun.file(creds_path).exists())
        ? ((await Bun.file(creds_path).json()) as {
              accessKey: string;
              secretKey: string;
              rpcSecret: string;
              adminToken: string;
          })
        : null;

    const ACCESS = existing?.accessKey ?? randomBytes(12).toString("hex");
    const SECRET = existing?.secretKey ?? randomBytes(20).toString("hex");
    // Garage requires 32 bytes (64 hex chars) for rpc_secret/admin_token.
    const TOKEN = existing?.adminToken ?? randomBytes(32).toString("hex");
    const NODE = existing?.rpcSecret ?? randomBytes(32).toString("hex");

    const toml = `
metadata_dir = "${path.join(garage_dir, "meta")}"
data_dir     = "${path.join(garage_dir, "data")}"
db_engine = "lmdb"
replication_factor = 1
consistency_mode = "consistent"

rpc_bind_addr = "127.0.0.1:${RPCP}"
rpc_public_addr = "127.0.0.1:${RPCP}"
rpc_secret = "${NODE}"
bootstrap_peers = []

[s3_api]
s3_region = "us-east-1"
api_bind_addr = "127.0.0.1:${S3P}"

[admin]
api_bind_addr = "127.0.0.1:${ADMP}"
admin_token = "${TOKEN}"
`;
    const cfg_path = path.join(garage_dir, "garage.toml");
    await writeFile(cfg_path, toml, "utf8");

    // ── Start server + wait for admin /health ─────────────────────────────────
    console.log(`garage (persistent, S3 :${S3P}, admin :${ADMP})`);
    console.log(`   binary : ${exe}`);
    console.log(`   data   : ${garage_dir}${existing ? " (existing install)" : ""}\n`);

    garage_proc = Bun.spawn([exe, "-c", cfg_path, "server"], { stdout: "inherit", stderr: "inherit" });

    let healthy = false;
    for (let i = 0; i < 40; i++) {
        await Bun.sleep(250);
        if (garage_proc.exitCode !== null) break;
        try {
            // Any HTTP answer means the admin listener is up. Note: /health
            // reports 500 ("Quorum not available") until the layout is
            // applied — which happens right after this — so do NOT gate on 200.
            const res = await fetch(`http://127.0.0.1:${ADMP}/health`, { signal: AbortSignal.timeout(1000) });
            if (res.status > 0) {
                healthy = true;
                break;
            }
        } catch {
            /* not up yet */
        }
    }
    if (!healthy) {
        console.error("\nerror: Garage did not become healthy (admin /health) — aborting dev stack.\n");
        if (garage_proc.exitCode !== null) {
            console.error("    The garage process itself exited. If the log mentions a lock 'already in");
            console.error("    use', another instance is holding the data dir — stop it and re-run.\n");
        }
        garage_proc.kill();
        process.exit(1);
    }

    // ── Single-node layout + key/bucket provisioning ─────────────────────────
    // `node id` prints "<full-id>@<rpc-addr>" (status only shows short ids);
    // layout assign needs the full id. Skipped when credentials.json already
    // exists: layout/key/bucket persist in the data dir, so only a fresh
    // install needs provisioning. The file is written AFTER all steps
    // succeed so a crashed first run simply retries next time.
    if (existing) {
        console.log("   reusing existing layout/key/bucket (credentials.json)\n");
    } else {
        const id = await garageCli(cfg_path, ["node", "id"]).then((t_r) => t_r.out.trim().split(/\s+/)[0].split("@")[0]);
        const steps: Array<[string, string[]]> = [
            ["layout assign", ["layout", "assign", "-z", "dc1", "-c", "10G", id]],
            ["layout apply", ["layout", "apply", "--version", "1"]],
            ["key import", ["key", "import", ACCESS, SECRET, "-n", "sgrn-dev-datastore", "--yes"]],
            ["bucket create", ["bucket", "create", "sgrn-uploads"]],
            ["bucket allow", ["bucket", "allow", "--read", "--write", "--owner", "sgrn-uploads", "--key", "sgrn-dev-datastore"]],
        ];
        for (const [label, args] of steps) {
            const r = await garageCli(cfg_path, args);
            if (!r.ok) {
                console.error(`\nerror: garage ${label} failed:\n    ${r.out.trim().split("\n").join("\n    ")}\n`);
                garage_proc.kill();
                process.exit(1);
            }
        }
        await writeFile(
            creds_path,
            JSON.stringify({ accessKey: ACCESS, secretKey: SECRET, rpcSecret: NODE, adminToken: TOKEN }, null, 2),
            "utf8",
        );
    }

    // Publish credentials for the rendered datastore config (renderConfig
    // falls back to process.env for GARAGE_*).
    process.env.GARAGE_ACCESS_KEY = ACCESS;
    process.env.GARAGE_SECRET_KEY = SECRET;
    console.log(`   healthy — bucket 'sgrn-uploads' ready (access key ${ACCESS.slice(0, 6)}…)\n`);
}

// Stop the persistent dev Garage (data dir preserved across runs).
async function stopDevGarage(): Promise<void> {
    garage_proc?.kill();
    garage_proc = null;
    if (garage_dir) {
        console.log(`garage stopped — persistent data kept at ${garage_dir} (--fresh to wipe)\n`);
        garage_dir = null;
    }
}

// ── Run DB init ───────────────────────────────────────────────────────────────
await initDevDatabase();

// ── Start dev Garage (S3) ─────────────────────────────────────────────────────
// Must precede the config render: it publishes GARAGE_ACCESS_KEY/SECRET via
// process.env, which renderConfig() picks up.
await startDevGarage();

// ── Backend config: render ${...} placeholders into a staging copy ───────────
// The binary does NOT expand ${VAR} in gateway-style configs (evidenced by
// 'FATAL: role "${POSTGRES_USER}" does not exist'), so env injection alone is
// insufficient. Render the JSON here and hand the staged copy to the binary.
{
    const raw = await Bun.file(DEV_CONFIG).text();
    let rendered = renderConfig(raw);
    // Dev Garage lives on shifted ports — retarget the endpoint.
    if (rendered.includes("http://127.0.0.1:3900") && garage_s3_endpoint !== "http://127.0.0.1:3900") {
        rendered = rendered.replaceAll("http://127.0.0.1:3900", garage_s3_endpoint);
    }
    // Port pre-flight: never die on 'Address already in use'. A stale dev
    // instance (or anything else) owning DEV_PORT bumps us to a free port.
    // The rendered config listens there, and SGRN_DEV_PORT is exported so the
    // spawned Vite proxy (vite.config.ts) targets the same port.
    let port = Number(DEV_PORT);
    for (let i = 0; i < 10 && !(await isPortFree(port)); i++) port++;
    if (port !== Number(DEV_PORT)) {
        console.warn(`warning: Port ${DEV_PORT} busy — datastore moved to :${port} (Vite proxy follows)`);
        process.env.SGRN_DEV_PORT = String(port);
    }
    if (port !== 5001) {
        const cfg = JSON.parse(rendered);
        cfg.listeners = cfg.listeners ?? [];
        if (cfg.listeners.length > 0) cfg.listeners[0].port = port;
        rendered = JSON.stringify(cfg, null, 2);
    }
    const cfg_stage = await mkdtemp(path.join(tmpdir(), "sgrn-dev-"));
    STAGE_DIRS.push(cfg_stage);
    var RENDERED_CONFIG = path.join(cfg_stage, "sgrn.dev.rendered.json");
    await writeFile(RENDERED_CONFIG, rendered, "utf8");
}

// ── Backend env (same values as the rendered config, for code paths that
// -- read the environment directly) ───────────────────────────────────────────
const backend_env: Record<string, string> = {
    ...(process.env as Record<string, string>),
    POSTGRES_DB: DEV_DB,
    POSTGRES_USER: APP_USER,
    POSTGRES_PASSWORD: APP_PASS,
    JWT_SECRET: JWT_SECRET,
};

// ── Launch backend ────────────────────────────────────────────────────────────
console.log(`sgrn_datastore  (dev port ${DEV_PORT}, db=${DEV_DB})`);
console.log(`   binary : ${BINARY}`);
console.log(`   config : ${DEV_CONFIG}`);
console.log(`   staged : ${RENDERED_CONFIG}\n`);

const backend = Bun.spawn([BINARY, RENDERED_CONFIG], {
    stdout: "inherit",
    stderr: "inherit",
    env: backend_env,
});

await Bun.sleep(1500);

if (backend.exitCode !== null) {
    console.error(`\nerror: sgrn_datastore exited immediately (code ${backend.exitCode}).`);
    console.error(`    Check the config or run the binary manually to see the error.\n`);
    await stopDevGarage();
    await cleanStaging();
    process.exit(1);
}

// ── Launch Vite ───────────────────────────────────────────────────────────────
console.log(`Vite dev server → http://localhost:5173  (proxying /api → :${DEV_PORT})\n`);

const vite = Bun.spawn(["bun", "x", "vite"], {
    cwd: import.meta.dir,
    stdout: "inherit",
    stderr: "inherit",
    env: { ...(process.env as Record<string, string>) },
});

// ── Cleanup ───────────────────────────────────────────────────────────────────
let shutting_down = false;
async function shutdown() {
    if (shutting_down) return;
    shutting_down = true;
    console.log("\nShutting down dev stack…");
    vite.kill();
    backend.kill();
    await stopDevGarage();
    await cleanStaging();
    process.exit(0);
}

process.on("SIGINT", () => void shutdown());
process.on("SIGTERM", () => void shutdown());

await vite.exited;
backend.kill();
await stopDevGarage();
await cleanStaging();
process.exit(0);
