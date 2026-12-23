// sgrn/core/registerRoute.hpp
//
// Lightweight helpers for registering callback-style and coroutine-style
// Drogon handlers by member-function pointer.
//
// makeConstraints() previously had its own definition here that conflicted
// with the one in IHandler.hpp (ODR violation when both headers were included
// in the same TU).  Both definitions are now removed in favour of the single
// authoritative definition in route_utils.hpp.
#pragma once

#include <drogon/drogon.h>
#include <sgrn/datastore/utils/route-utils.hpp>
#include <sgrn/types/HttpResponseCallback.hpp>
#include <functional>
#include <string>
#include <vector>

namespace sgrn
{

using HandlingRouteMethod = std::function<void(drogon::HttpRequestPtr, HttpResponseCallback&&)>;

// Register a synchronous (callback-style) handler.
// Filters are now passed as a vector<string> and embedded in the constraint
// list via makeConstraints() so both IHandler and registerRoute use the same
// Drogon registration path.
template <typename T, typename Method>
void registerCallbackRoute(T* tp_arg_self, const std::string& t_arg_route, Method t_arg_method,
    std::initializer_list<drogon::HttpMethod> t_arg_methods, const std::vector<std::string>& t_arg_filters = {}) {
    drogon::app().registerHandler(
        t_arg_route,
        [tp_arg_self, t_arg_method](drogon::HttpRequestPtr tsp_http_req, HttpResponseCallback&& tsp_response_callback) {
            (tp_arg_self->*t_arg_method)(std::move(tsp_http_req), std::move(tsp_response_callback));
        },
        makeConstraints(t_arg_methods, t_arg_filters));
}

// Register an async (coroutine-style) handler.
//
// The handler forwards the member function's Task directly instead of
// `co_return co_await`-ing it, so no extra coroutine frame is allocated per
// request. (The old named-variable form worked around a GCC crash in
// gimple_add_tmp_var when the call and co_await were combined; returning the
// Task avoids the coroutine path entirely.)
template <typename T, typename Method>
void registerCoroutineRoute(T* tp_arg_self, const std::string& t_arg_route, Method t_arg_method,
    std::initializer_list<drogon::HttpMethod> t_arg_methods, const std::vector<std::string>& t_arg_filters = {}) {
    drogon::app().registerHandler(
        t_arg_route,
        [tp_arg_self, t_arg_method](drogon::HttpRequestPtr tsp_http_req) -> drogon::Task<drogon::HttpResponsePtr> {
            return (tp_arg_self->*t_arg_method)(tsp_http_req);
        },
        makeConstraints(t_arg_methods, t_arg_filters));
}

} // namespace sgrn
