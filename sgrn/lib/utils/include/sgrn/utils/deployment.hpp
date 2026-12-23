#pragma once

#include <sgrn/Result.hpp>
#include <sgrn/utils/hashing.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace sgrn::utils::deployment
{

/// Return a stable SHA-256 fingerprint for a deployment artifact.
inline Result<std::string> sha256File(const std::filesystem::path& t_path) {
    return utils::computeSha256File(t_path, HashEncoding::hex);
}

/// Return a stable SHA-256 fingerprint for command output or other metadata.
inline Result<std::string> sha256Text(std::string_view t_text) {
    return utils::computeSha256Data(t_text, HashEncoding::hex);
}

/// Copy one deployment artifact through a sibling temporary file and commit it
/// with rename. A consumer never observes a partially copied artifact.
inline Result<void, std::string> copyFileAtomic(const std::filesystem::path& t_source, const std::filesystem::path& t_destination) {
    namespace fs = std::filesystem;
    if (!fs::is_regular_file(t_source))
        return Error("deployment source is not a regular file: " + t_source.string());

    std::error_code ec;
    fs::create_directories(t_destination.parent_path(), ec);
    if (ec)
        return Error("cannot create deployment destination directory: " + ec.message());

    const fs::path temporary = t_destination.string() + ".sgrn-tmp";
    fs::remove(temporary, ec);
    fs::copy_file(t_source, temporary, fs::copy_options::overwrite_existing, ec);
    if (ec)
        return Error("cannot stage deployment artifact " + t_source.string() + ": " + ec.message());

    fs::rename(temporary, t_destination, ec);
    if (ec) {
        fs::remove(temporary);
        return Error("cannot commit deployment artifact " + t_destination.string() + ": " + ec.message());
    }
    return {};
}

/// Materialize an embedded text/binary asset through a sibling temporary file.
inline Result<void, std::string> writeFileAtomic(const std::filesystem::path& t_destination, std::string_view t_contents) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(t_destination.parent_path(), ec);
    if (ec)
        return Error("cannot create deployment destination directory: " + ec.message());
    const fs::path temporary = t_destination.string() + ".sgrn-tmp";
    fs::remove(temporary, ec);
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out)
            return Error("cannot open deployment asset temporary file: " + temporary.string());
        out.write(t_contents.data(), static_cast<std::streamsize>(t_contents.size()));
        if (!out.good()) {
            out.close();
            fs::remove(temporary, ec);
            return Error("cannot write deployment asset: " + temporary.string());
        }
    }
    fs::rename(temporary, t_destination, ec);
    if (ec) {
        fs::remove(temporary);
        return Error("cannot commit deployment asset " + t_destination.string() + ": " + ec.message());
    }
    return {};
}

} // namespace sgrn::utils::deployment
