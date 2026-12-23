// Local development policy for PC-01. Keep the listener bound to localhost.
void setup() {
    http().allow();
    ws().allow();
}
