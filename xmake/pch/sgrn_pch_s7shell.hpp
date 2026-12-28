// Domain PCH for sgrn_s7shell (AngelScript + ixwebsocket + cpp-httplib).
// Keeps httplib/angelscript/ixwebsocket isolated from datastore, gateway, and ML.
// Included implicitly via compiler -include when --pch=y; existing #include lines
// inside .cpp files resolve to this PCH through #pragma once.
#pragma once
#include "sgrn_pch_std.hpp"
#include <fmt/core.h>
#include <fmt/format.h>
#include <fmt/chrono.h>
#include <json/json.h>
#include <json/value.h>
#include <angelscript.h>
#include <ixwebsocket/IXWebSocketServer.h>
#include <ixwebsocket/IXWebSocket.h>
#include <httplib.h>
