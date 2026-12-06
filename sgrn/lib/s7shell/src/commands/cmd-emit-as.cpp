// =============================================================================
// cmd-emit-as.cpp — Subcommand for emitting built-in s7shell AngelScript API
// =============================================================================

#include <fmt/color.h>
#include <fmt/format.h>
#include <sgrn/s7shell/commands/commands.hpp>
#include <sgrn/scl/AsApiEmitter.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <cxxopts.hpp>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace sgrn::s7shell::commands
{

int cmd_emit_as(int argc, char* argv[]) {
    cxxopts::Options opts("s7shell emit-as", "Emit built-in AngelScript API surface for IDE linters");
    opts.add_options()("output-dir", "Output directory", cxxopts::value<std::string>()->default_value("./generated"))(
        "o,output", "Output directory alias", cxxopts::value<std::string>())("h,help", "Print help");

    opts.parse_positional({"output-dir"});

    try {
        auto result = opts.parse(argc, argv);
        if (result.count("help")) {
            fmt::print("{}\n", opts.help());
            return 0;
        }

        std::string out_dir = result.count("output") ? result["output"].as<std::string>() : result["output-dir"].as<std::string>();
        out_dir = sgrn::utils::filesystem::expandUserPath(out_dir);

        std::error_code ec;
        fs::create_directories(out_dir, ec);

        auto file_path = fs::path(out_dir) / "s7shell_api.as";
        if (!sgrn::utils::filesystem::writeStringToFile(file_path, std::string(sgrn::scl::AsApiEmitter::shellApiDeclarations()))) {
            fmt::print(stderr, fg(fmt::color::red), "[emit-as] Failed to write {}\n", file_path.string());
            return 1;
        }

        fmt::print(fg(fmt::color::green), "[emit-as] Emitted s7shell AngelScript API to {}\n", file_path.string());
        return 0;
    } catch (const std::exception& e) {
        fmt::print(stderr, fg(fmt::color::red), "Error: {}\n", e.what());
        return 1;
    }
}

} // namespace sgrn::s7shell::commands
