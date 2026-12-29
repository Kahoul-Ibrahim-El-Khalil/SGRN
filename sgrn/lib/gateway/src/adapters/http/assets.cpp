/*sgrn/gateway/adapters/http/assets.cpp*/
#include <sgrn/gateway/adapters/http.hpp>

#include <atomic>
#include <string>

namespace sgrn::gateway::adapters
{

namespace
{
std::atomic<HttpAdapter::WebAssetsRegistrar> g_web_assets_registrar{nullptr};

static const std::string kEndpointsMessage = R"({
  "endpoints": [
    {"path":"/",                                    "method":"GET",  "description":"Web dashboard (replay variant on replay gateways; full gateway dashboard otherwise)."},
    {"path":"/registry/types",                      "method":"GET",  "description":"S7 type dictionary."},
    {"path":"/registry",                            "method":"GET",  "description":"Raw S7 memory layout and semantic mapping."},
    {"path":"/data/",                               "method":"GET",  "description":"Full Digital Twin state as nested JSON (semantic)."},
    {"path":"/data/<path>",                         "method":"GET",  "description":"Specific DB or field (e.g. /data/Mixer/speed) — schema-aware."},
    {"path":"/data/<path>/<N>",                     "method":"GET",  "description":"Single array element by zero-based index (e.g. /data/DB2/temperatures/2) — semantic."},
    {"path":"/data/<path>",                         "method":"POST", "description":"JSON write to a field or subtree (partial merge, atomic). Missing fields unchanged."},
    {"path":"/data/<path>/<N>",                     "method":"POST", "description":"Scalar write to a single array element by index (e.g. POST /data/DB2/temperatures/2 body=42.0)."},
    {"path":"/data/<path>",                         "method":"PUT",  "description":"Full replacement of field with JSON value."},
    {"path":"/memory/db/<db>/offset/<o>/size/<s>", "method":"GET",   "description":"Raw binary read from single DB. Response: application/octet-stream (raw bytes). S7 semantics."},
    {"path":"/memory/db/<db>/offset/<o>/size/<s>", "method":"PUT",   "description":"Raw binary write to single DB (atomic). Request+Response: application/octet-stream (raw bytes). Single DB enforces C++ struct casting."},
    {"path":"/memory/batch",                        "method":"PUT",  "description":"Atomic batch raw write (multiple DBs). Request/Response: JSON array [{db,offset,size,data:\"base64url\"}...]. All-or-nothing semantics (one lock per unique DB)."},
    {"path":"/ws",                                  "method":"WS",   "description":"WebSocket live stream — same port as HTTP. DeltaSnapshot frames, subscribe/unsubscribe commands."},
    {"path":"/connections",                         "method":"GET",  "description":"Active/recent south and north connections."},
    {"path":"/db/history",                          "method":"GET",  "description":"Full historical database as JSON."},
    {"path":"/db/sessions",                         "method":"GET",  "description":"Active and recent client sessions."},
    {"path":"/db/logs",                             "method":"GET",  "description":"Most recent system logs."},
    {"path":"/replay/status",                       "method":"GET",  "description":"Replay pacing status {speed,paused,unpaced,frames,ts}. 404 when not a replay gateway."},
    {"path":"/replay/speed",                        "method":"POST", "description":"Set replay speed {\"speed\": <number>|\"unpaced\"} (sim-sec per wall-sec)."},
    {"path":"/replay/pause",                        "method":"POST", "description":"Pause replay pacing."},
    {"path":"/replay/resume",                       "method":"POST", "description":"Resume replay pacing."},
    {"path":"/endpoints",                           "method":"GET",  "description":"This API documentation."}
  ]
})";
} // namespace

void HttpAdapter::setWebAssetsRegistrar(WebAssetsRegistrar t_registrar) noexcept {
    g_web_assets_registrar.store(t_registrar, std::memory_order_release);
}

void HttpAdapter::registerWebAssets(GatewayApp& t_app) {
    if (auto registrar = g_web_assets_registrar.load(std::memory_order_acquire)) {
        registrar(t_app, replay_control_);
    }
}

void HttpAdapter::handleGetEndpoints(const http::HttpRequest&, http::HttpResponse& t_res) {
    t_res.set_content(kEndpointsMessage, "application/json");
}

} // namespace sgrn::gateway::adapters
