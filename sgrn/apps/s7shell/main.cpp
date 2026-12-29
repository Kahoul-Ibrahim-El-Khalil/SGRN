// ─────────────────────────────────────────────────────────────────────────────
// s7shell.cpp – S7 Automation Shell runtime entry point (Bun-like runtime)
// ─────────────────────────────────────────────────────────────────────────────
#include <fmt/format.h>
#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/gateway/adapters/web-assets.hpp>
#include <sgrn/s7shell/S7Shell.hpp>
#include <sgrn/s7shell/commands/commands.hpp>
#include <cstring>
#include <cxxopts.hpp>
#include <stdexcept>
#include <string>
#include <vector>

using namespace sgrn::s7shell::shell;
using namespace sgrn::s7shell::commands;

int main(int t_argc, char* t_argv[]) {
    sgrn::gateway::adapters::HttpAdapter::setWebAssetsRegistrar(&sgrn::gateway::adapters::registerGatewayWebAssets);
    if (t_argc > 1) {
        const char* sub = t_argv[1];

        // Linter header emitter
        if (std::strcmp(sub, "emit-as") == 0 || std::strcmp(sub, "emit-angelscript") == 0 || std::strcmp(sub, "dump-as-api") == 0 ||
            std::strcmp(sub, "as") == 0) {
            return cmd_emit_as(t_argc - 1, t_argv + 1);
        }

        // 'run' subcommand alias (e.g. `s7shell run script.as`)
        if (std::strcmp(sub, "run") == 0) {
            t_argc--;
            t_argv++;
        }
    }

    std::vector<char*> cli_argv;
    std::vector<std::string> script_args;
    cli_argv.reserve(static_cast<size_t>(t_argc));
    bool seen_dash_dash = false;
    for (int i = 0; i < t_argc; ++i) {
        if (!seen_dash_dash && i > 0 && std::strcmp(t_argv[i], "--") == 0) {
            seen_dash_dash = true;
            continue;
        }
        if (seen_dash_dash)
            script_args.emplace_back(t_argv[i]);
        else
            cli_argv.push_back(t_argv[i]);
    }
    int parse_argc = static_cast<int>(cli_argv.size());
    char** parse_argv = cli_argv.data();

    cxxopts::Options options("s7shell", "S7 Industrial Integration Runtime & Script Shell");
    options.add_options()("f,file", "AngelScript file(s) to execute (in order)", cxxopts::value<std::vector<std::string>>())("e,eval",
        "Evaluate inline AngelScript snippet or main()",
        cxxopts::value<std::string>())("s,schema", "Schema file or directory to load", cxxopts::value<std::string>())(
        "o,output-dir", "Output directory for JSON schema registry if loaded", cxxopts::value<std::string>()->default_value(""))(
        "h,help", "Print CLI usage and embedded markdown reference")("m,man", "Print terminal-formatted user manual & API summary");

    // Accept positional files: `s7shell script.as` or `s7shell run script.as`
    options.parse_positional({"file"});

    try {
        auto result = options.parse(parse_argc, parse_argv);

        if (result.count("help")) {
            fmt::print("{}\n", options.help());
            if (const std::string docs = embeddedDocsMarkdown(); !docs.empty()) {
                fmt::print("{}\n", docs);
            }
            return 0;
        }

        if (result.count("man")) {
            S7Shell shell;
            shell.printHelp();
            return 0;
        }

        S7Shell shell;
        shell.setScriptArgs(std::move(script_args));

        if (result.count("schema")) {
            shell.loadSchema(result["schema"].as<std::string>(), result["output-dir"].as<std::string>());
        }

        if (result.count("eval")) {
            return shell.runCode(result["eval"].as<std::string>());
        }

        if (result.count("file")) {
            const auto& files = result["file"].as<std::vector<std::string>>();

            RETURN_IF(files.size() == 1, shell.runScript(files[0]));

            return shell.runScripts(files);
        }

        shell.run();
    } catch (const std::exception& e) {
        fmt::print(stderr, "Error: {}\n", e.what());
        return 1;
    }

    return 0;
}
