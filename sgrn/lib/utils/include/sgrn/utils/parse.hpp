#pragma once

#include <charconv>
#include <optional>
#include <string_view>
#include <system_error>

namespace sgrn::utils
{

/// Whole-string integer parse: rejects "", "12abc", overflow, and "-1" for unsigned types.
template <typename T>
[[nodiscard]] std::optional<T> parseInt(std::string_view t_text) {
    T value{};
    const char* end = t_text.data() + t_text.size();
    const auto [ptr, ec] = std::from_chars(t_text.data(), end, value);
    if (ec != std::errc{} || ptr != end)
        return std::nullopt;
    return value;
}

} // namespace sgrn::utils
