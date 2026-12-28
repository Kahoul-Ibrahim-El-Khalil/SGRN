// Domain PCH for sgrn_gateway (Crow + Asio + SQLite + JSON + Zstd).
// Included implicitly via compiler -include when --pch=y; existing #include lines
// inside .cpp files resolve to this PCH through #pragma once.
#pragma once
#include "sgrn_pch_std.hpp"
#include <fmt/core.h>
#include <fmt/format.h>
#include <fmt/chrono.h>
#include <json/json.h>
#include <json/value.h>
#include <zstd.h>
#include <sqlite_modern_cpp.h>
#include <crow.h>
