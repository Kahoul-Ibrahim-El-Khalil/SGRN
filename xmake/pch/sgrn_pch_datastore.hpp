// Domain PCH for sgrn_datastore_lib (Drogon HTTP + JSON + OpenSSL + Zstd).
// Included implicitly via compiler -include when --pch=y; existing #include lines
// inside .cpp files resolve to this PCH through #pragma once.
#pragma once
#include "sgrn_pch_std.hpp"
#include <fmt/core.h>
#include <fmt/format.h>
#include <fmt/chrono.h>
#include <json/json.h>
#include <json/value.h>
#include <openssl/ssl.h>
#include <openssl/crypto.h>
#include <zstd.h>
#include <trantor/utils/Logger.h>
#include <trantor/net/EventLoop.h>
#include <trantor/net/InetAddress.h>
#include <drogon/drogon.h>
