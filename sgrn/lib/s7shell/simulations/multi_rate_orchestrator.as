// =============================================================================
// multi_rate_orchestrator.as — Multi-Rate Production Line + Fault Scheduling
//
// Reuses sgrn/lib/s7shell/simulations/schema.scl with async multi-rate timers:
//   - 40 ms loop: updates DbTelemetry.Motor1, Motor2, Pump1 strongly-typed structs
//   - One-shot setTimeout(4000): injects bearing degradation fault on Motor1
//   - One-shot setTimeout(8000): clears fault and restores Motor1 health
//   - 1000 ms loop: logs fleet health & broadcasts Gateway snapshot
//
// Run:
//   s7shell sgrn/lib/s7shell/simulations/multi_rate_orchestrator.as
// =============================================================================

PlcRuntime@ g_rt = PlcRuntime("sgrn/lib/s7shell/simulations/schema.scl");
Gateway@ g_gw;
bool g_bearingFault = false;
double g_healthM1 = 98.0;

void updateMotor(UdtMotorState@ m, double ratedRpm, double phaseOffset, bool degraded) {
    double t = double(now_ms()) / 1000.0;
    double ripple = 0.92 + 0.08 * sin(t * 2.1 + phaseOffset);
    m.Running     = !g_bearingFault || !degraded || (g_healthM1 > 30.0);
    m.Fault       = degraded && (g_healthM1 < 40.0);
    m.SpeedRPM    = m.Running ? float(ratedRpm * ripple) : 0.0f;
    m.CurrentAmps = m.Running ? float(10.5 * ripple + (degraded ? 4.2 : 0.0)) : 0.0f;
    m.TorqueNm    = m.Running ? float(72.0 * ripple) : 0.0f;

    m.Bearing.VibrationX    = float(degraded ? 8.4 : 0.35 + 0.08 * sin(t * 5.0));
    m.Bearing.VibrationY    = float(degraded ? 7.9 : 0.32 + 0.08 * cos(t * 4.7));
    m.Bearing.Temperature   = float(degraded ? 94.5 : 52.0 + 1.5 * sin(t));
    m.Bearing.AcousticNoise = float(degraded ? 88.0 : 58.0);
    m.Bearing.HealthScore   = float(degraded ? g_healthM1 : 99.0);
}

void fastLoop() {
    if (g_bearingFault && g_healthM1 > 20.0)
        g_healthM1 -= 1.5;
    else if (!g_bearingFault && g_healthM1 < 98.0)
        g_healthM1 += 2.0;

    DbTelemetry.LineActive  = true;
    DbTelemetry.SystemFault = (g_healthM1 < 40.0);
    DbTelemetry.TickCount   = DbTelemetry.TickCount + 1;

    updateMotor(DbTelemetry.Motor1, 1450.0, 0.0, g_bearingFault);
    updateMotor(DbTelemetry.Motor2, 1460.0, 2.1, false);
    updateMotor(DbTelemetry.Pump1,   960.0, 4.2, false);
}

void slowTelemetry() {
    print("[MultiRate] tick=" + DbTelemetry.TickCount
        + " M1_RPM=" + DbTelemetry.Motor1.SpeedRPM
        + " M1_Health=" + DbTelemetry.Motor1.Bearing.HealthScore
        + " SysFault=" + DbTelemetry.SystemFault);
    if (g_gw !is null && g_gw.isRunning())
        g_gw.broadcast();
}

void injectBearingFault() {
    print("[MultiRate] >>> Injecting Motor1 bearing fault!");
    g_bearingFault = true;
}

void clearFault() {
    print("[MultiRate] >>> Clearing Motor1 bearing fault (maintenance complete).");
    g_bearingFault = false;
}

void main() {
    DbTelemetry.TickCount = 0;

    @g_gw = Gateway(g_rt);
    g_gw.start("0.0.0.0", 8081);

    Timer@ tFast   = setInterval(@fastLoop, 40);      // 25 Hz physics
    Timer@ tReport = setInterval(@slowTelemetry, 1000);
    setTimeout(@injectBearingFault, 3000);
    setTimeout(@clearFault, 6500);

    sleep(9500);

    stopAllTimers();
    g_gw.stop();
}
