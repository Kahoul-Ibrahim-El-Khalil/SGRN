#pragma once
#include <fmt/color.h>
#include <fmt/core.h>
#include <algorithm>
#include <cstddef>
#include <json/json.h>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#ifndef _WIN32
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#endif

namespace sgrn::datastore::shell
{
// ── terminal rendering kit ─────────────────────────────────────────────────
// fmt does NOT gate colors on TTY itself, so styles below are explicit:
// plain text unless stdout is a terminal (with NO_COLOR unset and a sane
// TERM). Pipes, redirects and scripts always see clean output. Tables
// measure UTF-8 code points (not bytes) so multibyte names stay aligned.
inline bool useColor() {
#ifndef _WIN32
    if (!isatty(STDOUT_FILENO))
        return false;
#endif
    if (std::getenv("NO_COLOR") != nullptr)
        return false;
    const char* term = std::getenv("TERM");
    return term == nullptr || std::string(term) != "dumb";
}

inline fmt::text_style styleHeader() {
    return useColor() ? (fg(fmt::color::white) | fmt::emphasis::bold) : fmt::text_style{};
}

inline fmt::text_style styleDir() {
    return useColor() ? fg(fmt::color::cyan) : fmt::text_style{};
}

inline fmt::text_style styleOk() {
    return useColor() ? fg(fmt::color::green) : fmt::text_style{};
}

inline fmt::text_style styleWarn() {
    return useColor() ? fg(fmt::color::yellow) : fmt::text_style{};
}

inline fmt::text_style styleAccent() {
    return useColor() ? (fg(fmt::color::cyan) | fmt::emphasis::bold) : fmt::text_style{};
}

inline fmt::text_style styleDim() {
    return useColor() ? fg(fmt::color::gray) : fmt::text_style{};
}

inline fmt::text_style styleString() {
    return useColor() ? fg(fmt::color::light_green) : fmt::text_style{};
}

// Visible width of a string in terminal columns (approximate: one column
// per Unicode code point; CJK wide chars will be one short, which is
// acceptable for a debug shell).
inline size_t displayWidth(std::string_view t_text) {
    size_t width = 0;
    for (unsigned char c : t_text) {
        if ((c & 0xC0) != 0x80)
            ++width;
    }
    return width;
}

inline std::string padCell(std::string_view t_text, size_t t_width, bool t_right) {
    const size_t pad = t_width > displayWidth(t_text) ? t_width - displayWidth(t_text) : 0;
    if (t_right)
        return std::string(pad, ' ') + std::string(t_text);
    return std::string(t_text) + std::string(pad, ' ');
}

// Aligned columnar output with Unicode box-drawing borders on TTYs and
// plain-text fallback when piped/NO_COLOR.
inline void printTable(std::vector<std::string> t_headers, std::vector<std::vector<std::string>> t_rows, std::vector<size_t> t_right = {},
    std::vector<fmt::text_style> t_col_styles = {}) {
    if (t_rows.empty())
        return;
    const size_t cols = t_headers.size();
    std::vector<size_t> widths(cols, 0);
    for (size_t i = 0; i < cols; ++i)
        widths[i] = displayWidth(t_headers[i]);
    for (const auto& row : t_rows) {
        for (size_t i = 0; i < cols && i < row.size(); ++i)
            widths[i] = std::max(widths[i], displayWidth(row[i]));
    }
    auto is_right = [&](size_t t_i) { return std::find(t_right.begin(), t_right.end(), t_i) != t_right.end(); };

    if (!useColor()) {
        std::string header_line, rule_line;
        for (size_t i = 0; i < cols; ++i) {
            if (i > 0) {
                header_line += "  ";
                rule_line += "  ";
            }
            header_line += padCell(t_headers[i], widths[i], is_right(i));
            rule_line += std::string(widths[i], '-');
        }
        fmt::print("{}\n{}\n", header_line, rule_line);
        for (const std::vector<std::string>& row : t_rows) {
            std::string line;
            for (size_t i = 0; i < cols; ++i) {
                if (i > 0)
                    line += "  ";
                line += padCell(i < row.size() ? row[i] : "", widths[i], is_right(i));
            }
            fmt::print("{}\n", line);
        }
        return;
    }

    auto repeatH = [](size_t n) {
        std::string s;
        s.reserve(n * 3);
        for (size_t i = 0; i < n; ++i)
            s += "─";
        return s;
    };
    auto drawBorder = [&](std::string_view left, std::string_view mid, std::string_view right) {
        std::string line(left);
        for (size_t i = 0; i < cols; ++i) {
            if (i > 0)
                line += mid;
            line += repeatH(widths[i] + 2);
        }
        line += right;
        fmt::print(styleDim(), "{}\n", line);
    };

    drawBorder("┌", "┬", "┐");
    for (size_t i = 0; i < cols; ++i) {
        fmt::print(styleDim(), "│ ");
        fmt::print(styleAccent(), "{}", padCell(t_headers[i], widths[i], is_right(i)));
        fmt::print(" ");
    }
    fmt::print(styleDim(), "│\n");
    drawBorder("├", "┼", "┤");

    for (const std::vector<std::string>& row : t_rows) {
        for (size_t i = 0; i < cols; ++i) {
            fmt::print(styleDim(), "│ ");
            const std::string cell = padCell(i < row.size() ? row[i] : "", widths[i], is_right(i));
            if (i < t_col_styles.size())
                fmt::print(t_col_styles[i], "{}", cell);
            else
                fmt::print("{}", cell);
            fmt::print(" ");
        }
        fmt::print(styleDim(), "│\n");
    }
    drawBorder("└", "┴", "┘");
}

namespace detail
{
inline void printJsonValueColored(const Json::Value& t_val, int t_indent) {
    const std::string pad(static_cast<size_t>(t_indent * 2), ' ');
    const std::string child_pad(static_cast<size_t>((t_indent + 1) * 2), ' ');

    if (t_val.isObject()) {
        if (t_val.empty()) {
            fmt::print(styleDim(), "{{}}");
            return;
        }
        fmt::print(styleDim(), "{{\n");
        const Json::Value::Members members = t_val.getMemberNames();
        for (size_t i = 0; i < members.size(); ++i) {
            fmt::print("{}", child_pad);
            fmt::print(styleDir(), "\"{}\"", members[i]);
            fmt::print(styleDim(), ": ");
            printJsonValueColored(t_val[members[i]], t_indent + 1);
            if (i + 1 < members.size())
                fmt::print(styleDim(), ",");
            fmt::print("\n");
        }
        fmt::print(styleDim(), "{}}}", pad);
    } else if (t_val.isArray()) {
        if (t_val.empty()) {
            fmt::print(styleDim(), "[]");
            return;
        }
        fmt::print(styleDim(), "[\n");
        for (Json::ArrayIndex i = 0; i < t_val.size(); ++i) {
            fmt::print("{}", child_pad);
            printJsonValueColored(t_val[i], t_indent + 1);
            if (i + 1 < t_val.size())
                fmt::print(styleDim(), ",");
            fmt::print("\n");
        }
        fmt::print(styleDim(), "{}]", pad);
    } else if (t_val.isString()) {
        Json::FastWriter fw;
        std::string s = fw.write(t_val);
        while (!s.empty() && s.back() == '\n')
            s.pop_back();
        fmt::print(styleString(), "{}", s);
    } else if (t_val.isBool()) {
        fmt::print(styleWarn(), "{}", t_val.asBool() ? "true" : "false");
    } else if (t_val.isNull()) {
        fmt::print(styleDim(), "null");
    } else {
        Json::FastWriter fw;
        std::string s = fw.write(t_val);
        while (!s.empty() && s.back() == '\n')
            s.pop_back();
        fmt::print(styleWarn(), "{}", s);
    }
}
} // namespace detail

// Re-indents a JSON document for humans (with syntax colors on TTYs).
inline void printJsonPretty(const std::string& t_raw) {
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    Json::Value value;
    std::string errors;
    if (reader->parse(t_raw.data(), t_raw.data() + t_raw.size(), &value, &errors)) {
        if (useColor()) {
            detail::printJsonValueColored(value, 0);
            fmt::print("\n");
        } else {
            std::string pretty = Json::StyledWriter().write(value);
            if (!pretty.empty() && pretty.back() != '\n')
                pretty += '\n';
            fmt::print("{}", pretty);
        }
    } else {
        fmt::print("{}\n", t_raw);
    }
}

inline void printBanner(bool t_connected) {
    if (!useColor()) {
        fmt::print("SGRN datastore shell\n");
        fmt::print("Type 'help' for commands, 'quit' to leave.\n");
        if (!t_connected) {
            fmt::print("Not connected — 'connect' or 'login' to begin.\n");
        }
        return;
    }
    fmt::print(styleDim(), "┌──────────────────────────────────────────────────────────┐\n");
    fmt::print(styleDim(), "│ ");
    fmt::print(styleAccent(), "SGRN Datastore Shell");
    fmt::print(styleDim(), "  ·  Interactive Storage & AngelScript  │\n");
    fmt::print(styleDim(), "├──────────────────────────────────────────────────────────┤\n");
    fmt::print(styleDim(), "│ ");
    fmt::print("Type ");
    fmt::print(styleDir(), "help");
    fmt::print(" for commands, ");
    fmt::print(styleDir(), "quit");
    fmt::print(" to exit.                      ");
    fmt::print(styleDim(), "│\n");
    if (!t_connected) {
        fmt::print(styleDim(), "│ ");
        fmt::print(styleWarn(), "Offline");
        fmt::print(" — run ");
        fmt::print(styleDir(), "connect");
        fmt::print(" or ");
        fmt::print(styleDir(), "login");
        fmt::print(" to authenticate.              ");
        fmt::print(styleDim(), "│\n");
    }
    fmt::print(styleDim(), "└──────────────────────────────────────────────────────────┘\n");
}

// One-time credentials: aligned keys plus an unmissable reminder.
inline void printCredentialsOnce(const std::string& t_token, const std::string& t_secret) {
    fmt::print("token:        {}\n", t_token);
    fmt::print("token_secret: {}\n", t_secret);
    fmt::print(styleWarn(), "(shown once — store them now)\n");
}

// Expands a leading `~` to $HOME for local filesystem paths (readline
// does not do it for us). Remote datastore paths are never passed here.
inline std::string expandLocalPath(const std::string& t_path) {
#ifndef _WIN32
    if (t_path == "~" || t_path.rfind("~/", 0) == 0) {
        if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
            return std::string(home) + t_path.substr(1);
        }
    }
#endif
    return t_path;
}
} // namespace sgrn::datastore::shell
