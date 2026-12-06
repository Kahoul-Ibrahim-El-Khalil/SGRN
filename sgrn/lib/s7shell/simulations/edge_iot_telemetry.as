// =============================================================================
// edge_iot_telemetry.as — Autonomous Edge IoT Agent (HTTP + Datastore + TLS)
//
// Demonstrates an autonomous connectivity script keeping gateway and s7shell
// architecturally separate while covering full IoT runtime duties:
//   - Inline SCL TankFarm schema -> strong typing on TankFarm
//   - Periodic process simulation with setInterval()
//   - Persistence WAL writer (compressed binary chunks under ./edge_wal/)
//   - Self-verifying outbound HTTP/HTTPS telemetry probe via HttpClient
//     (talks to local Gateway or external WEBHOOK_URL if set)
//   - Cloud WAL sync via DatastoreClient.syncDir() when DS_URL/DS_PUB/DS_PRIV
//     environment variables are provided
//
// Run:
//   s7shell sgrn/lib/s7shell/simulations/edge_iot_telemetry.as
//   WEBHOOK_URL=https://hooks.example.com WEBHOOK_TOKEN=tok s7shell ...
//   DS_URL=https://ds.example.com DS_PUB=... DS_PRIV=... s7shell ...
// =============================================================================

const string kTankSchema = """
DATA_BLOCK "TankFarm" DB1
VERSION : 0.1
VAR
    intake_valve_open : Bool;
    drain_pump_on     : Bool;
    overflow_alarm    : Bool;
    level             : Real #UNIT("m");
    inflow_rate       : Real #UNIT("L/s");
    outflow_rate      : Real #UNIT("L/s");
    net_flux          : Real #UNIT("L/s");
    cycle_count       : DInt;
END_VAR
BEGIN
END_DATA_BLOCK
""";

PlcRuntime@ g_rt = PlcRuntime(kTankSchema);

HttpClient@ g_localProbe;
HttpClient@ g_webhook;
DatastoreClient@ g_ds;
bool g_hasWebhook = false;
bool g_hasDatastore = false;
string g_walDir = "./datasets/edge_iot_wal/";

double clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

int parseDec(const string &in s, int fallback) {
    if (s.length() == 0)
        return fallback;
    int val = 0;
    for (uint i = 0; i < s.length(); ++i) {
        uint8 c = s[i];
        if (c < 48 || c > 57)
            return fallback;
        val = val * 10 + int(c - 48);
    }
    return val;
}

void sampleTank() {
    double lvl = TankFarm.level;

    // Hysteresis level controller
    bool intake = (lvl < 2.5) ? true  : ((lvl > 8.5) ? false : TankFarm.intake_valve_open);
    bool drain  = (lvl > 7.0) ? true  : ((lvl < 3.0) ? false : TankFarm.drain_pump_on);

    double inflow  = intake ? (1.4 + 0.25 * sin(double(now_ms()) / 1500.0)) : 0.0;
    double outflow = drain  ? 1.65 : 0.05;
    double flux    = inflow - outflow;
    double nextLvl = clamp(lvl + flux * 0.2, 0.0, 10.0);

    TankFarm.intake_valve_open = intake;
    TankFarm.drain_pump_on     = drain;
    TankFarm.overflow_alarm    = (nextLvl >= 9.0);
    TankFarm.level             = float(nextLvl);
    TankFarm.inflow_rate       = float(inflow);
    TankFarm.outflow_rate      = float(outflow);
    TankFarm.net_flux          = float(flux);
    TankFarm.cycle_count       = TankFarm.cycle_count + 1;
}

void pushTelemetry() {
    // 1. Outbound GET against local Gateway REST endpoint
    HttpResponse@ health = g_localProbe.get("/data/TankFarm");
    if (health.ok()) {
        print("[EdgeIoT] REST snapshot OK (" + health.body().length() + " bytes) cycle=" + TankFarm.cycle_count);
    } else {
        print("[EdgeIoT] Local probe failed: status=" + health.status() + " err=" + health.error());
    }

    // 2. Push webhook alert payload when configured
    if (g_hasWebhook) {
        string payload = "{\"cycle\":" + TankFarm.cycle_count
            + ",\"level\":" + TankFarm.level
            + ",\"overflow\":" + (TankFarm.overflow_alarm ? "true" : "false") + "}";
        HttpResponse@ res = g_webhook.post("/ingest", payload);
        if (!res.ok())
            print("[EdgeIoT] Webhook error: status=" + res.status() + " err=" + res.error());
    }
}

void syncCloudWal() {
    if (!g_hasDatastore)
        return;
    int synced = g_ds.syncDir(g_walDir + "state", "/edge-tankfarm/wal");
    if (synced >= 0)
        print("[EdgeIoT] Datastore synced " + synced + " WAL file(s)");
    else
        print("[EdgeIoT] Datastore sync error: " + g_ds.lastError());
}

void main() {
    TankFarm.intake_valve_open = true;
    TankFarm.drain_pump_on     = false;
    TankFarm.level             = 4.2f;
    TankFarm.cycle_count       = 0;

    uint16 port = uint16(parseDec(getEnv("GW_PORT"), 8090));

    // Local WAL Persistence
    Persistence@ pers = Persistence(g_rt, g_walDir);
    pers.configure(g_walDir, "binary", "changes_with_timestamp");
    pers.start();

    // Northbound Gateway (HTTP/WS + optional TLS)
    Gateway@ gw = Gateway(g_rt);
    string cert = getEnv("EDGE_TLS_CERT");
    string key  = getEnv("EDGE_TLS_KEY");
    bool useTls = (cert != "" && key != "");
    if (useTls)
        gw.setTls(cert, key);
    gw.start("0.0.0.0", port);

    // Local REST probe using HttpClient
    string scheme = useTls ? "https" : "http";
    @g_localProbe = HttpClient(scheme + "://127.0.0.1:" + port);
    g_localProbe.setTimeout(2000);
    if (useTls)
        g_localProbe.setVerifyTls(false);

    // Optional external HTTPS webhook
    string hookUrl = getEnv("WEBHOOK_URL");
    if (hookUrl != "") {
        @g_webhook = HttpClient(hookUrl);
        string tok = getEnv("WEBHOOK_TOKEN");
        if (tok != "")
            g_webhook.setBearer(tok);
        g_webhook.setTimeout(3000);
        g_hasWebhook = true;
    }

    // Optional SGRN Datastore cloud sync
    string dsUrl  = getEnv("DS_URL");
    string dsPub  = getEnv("DS_PUB");
    string dsPriv = getEnv("DS_PRIV");
    if (dsUrl != "" && dsPub != "" && dsPriv != "") {
        @g_ds = DatastoreClient(dsUrl, dsPub, dsPriv);
        if (g_ds.connect())
            g_hasDatastore = true;
        else
            print("[EdgeIoT] Datastore connect failed: " + g_ds.lastError());
    }

    Timer@ physTimer  = setInterval(@sampleTank, 200);   // 5 Hz process loop
    Timer@ pushTimer  = setInterval(@pushTelemetry, 1000);
    Timer@ cloudTimer = setInterval(@syncCloudWal, 3000);

    int run_ms = parseDec(getEnv("EDGE_DURATION_MS"), 6000);

    sleep(run_ms);

    stopAllTimers();
    pers.flush();
    syncCloudWal();
    pers.stop();
    gw.stop();
}
