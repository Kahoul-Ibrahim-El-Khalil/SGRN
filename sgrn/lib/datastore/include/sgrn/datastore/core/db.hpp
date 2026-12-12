#pragma once
#include <drogon/orm/DbClient.h>
#include <drogon/utils/coroutine.h>
#include <sgrn/drogon_compat.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace sgrn::datastore::core
{

// Build a PostgreSQL text[] literal for `= ANY($n::text[])`. Drogon binds all
// values as text, so the array itself has to be encoded as one string.
// Embedded quotes/backslashes are escaped per the array-input syntax; commas
// inside a quoted element are already safe.
inline std::string pgTextArray(const std::vector<std::string>& t_values) {
    std::string out;
    out.reserve(t_values.size() * 8 + 2);
    out.push_back('{');
    for (size_t i = 0; i < t_values.size(); ++i) {
        if (i != 0)
            out.push_back(',');
        out.push_back('"');
        for (char c : t_values[i]) {
            if (c == '"' || c == '\\')
                out.push_back('\\');
            out.push_back(c);
        }
        out.push_back('"');
    }
    out.push_back('}');
    return out;
}

// Numeric variant for `= ANY($n::bigint[])` (object/version IDs).
inline std::string pgBigintArray(const std::vector<int64_t>& t_values) {
    std::string out;
    out.reserve(t_values.size() * 8 + 2);
    out.push_back('{');
    for (size_t i = 0; i < t_values.size(); ++i) {
        if (i != 0)
            out.push_back(',');
        out += std::to_string(t_values[i]);
    }
    out.push_back('}');
    return out;
}

// Runtime-sized bind wrapper around Drogon's variadic/compile-time sized
// execSqlCoro. Drogon only gained a `const std::vector<T>&` overload in 1.9.11;
// `sgrn::drogon_compat::exec_sql_coro_vec` binds through the stable streaming
// API so the same code works with distro packages (1.8.x/1.9.0).
template <typename ClientPtr>
inline auto execSqlCoroVec(ClientPtr client, const std::string& sql, const std::vector<std::string>& binds) {
    return sgrn::drogon_compat::exec_sql_coro_vec(client, sql, binds);
}

// Task-returning form for callers that need an awaitable with
// `operator co_await` (notably drogon::sync_wait in tests).
template <typename ClientPtr>
inline drogon::Task<drogon::orm::Result> execSqlCoroVecTask(
    ClientPtr client, const std::string& sql, const std::vector<std::string>& binds) {
    return sgrn::drogon_compat::exec_sql_coro_vec_task(client, sql, binds);
}

} // namespace sgrn::datastore::core
