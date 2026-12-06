// =============================================================================
// raw_io_safety_interlock.as — Low-Level S7Area / DataBlock Bit & Hex Safety Loop
//
// Demonstrates combining high-level typed SCL DataBlocks with low-level raw byte/
// bit inspection and overflow-safe binary writes via S7Area & DataBlock:
//   - Inline SCL + discrete I/Q/M tags
//   - Raw multi-radix writes: db.put(off, 0xABCD), db.put(off, 0b10101010),
//     and explicit byte-array writes db.put(off, {0xDE, 0xAD, 0xBE, 0xEF})
//   - Live hex view via get(offset, size).dump()
//   - Periodic safety-interlock scan reading I0.x discrete inputs into Q0.x outputs
//
// Run:
//   s7shell sgrn/lib/s7shell/simulations/raw_io_safety_interlock.as
// =============================================================================

const string kSafetySchema = """
DATA_BLOCK "SafetyFrame" DB10
VERSION : 0.1
VAR
    header_word    : Word;
    seq_counter    : DWord;
    e_stop_tripped : Bool;
    guard_closed   : Bool;
    permit_mask    : Byte;
END_VAR
BEGIN
END_DATA_BLOCK
""";

PlcRuntime@ g_rt = PlcRuntime(kSafetySchema);
uint32 g_seq = 0;

void safetyScan() {
    ++g_seq;

    // 1. Read discrete inputs via fluent S7Area view (IB0..IB3)
    S7Area@ inputs  = g_rt.area(Area_I);
    S7Area@ outputs = g_rt.area("Q");
    DataBlock@ db10 = g_rt.db(10);

    // Toggle simulated E-Stop fault at cycle 3 and clear at cycle 6
    if (g_seq == 3)
        inputs.put(0, 0b00000011); // bit0=EStopActive, bit1=GuardOpen
    else if (g_seq == 6)
        inputs.put(0, 0b00000000);

    // Fetch raw input bytes and read hex string representation
    string inHex = inputs.get(0, 2).hex();

    // Update strongly-typed SafetyFrame fields from discrete bit state
    bool eStop = (g_seq >= 3 && g_seq < 6);
    SafetyFrame.e_stop_tripped = eStop;
    SafetyFrame.guard_closed   = !eStop;
    SafetyFrame.seq_counter    = g_seq;

    // Safe numeric / byte-array writes into Q and DB10
    if (eStop) {
        outputs.put(0, 0x0000); // de-energize outputs
        db10.put(0, {0xFA, 0x17});
    } else {
        outputs.put(0, 0b10101010); // permissive pattern
        db10.put(0, 0xA55A);
    }

    print("=== Cycle " + g_seq + " (I[0..1]=" + inHex + ", e_stop=" + SafetyFrame.e_stop_tripped + ") ===");
    print("DB10[0..11] hex:\n" + db10.dump(0, 12).toString());
    print("Area Q[0..3] hex:\n" + outputs.get(0, 4).dump().toString());
}

void main() {
    S7Area@ inputs  = g_rt.area(Area_I);
    S7Area@ outputs = g_rt.area(Area_Q);
    DataBlock@ db10 = g_rt.db(10);

    // Initialize raw buffers cleanly using explicit byte array & multi-radix put()
    inputs.put(0, {0x00, 0x00});
    outputs.put(0, {0x00, 0x00, 0x00, 0x00});
    db10.put(0, 0xA55A);

    Timer@ scan = setInterval(@safetyScan, 400);
    sleep(3000);

    stopAllTimers();
    print("[SafetyInterlock] Final SafetyFrame JSON: " + g_rt.getJson(10));
}
