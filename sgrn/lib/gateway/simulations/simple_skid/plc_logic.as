// plc_logic.as — Simple Tank & Pump Skid Logic

PlcRuntime@ plc = PlcRuntime("schema.scl");
const string GATEWAY_WS_URL = "ws://127.0.0.1:8000/ws";
GatewaySync@ sync = null;

float level = 30.0f;
float temp = 22.0f;
bool pump_on = true;
bool heater_on = false;

void main() {
    print("[simple_skid] Starting Tank Skid simulation loop...");

    @sync = GatewaySync(plc);
    sync.useBinary(true);
    sync.publishOnDirty(true);
    if (!sync.connect(GATEWAY_WS_URL)) {
        print("[simple_skid] Gateway connection failed: " + sync.lastError());
        return;
    }
    print("[simple_skid] Connected to Gateway at " + GATEWAY_WS_URL);
    
    while (true) {
        if (pump_on) {
            level += 0.5f;
            if (level >= 90.0f) {
                pump_on = false;
                heater_on = true;
            }
        } else {
            level -= 0.8f;
            if (level <= 20.0f) {
                pump_on = true;
                heater_on = false;
            }
        }
        
        if (heater_on) {
            temp += 0.3f;
        } else if (temp > 22.0f) {
            temp -= 0.1f;
        }

        TankSkid.tank_level = level;
        TankSkid.fluid_temp = temp;
        TankSkid.pump_running = pump_on;
        TankSkid.heater_on = heater_on;
        TankSkid.put();
        
        sleep(100);
    }
}
