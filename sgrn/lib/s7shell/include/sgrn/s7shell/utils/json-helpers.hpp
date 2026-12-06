#pragma once

#include <fmt/format.h>
#include <sgrn/Result.hpp>
#include <sgrn/scl/types.hpp>
#include <sgrn/utils/encoding.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <sgrn/wrappers/s7/S7Client.hpp>
#include <sgrn/wrappers/s7/error.hpp>
#include <algorithm>
#include <angelscript.h>
#include <cstdint>
#include <fstream>
#include <optional>
#include <scriptarray/scriptarray.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Forward declarations
class asIScriptEngine;

namespace sgrn::s7shell::shell
{

void logError(scl::SclError t_err);
void logError(scl::SclError t_err, std::string_view t_ctx);

void logError(::sgrn::wrappers::s7::S7Error t_err);
void logError(::sgrn::wrappers::s7::S7Error t_err, std::string_view t_ctx);

template <typename T>
T valueOr(sgrn::Result<T, sgrn::scl::SclError>&& t_res, T t_fallback, std::string_view t_ctx = {}) {
    if (t_res.hasError()) {
        if (t_ctx.empty())
            logError(t_res.error());
        else
            logError(t_res.error(), t_ctx);
        return t_fallback;
    }
    return std::move(t_res.value());
}

template <typename T>
T valueOr(sgrn::Result<T, ::sgrn::wrappers::s7::S7Error>&& t_res, T t_fallback, std::string_view t_ctx = {}) {
    if (t_res.hasError()) {
        if (t_ctx.empty())
            logError(t_res.error());
        else
            logError(t_res.error(), t_ctx);
        return t_fallback;
    }
    return std::move(t_res.value());
}

bool ok(sgrn::Result<void, sgrn::scl::SclError>&& t_res, std::string_view t_ctx = {});
bool ok(sgrn::Result<void, ::sgrn::wrappers::s7::S7Error>&& t_res, std::string_view t_ctx = {});

double jsonScalarDouble(const std::string& t_json, double t_fallback = 0.0);
int32_t jsonScalarInt(const std::string& t_json, int32_t t_fallback = 0);

inline const char* plcStatusText(::sgrn::wrappers::s7::PlcStatus t_s) {
    switch (t_s) {
        case ::sgrn::wrappers::s7::PlcStatus::Run:
            return "Run";
        case ::sgrn::wrappers::s7::PlcStatus::Stop:
            return "Stop";
        default:
            return "Unknown";
    }
}

inline const char* connectionTypeName(uint16_t t_t) {
    if (t_t == CONNTYPE_PG)
        return "PG";
    if (t_t == CONNTYPE_OP)
        return "OP";
    if (t_t == CONNTYPE_BASIC)
        return "BASIC";
    return "unknown";
}

inline std::string formatBlockInfo(const ::sgrn::wrappers::s7::S7BlockInfo& t_b) {
    return fmt::format("type=0x{:02X} number={} lang={} flags=0x{:02X} mc7={} load={} local={} chk=0x{:04X} ver={} code={} intf={}\n",
        t_b.BlkType, t_b.BlkNumber, t_b.BlkLang, t_b.BlkFlags, t_b.MC7Size, t_b.LoadSize, t_b.SBBLength, t_b.CheckSum, t_b.Version,
        t_b.CodeDate, t_b.IntfDate);
}

inline std::string bytesToHex(const std::vector<uint8_t>& t_bytes) {
    return sgrn::utils::encoding::toHex(t_bytes.data(), t_bytes.size());
}

inline bool writeBinaryFile(const std::string& t_path, const std::vector<uint8_t>& t_data) {
    return sgrn::utils::filesystem::writeBinaryFile(sgrn::utils::filesystem::normalizePath(t_path), t_data);
}

inline bool readBinaryFile(const std::string& t_path, std::vector<uint8_t>& t_data) {
    return sgrn::utils::filesystem::readBinaryFile(sgrn::utils::filesystem::normalizePath(t_path), t_data);
}

inline bool writeHexFile(const std::string& t_path, const std::string& t_hex) {
    return sgrn::utils::filesystem::writeStringToFile(sgrn::utils::filesystem::normalizePath(t_path), t_hex);
}

inline std::optional<std::string> readHexFile(const std::string& t_path) {
    std::string content;
    if (!sgrn::utils::filesystem::readStringFromFile(sgrn::utils::filesystem::normalizePath(t_path), content))
        return std::nullopt;
    return content;
}

/// Safely encode an unsigned integer into big-endian bytes.
/// When t_fixed_width > 0, rejects values that overflow t_fixed_width bytes.
/// When t_fixed_width == 0, uses the minimal 1..8 byte representation.
inline sgrn::Result<std::vector<uint8_t>, std::string> encodeScalarBigEndian(uint64_t t_val, size_t t_fixed_width = 0) {
    if (t_fixed_width > 0) {
        if (t_fixed_width < 8) {
            const uint64_t max_val = (uint64_t{1} << (t_fixed_width * 8)) - 1;
            if (t_val > max_val) {
                return fmt::format("value 0x{:X} ({}) overflows {}-byte target (max 0x{:X})", t_val, t_val, t_fixed_width, max_val);
            }
        }
        std::vector<uint8_t> out(t_fixed_width, 0);
        const size_t n = std::min<size_t>(t_fixed_width, 8);
        for (size_t i = 0; i < n; ++i) {
            out[t_fixed_width - 1 - i] = static_cast<uint8_t>((t_val >> (i * 8)) & 0xFF);
        }
        return out;
    }

    size_t n = 1;
    uint64_t tmp = t_val;
    while (tmp > 0xFF) {
        tmp >>= 8;
        ++n;
    }
    std::vector<uint8_t> out(n, 0);
    for (size_t i = 0; i < n; ++i) {
        out[n - 1 - i] = static_cast<uint8_t>((t_val >> (i * 8)) & 0xFF);
    }
    return out;
}

/// Extract raw bytes from an AngelScript array<uint8> safely.
inline sgrn::Result<std::vector<uint8_t>, std::string> extractByteArray(const CScriptArray& t_arr) {
    const int elem_tid = t_arr.GetElementTypeId();
    if (elem_tid != asTYPEID_UINT8 && elem_tid != asTYPEID_INT8) {
        return std::string("expected array<uint8>");
    }
    const asUINT n = t_arr.GetSize();
    std::vector<uint8_t> out(n);
    for (asUINT i = 0; i < n; ++i) {
        out[i] = *static_cast<const uint8_t*>(t_arr.At(i));
    }
    return out;
}

} // namespace sgrn::s7shell::shell
