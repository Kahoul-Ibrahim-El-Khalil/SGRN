// =============================================================================
// hil_harness_suite.as — Automated HIL Verification & Test Harness Suite
//
// Uses s7shell's harness primitives (runTest, waitUntil, assert, assertNear,
// assertEq, exit) together with inline canonical snake_case SCL, S7Server,
// S7Client, Gateway HTTP REST, HttpClient, and async Timers to validate a
// full end-to-end closed loop with real process exit codes for CI.
//
// Run:
//   s7shell sgrn/lib/s7shell/simulations/hil_harness_suite.as
//   s7shell sgrn/lib/s7shell/simulations/hil_harness_suite.as -- 1103 8083
// =============================================================================

const string kHarnessSchema = """
DATA_BLOCK "PlantLoop" DB1
VERSION : 0.1
VAR
    heater_on   : Bool;
    temperature : Real #UNIT("°C");
    setpoint    : Real #UNIT("°C");
    cycles      : DInt;
END_VAR
BEGIN
END_DATA_BLOCK
""";

PlcRuntime@ g_rt = PlcRuntime(kHarnessSchema);
Gateway@ g_gw;
S7Server@ g_s7;
uint16 g_gwPort = 8083;
uint16 g_s7Port = 1103;

void loopStep() {
    double t = PlantLoop.temperature;
    double sp = PlantLoop.setpoint;
    bool heat = (t < sp - 0.5);
    PlantLoop.heater_on = heat;
    PlantLoop.temperature = float(t + (heat ? 1.2 : -0.4));
    PlantLoop.cycles = PlantLoop.cycles + 1;
}

bool reachedSetpoint() {
    return double(PlantLoop.temperature) >= 45.0;
}

void testThermalLoopAndTimers() {
    PlantLoop.temperature = 25.0f;
    PlantLoop.setpoint = 60.0f;
    PlantLoop.cycles = 0;

    Timer@ ticker = setInterval(@loopStep, 25);
    bool ok = waitUntil(@reachedSetpoint, 3000, 20);
    ticker.stop();

    assertTrue(ok, "thermal loop did not reach 45C within timeout");
    assert(PlantLoop.cycles >= 15, "expected at least 15 cycles");
    assertNear(double(PlantLoop.setpoint), 60.0, 0.001, "setpoint drifted");
}

void testHttpRestRoundTrip() {
    HttpClient@ http = HttpClient("http://127.0.0.1:" + g_gwPort);
    http.setTimeout(2000);

    HttpResponse@ res = http.post("/data/PlantLoop", "{\"setpoint\": 75.5}");
    assertEq(res.status(), 200, "HTTP POST /data/PlantLoop");
    assertNear(double(PlantLoop.setpoint), 75.5, 0.01, "REST write did not reach twin");

    HttpResponse@ getRes = http.get("/data/PlantLoop");
    assertTrue(getRes.ok(), "HTTP GET /data/PlantLoop");
}

void testLowLevelRawAreaSafety() {
    S7Area@ q = g_rt.area(Area_Q);
    q.put(0, {0x00, 0x00, 0x00, 0x00});
    assertTrue(q.lastOpOk(), q.lastOpError());

    q.put(0, 0xA55A);
    assertTrue(q.lastOpOk(), q.lastOpError());
    assertEq(q.get(0, 2).hex(), "A5 5A", "big-endian raw area write mismatch");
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

void main() {
    if (argCount() >= 1)
        g_s7Port = uint16(parseDec(arg(0), 1103));
    if (argCount() >= 2)
        g_gwPort = uint16(parseDec(arg(1), 8083));

    @g_s7 = S7Server(g_rt, "127.0.0.1", g_s7Port);
    assertTrue(g_s7.start(), "failed to start S7Server");

    @g_gw = Gateway(g_rt);
    g_gw.start("127.0.0.1", g_gwPort);
    assertTrue(g_gw.isRunning(), "failed to start Gateway");

    runTest("thermal_loop_and_timers", @testThermalLoopAndTimers);
    runTest("http_rest_round_trip", @testHttpRestRoundTrip);
    runTest("low_level_raw_area_safety", @testLowLevelRawAreaSafety);

    stopAllTimers();
    g_gw.stop();
    g_s7.stop();
}
