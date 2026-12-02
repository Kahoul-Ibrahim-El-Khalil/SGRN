#pragma once
// client-utils.hpp — small helpers shared by the datastore client translation units.

#include <string>

#include <fmt/format.h>

#include <sgrn/Result.hpp>
#include <sgrn/utils/encoding.hpp>
#include <sgrn/utils/glaze.hpp>

namespace sgrn::datastore::client::detail
{

inline std::string urlEncodeQueryValue(const std::string& t_in) {
    return sgrn::utils::encoding::uriEncode(t_in, true);
}

// Renders a failed HTTP response as "HTTP <status>: <server error>".
// Prefers the server's JSON {"error": ...} text; falls back to the raw
// body (capped) so binary payloads can't flood the terminal.
inline std::string httpErrorText(int t_status, const std::string& t_body) {
    std::string detail;
    sgrn::Result<sgrn::json::Value, sgrn::json::JsonError> parsed = sgrn::json::parseValue(t_body);
    if (!parsed.hasError()) {
        const sgrn::json::Value& doc = parsed.value();
        if (doc.is_object() && doc.contains("error") && doc.at("error").is_string()) {
            detail = doc.at("error").get_string();
        }
    }
    if (detail.empty()) {
        detail = t_body.size() > 300 ? t_body.substr(0, 300) + "…" : t_body;
    }
    if (detail.empty())
        detail = "(empty response body)";
    return fmt::format("HTTP {}: {}", t_status, detail);
}

// Serialize a passthrough response compactly (the old serializeCompact path).
inline sgrn::Result<std::string, std::string> writeCompact(const sgrn::json::Value& t_val) {
    sgrn::Result<std::string, sgrn::json::JsonError> res = sgrn::json::write(t_val);
    RETURN_ERROR_IF(res.hasError(), res.error().what());
    return res.value();
}

} // namespace sgrn::datastore::client::detail
