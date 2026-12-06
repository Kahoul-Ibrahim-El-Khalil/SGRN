// =============================================================================
// live_reactor_hil.as — Single-File Inline-Schema Real-Time Reactor HIL Twin
//
// Demonstrates:
//   - Inline SCL schema in a heredoc + pre-scanner strongly-typed global DBs
//   - Real-time 20 Hz physics loop via setInterval() manipulating typed fields
//   - Local S7Server (for PLC / TIA / S7Client connections) + unified Gateway
//     (HTTP REST + WebSocket deltas + embedded Web Dashboard)
//   - Optional TLS on Gateway when EDGE_TLS_CERT / EDGE_TLS_KEY are exported
//   - Persistence binary WAL recording
//
// Run:
//   s7shell sgrn/lib/s7shell/simulations/live_reactor_hil.as
//   EDGE_DURATION_MS=30000 S7_PORT=1102 GW_PORT=8080 s7shell ...
// =============================================================================

const string kReactorSchema = """
DATA_BLOCK "ReactorDB" DB1
VERSION : 0.1
VAR
    heater_on              : Bool;
    pump_running           : Bool;
    high_temperature_alarm : Bool;
    temperature            : Real #UNIT("°C");
    setpoint               : Real #UNIT("°C");
    pressure               : Real #UNIT("bar");
    coolant_flow           : Real #UNIT("L/min");
    step_count             : DInt;
END_VAR
BEGIN
END_DATA_BLOCK

DATA_BLOCK "OperatorCmd" DB2
VERSION : 0.1
VAR
    manual_override    : Bool;
    cmd_heater         : Bool;
    cmd_pump           : Bool;
    target_temperature : Real #UNIT("°C");
END_VAR
BEGIN
END_DATA_BLOCK
""";

// Single-line constructor at global scope enables SchemaVM pre-scanner to
// inject strongly-typed `ReactorDB` and `OperatorCmd` globals.
PlcRuntime@ g_rt = PlcRuntime(kReactorSchema);

Gateway@ g_gw;
int64 g_lastMs = 0;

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

void physicsStep() {
    int64 now = now_ms();
    double dt = double(now - g_lastMs) / 1000.0;
    if (dt <= 0.0 || dt > 1.0)
        dt = 0.05;
    g_lastMs = now;

    // 1. Read northbound/S7 operator commands using strongly-typed fields
    bool manual = OperatorCmd.manual_override;
    double sp   = clamp(double(OperatorCmd.target_temperature), 20.0, 250.0);
    ReactorDB.setpoint = float(sp);

    double temp = ReactorDB.temperature;
    bool heater = manual ? OperatorCmd.cmd_heater : (temp < sp - 0.5);
    bool pump   = manual ? OperatorCmd.cmd_pump   : (temp > 45.0);

    // 2. First-order thermal & hydraulic dynamics
    double flow        = pump ? (24.0 + 0.15 * (temp - 20.0)) : 0.0;
    double heatPower   = heater ? 6.5 : 0.0;
    double cooling     = pump ? (temp - 24.0) * 0.14 : (temp - 22.0) * 0.03;
    double nextTemp    = clamp(temp + (heatPower - cooling) * dt, 18.0, 280.0);
    double pressure    = 1.013 + (nextTemp - 20.0) * 0.042 + (pump ? 0.35 : 0.0);

    // 3. Write strongly-typed fields -> auto-broadcasts WS deltas + updates S7/HTTP
    ReactorDB.heater_on              = heater;
    ReactorDB.pump_running           = pump;
    ReactorDB.high_temperature_alarm = (nextTemp >= 195.0);
    ReactorDB.temperature            = float(nextTemp);
    ReactorDB.pressure               = float(pressure);
    ReactorDB.coolant_flow           = float(flow);
    ReactorDB.step_count             = ReactorDB.step_count + 1;
}

void statusTick() {
    print("[ReactorHIL] step=" + ReactorDB.step_count
        + " T=" + ReactorDB.temperature + "C (SP=" + ReactorDB.setpoint + "C)"
        + " P=" + ReactorDB.pressure + "bar"
        + " heater=" + ReactorDB.heater_on
        + " alarm=" + ReactorDB.high_temperature_alarm);
}

void main() {
    // Seed initial process state
    OperatorCmd.manual_override    = false;
    OperatorCmd.cmd_heater         = false;
    OperatorCmd.cmd_pump           = true;
    OperatorCmd.target_temperature = 145.0f;

    ReactorDB.temperature          = 25.0f;
    ReactorDB.setpoint             = 145.0f;
    ReactorDB.pressure             = 1.013f;
    ReactorDB.coolant_flow         = 0.0f;
    ReactorDB.step_count           = 0;

    int s7_port = parseDec(getEnv("S7_PORT"), 1102);
    int gw_port = parseDec(getEnv("GW_PORT"), 8080);
    int run_ms  = parseDec(getEnv("EDGE_DURATION_MS"), 12000);

    S7Server@ s7 = S7Server(g_rt, "0.0.0.0", uint16(s7_port));
    s7.start();

    @g_gw = Gateway(g_rt);
    string cert = getEnv("EDGE_TLS_CERT");
    string key  = getEnv("EDGE_TLS_KEY");
    if (cert != "" && key != "")
        g_gw.setTls(cert, key);
    g_gw.start("0.0.0.0", uint16(gw_port));

    Persistence@ pers = Persistence(g_rt, "./datasets/reactor_hil/");
    pers.configure("./datasets/reactor_hil/", "binary", "changes_with_timestamp");
    pers.start();

    g_lastMs = now_ms();
    Timer@ phys = setInterval(@physicsStep, 50);  // 20 Hz closed-loop dynamics
    Timer@ log  = setInterval(@statusTick, 1000); // 1 Hz console summary

    print("[ReactorHIL] Running for " + run_ms + "ms — try POST /data/OperatorCmd {\"target_temperature\": 210.0}");
    sleep(run_ms);

    stopAllTimers();
    pers.flush();
    pers.stop();
    g_gw.stop();
    s7.stop();
}
