// security.as — Permissive security policy for simple_skid
void setup() {
    http().allow();
    ws().allow();
}
