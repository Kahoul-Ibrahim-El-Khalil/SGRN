// Tier 3: S7 / OPC UA (scoped to PLC/gateway targets; avoids httplib/crow/angelscript/ixwebsocket)
#pragma once
#include "sgrn_pch_std.hpp"
#include <fmt/core.h>
#include <fmt/format.h>
#include <fmt/chrono.h>
#include <json/json.h>
#include <json/value.h>
#include <zstd.h>
#include <cxxopts.hpp>
#include <snap7.h>
#include <open62541/server.h>
#include <open62541/client.h>
#include <xml.h>
#include <sgrn/Result.hpp>
