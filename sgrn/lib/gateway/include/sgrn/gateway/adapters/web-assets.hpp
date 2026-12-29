#pragma once

#include <sgrn/gateway/adapters/northbound/NorthboundServer.hpp>
#include <sgrn/gateway/tools/replay-control.hpp>

namespace sgrn::gateway::adapters
{

/// Register the embedded gateway SPA (and replay.html variant) routes plus
/// the SPA catchall fallback on a Crow GatewayApp. Provided by the standalone
/// `sgrn_gateway_web_assets` static library so `sgrn_gateway`, `sgrn_s7shell`,
/// and tests do not rebuild when `sgrn/web/gateway` changes.
void registerGatewayWebAssets(GatewayApp& t_app, ReplayControlPtr t_replay_control = nullptr);

} // namespace sgrn::gateway::adapters
