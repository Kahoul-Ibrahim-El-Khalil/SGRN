#pragma once
// client-utils.hpp — small helpers shared by the datastore client translation units.

#include <string>

#include <fmt/format.h>

#include <sgrn/Result.hpp>
#include <sgrn/utils/glaze.hpp>

namespace sgrn::datastore::client::detail
{

inline std::string urlEncodeQueryValue(const std::string& t_in) {
    std::string out;
    out.reserve(t_in.size());
    for (unsigned char c : t_in) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += fmt::format("%{:02X}", c);
        }
    }
    return out;
}

// Renders a failed HTTP response as "HTTP <status>: <server error>".
// Prefers the server's JSON {"error": ...} text; falls back to the raw
// body (capped) so binary payloads can't flood the terminal.
inline std::string httpErrorText(int t_status, const std::string& t_body) {
    std::string detail;
    auto parsed = sgrn::json::parseValue(t_body);
    if (!parsed.hasError()) {
        const auto& doc = parsed.value();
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
    auto res = sgrn::json::write(t_val);
    RETURN_ERROR_IF(res.hasError(), res.error().what());
    return res.value();
}

} // namespace sgrn::datastore::client::detail
