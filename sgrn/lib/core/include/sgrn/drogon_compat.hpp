#pragma once
// Compatibility helpers for building SGRN against a system-installed Drogon
// (`libdrogon-dev`) whose version is older than the source pin.
//
// `xmake/packages.lua` only selects the system package for Drogon >= 1.9.11.
// That still predates `HttpAppFramework::hasDbClient()` / `hasFastDbClient()`
// (added in 1.9.14), e.g. Ubuntu 26.04 ships 1.9.11, so member availability is
// detected at compile time and we fall back to `getDbClient()`, which returns a
// null pointer for an unknown client in release builds (the library's internal
// assert() is compiled out under NDEBUG, as it is in distro packages).

#include <drogon/HttpAppFramework.h>
#include <drogon/orm/DbClient.h>
#include <drogon/utils/coroutine.h>

#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace sgrn::drogon_compat
{
namespace detail
{
template <typename T, typename = void>
struct has_db_client_query : std::false_type {};

template <typename T>
struct has_db_client_query<T, std::void_t<decltype(std::declval<T&>().hasDbClient(std::declval<const std::string&>()))>>
    : std::true_type {};

template <typename App>
drogon::orm::DbClientPtr db_client_if_present_impl(App& app, const std::string& name, std::true_type) {
    if (!app.hasDbClient(name)) {
        return nullptr;
    }
    return app.getDbClient(name);
}

template <typename App>
drogon::orm::DbClientPtr db_client_if_present_impl(App& app, const std::string& name, std::false_type) {
    return app.getDbClient(name);
}
} // namespace detail

/// True when the Drogon headers we compile against expose hasDbClient().
inline constexpr bool has_db_client_query = detail::has_db_client_query<drogon::HttpAppFramework>::value;

/// Return the named DB client, or nullptr when it is not configured.
inline drogon::orm::DbClientPtr db_client_if_present(const std::string& name = "default") {
    return detail::db_client_if_present_impl(drogon::app(), name, std::bool_constant<has_db_client_query>{});
}

/// True when a DB client with the given name is configured.
inline bool db_client_exists(const std::string& name = "default") {
    return static_cast<bool>(db_client_if_present(name));
}

// Drogon gained `execSqlCoro(sql, const std::vector<T>&)` in 1.9.11. Distro
// packages are older (Debian trixie 1.9.0, Ubuntu 24.04 1.8.7), so bind the
// values manually through the streaming API, which has been stable since the
// 1.8 series. The resulting awaitable is identical to the upstream overload.
template <typename ClientPtr, typename T>
inline drogon::orm::internal::SqlAwaiter exec_sql_coro_vec(
    const ClientPtr& client, const std::string& sql, const std::vector<T>& binds) {
    auto binder = *client << sql;
    for (const auto& bind : binds) {
        binder << bind;
    }
    return drogon::orm::internal::SqlAwaiter(std::move(binder));
}

// Task-returning form for callers that need a coroutine frame (e.g.
// drogon::sync_wait in tests).
template <typename ClientPtr, typename T>
inline drogon::Task<drogon::orm::Result> exec_sql_coro_vec_task(
    const ClientPtr& client, const std::string& sql, const std::vector<T>& binds) {
    co_return co_await exec_sql_coro_vec(client, sql, binds);
}

} // namespace sgrn::drogon_compat
