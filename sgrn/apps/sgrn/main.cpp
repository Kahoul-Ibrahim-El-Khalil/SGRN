// sgrn — native SGRN platform supervisor.
//
// This is the outward-facing deployment/control binary. Product services stay
// separate processes; this binary owns their lifecycle and the shared data
// directory contract.
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/deployment.hpp>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <prompt_web_assets.hpp>
#include <python_assets.hpp>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <web_assets.hpp>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{

struct Options {
    fs::path data_dir{fs::path(std::getenv("HOME") ? std::getenv("HOME") : ".") / ".sgrn"};
    std::string command{"status"};
    std::string llm_model{"qwen3:8b"};
    std::string embedding_model{"bge-m3"};
};

void usage() {
    std::cout << "SGRN platform supervisor\n\n"
              << "Usage: sgrn [--data-dir DIR] <command>\n\n"
              << "Commands:\n"
              << "  install    run/resume the atomic phased deployment\n"
              << "  dev install install a disposable development database with deterministic seed services\n"
              << "  start      start the SGRN service stack\n"
              << "  stop       stop the SGRN service stack\n"
              << "  restart    restart the SGRN service stack\n"
              << "  status     report service and model status\n"
              << "  models     fetch/check chat and embedding models\n"
              << "  index      run one semantic indexing pass\n"
              << "  reindex    switch the embedding model and rebuild semantic vectors\n"
              << "  help       show this help\n";
}

std::string nowEpoch() {
    return std::to_string(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

long processId() {
#ifndef _WIN32
    return static_cast<long>(::getpid());
#else
    return 0;
#endif
}

class DeploymentLock {
public:
    explicit DeploymentLock(const fs::path& t_data_dir) {
#ifndef _WIN32
        const fs::path lock_path = t_data_dir / "var" / "deployment.lock";
        fs::create_directories(lock_path.parent_path());
        fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
        if (fd_ < 0 || ::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
            if (fd_ >= 0)
                ::close(fd_);
            fd_ = -1;
            throw std::runtime_error("another SGRN deployment is already running");
        }
#else
        (void)t_data_dir;
#endif
    }

    ~DeploymentLock() {
#ifndef _WIN32
        if (fd_ >= 0) {
            ::flock(fd_, LOCK_UN);
            ::close(fd_);
        }
#endif
    }

    DeploymentLock(const DeploymentLock&) = delete;
    DeploymentLock& operator=(const DeploymentLock&) = delete;

private:
#ifndef _WIN32
    int fd_{-1};
#endif
};

class DeploymentJournal {
public:
    explicit DeploymentJournal(const fs::path& t_data_dir)
        : path_(t_data_dir / "var" / "deployment.state") {
        fs::create_directories(path_.parent_path());
    }

    void begin() {
        write({{"deployment_status", "running"}, {"started_at", nowEpoch()}, {"updated_at", nowEpoch()}});
    }

    void phaseStarted(const std::string& t_phase, const std::string& t_detail = {}) {
        std::cout << "[deploy] " << t_phase << ": running" << (t_detail.empty() ? "" : " — " + t_detail) << "\n";
        write({{"phase", t_phase}, {"phase_status", "running"}, {"phase." + t_phase, "running"}, {"phase_detail", t_detail},
            {"updated_at", nowEpoch()}});
    }

    void phaseDone(const std::string& t_phase, const std::string& t_detail = {}) {
        std::cout << "[deploy] " << t_phase << ": done" << (t_detail.empty() ? "" : " — " + t_detail) << "\n";
        write({{"phase", t_phase}, {"phase_status", "done"}, {"phase." + t_phase, "done"}, {"phase_detail", t_detail},
            {"updated_at", nowEpoch()}});
    }

    void failed(const std::string& t_phase, int t_code, const std::string& t_detail = {}) {
        std::cerr << "[deploy] " << t_phase << ": failed (exit " << t_code << ")" << (t_detail.empty() ? "" : " — " + t_detail) << "\n";
        write({{"deployment_status", "failed"}, {"phase", t_phase}, {"phase_status", "failed"}, {"phase." + t_phase, "failed"},
            {"phase_exit", std::to_string(t_code)}, {"phase_detail", t_detail}, {"updated_at", nowEpoch()}});
    }

    void complete() {
        write({{"deployment_status", "complete"}, {"phase", "complete"}, {"phase_status", "done"}, {"updated_at", nowEpoch()}});
    }

    void artifactStarted(
        const std::string& t_id, const std::string& t_kind, const std::string& t_source, const std::string& t_destination) {
        const std::string key = artifactKey(t_id);
        write({{"artifact." + key + ".kind", t_kind}, {"artifact." + key + ".source", t_source},
            {"artifact." + key + ".destination", t_destination}, {"artifact." + key + ".status", "running"}, {"updated_at", nowEpoch()}});
    }

    void artifactDone(const std::string& t_id, const std::string& t_digest, const std::string& t_detail = {}) {
        const std::string key = artifactKey(t_id);
        write({{"artifact." + key + ".status", "done"}, {"artifact." + key + ".sha256", t_digest},
            {"artifact." + key + ".detail", t_detail}, {"updated_at", nowEpoch()}});
    }

    void artifactFailed(const std::string& t_id, const std::string& t_detail) {
        const std::string key = artifactKey(t_id);
        write({{"artifact." + key + ".status", "failed"}, {"artifact." + key + ".detail", t_detail}, {"updated_at", nowEpoch()}});
    }

    void print() const {
        std::ifstream in(path_);
        if (!in) {
            std::cout << "deployment_status=not_started\n";
            std::cout << "deployment_state=" << path_ << "\n";
            return;
        }
        std::cout << "deployment_state=" << path_ << "\n";
        std::string line;
        while (std::getline(in, line))
            std::cout << line << '\n';
    }

private:
    static std::string artifactKey(std::string t_id) {
        for (char& c : t_id) {
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'))
                c = '_';
        }
        return t_id;
    }

    static std::string sanitize(std::string t_value) {
        for (char& c : t_value) {
            if (c == '\n' || c == '\r' || c == '=')
                c = '_';
        }
        return t_value;
    }

    void write(const std::vector<std::pair<std::string, std::string>>& t_updates) {
        std::vector<std::pair<std::string, std::string>> values;
        {
            std::ifstream in(path_);
            std::string line;
            while (std::getline(in, line)) {
                const size_t eq = line.find('=');
                if (eq != std::string::npos)
                    values.emplace_back(line.substr(0, eq), line.substr(eq + 1));
            }
        }
        for (const auto& update : t_updates) {
            bool replaced = false;
            for (auto& value : values) {
                if (value.first == update.first) {
                    value.second = sanitize(update.second);
                    replaced = true;
                    break;
                }
            }
            if (!replaced)
                values.emplace_back(update.first, sanitize(update.second));
        }

        const fs::path temporary = path_.string() + ".tmp." + std::to_string(processId());
        {
            std::ofstream out(temporary, std::ios::trunc);
            if (!out)
                throw std::runtime_error("cannot write deployment journal: " + temporary.string());
            for (const auto& value : values)
                out << value.first << '=' << value.second << '\n';
            out.flush();
            if (!out)
                throw std::runtime_error("cannot flush deployment journal: " + temporary.string());
        }
        std::error_code ec;
        fs::rename(temporary, path_, ec);
        if (ec) {
            fs::remove(temporary);
            throw std::runtime_error("cannot commit deployment journal: " + ec.message());
        }
    }

    fs::path path_;
};

bool safeToken(const std::string& value) {
    if (value.empty() || value.size() > 128)
        return false;
    for (const unsigned char c : value) {
        if (!(std::isalnum(c) || c == ':' || c == '-' || c == '_' || c == '.' || c == '/'))
            return false;
    }
    return true;
}

int run(const std::string& command) {
    const int rc = std::system(command.c_str());
    if (rc == -1)
        return 127;
#ifndef _WIN32
    if (WIFEXITED(rc))
        return WEXITSTATUS(rc);
#endif
    return rc;
}

std::string shellQuote(const fs::path& value) {
    std::string out{"'"};
    for (const char c : value.string()) {
        if (c == '\'')
            out += "'\\''";
        else
            out += c;
    }
    return out + "'";
}

int systemctl(const std::string& action) {
#ifndef _WIN32
    if (::geteuid() != 0)
        return run("sudo systemctl " + action);
#endif
    return run("systemctl " + action);
}

int materializePlatformDashboard(const fs::path& t_data_dir, DeploymentJournal& t_journal) {
    const fs::path root = t_data_dir / "platform" / "dashboard";
    for (const auto& asset : sgrn::deployment::assets::platform_dashboard::ASSETS) {
        std::string virtual_path(asset.virtual_path);
        while (!virtual_path.empty() && virtual_path.front() == '/')
            virtual_path.erase(virtual_path.begin());
        if (virtual_path.empty()) {
            std::cerr << "embedded platform dashboard contains an empty asset path\\n";
            return 1;
        }
        const fs::path destination = root / virtual_path;
        const std::string artifact_id = "platform-dashboard." + virtual_path;
        t_journal.artifactStarted(artifact_id, "embedded-platform-dashboard", "sgrn.rodata:/" + virtual_path, destination.string());
        const auto decoded = sgrn::utils::compression::decompressStringZstd(asset.compressedView(), asset.original_size);
        if (decoded.hasError()) {
            t_journal.artifactFailed(artifact_id, decoded.error());
            std::cerr << "embedded platform dashboard decompression failed for " << virtual_path << ": " << decoded.error() << "\n";
            return 1;
        }
        const auto written = sgrn::utils::deployment::writeFileAtomic(destination, decoded.value());
        if (written.hasError()) {
            t_journal.artifactFailed(artifact_id, written.error());
            std::cerr << "embedded platform dashboard extraction failed for " << virtual_path << ": " << written.error() << "\n";
            return 1;
        }
        const auto digest = sgrn::utils::deployment::sha256File(destination);
        if (digest.hasError()) {
            t_journal.artifactFailed(artifact_id, digest.error());
            return 1;
        }
        t_journal.artifactDone(artifact_id, digest.value(), "extracted from compressed supervisor asset");
    }
    return 0;
}

// Prompt dashboard assembly happens in xmake: Vite output is compressed into
// prompt_web_assets.hpp. Installation extracts it so the Python prompt service
// can serve /sgrn/prompt/ through the Nginx reverse proxy.
int materializePromptDashboard(const fs::path& t_data_dir, DeploymentJournal& t_journal) {
    const fs::path root = t_data_dir / "prompt" / "dashboard";
    for (const auto& asset : sgrn::deployment::assets::prompt_dashboard::ASSETS) {
        std::string virtual_path(asset.virtual_path);
        while (!virtual_path.empty() && virtual_path.front() == '/')
            virtual_path.erase(virtual_path.begin());
        if (virtual_path.empty()) {
            std::cerr << "embedded prompt dashboard contains an empty asset path\n";
            return 1;
        }
        const fs::path destination = root / virtual_path;
        const std::string artifact_id = "prompt-dashboard." + virtual_path;
        t_journal.artifactStarted(artifact_id, "embedded-prompt-dashboard", "sgrn.rodata:/" + virtual_path, destination.string());
        const auto decoded = sgrn::utils::compression::decompressStringZstd(asset.compressedView(), asset.original_size);
        if (decoded.hasError()) {
            t_journal.artifactFailed(artifact_id, decoded.error());
            std::cerr << "embedded prompt dashboard decompression failed for " << virtual_path << ": " << decoded.error() << "\n";
            return 1;
        }
        const auto written = sgrn::utils::deployment::writeFileAtomic(destination, decoded.value());
        if (written.hasError()) {
            t_journal.artifactFailed(artifact_id, written.error());
            std::cerr << "embedded prompt dashboard extraction failed for " << virtual_path << ": " << written.error() << "\n";
            return 1;
        }
        const auto digest = sgrn::utils::deployment::sha256File(destination);
        if (digest.hasError()) {
            t_journal.artifactFailed(artifact_id, digest.error());
            return 1;
        }
        t_journal.artifactDone(artifact_id, digest.value(), "extracted from compressed supervisor asset");
    }
    return 0;
}

int materializePythonRuntime(const fs::path& t_data_dir, DeploymentJournal& t_journal) {
    const fs::path root = t_data_dir / "runtime" / "python";
    for (const auto& asset : sgrn::deployment::assets::python::ASSETS) {
        const std::string virtual_path(asset.virtual_path);
        const fs::path destination = root / virtual_path;
        const std::string artifact_id = "python." + virtual_path;
        t_journal.artifactStarted(artifact_id, "embedded-python", "sgrn.rodata:" + virtual_path, destination.string());
        const auto decoded = sgrn::utils::compression::decompressStringZstd(asset.compressedView(), asset.original_size);
        if (decoded.hasError()) {
            t_journal.artifactFailed(artifact_id, decoded.error());
            std::cerr << "embedded Python asset decompression failed for " << virtual_path << ": " << decoded.error() << "\n";
            return 1;
        }
        const auto written = sgrn::utils::deployment::writeFileAtomic(destination, decoded.value());
        if (written.hasError()) {
            t_journal.artifactFailed(artifact_id, written.error());
            std::cerr << "embedded Python asset extraction failed for " << virtual_path << ": " << written.error() << "\n";
            return 1;
        }
        const auto digest = sgrn::utils::deployment::sha256File(destination);
        if (digest.hasError()) {
            t_journal.artifactFailed(artifact_id, digest.error());
            return 1;
        }
        t_journal.artifactDone(artifact_id, digest.value(), "extracted from compressed supervisor asset");
    }

    const fs::path python = "/usr/bin/python3";
    if (!fs::is_regular_file(python)) {
        std::cerr << "embedded Python runtimes require /usr/bin/python3\n";
        return 1;
    }
    const std::vector<std::pair<std::string, std::string>> services = {
        {"platform", "SGRN_PLATFORM_DATASTORE_URL=http://127.0.0.1:5000\nSGRN_PLATFORM_GATEWAY_URL=http://"
                     "127.0.0.1:8000\nSGRN_PLATFORM_PROMPT_URL=http://127.0.0.1:8099\n"},
        {"prompt", "SGRN_PROMPT_DATASTORE_URL=http://127.0.0.1:5000\nSGRN_PROMPT_GATEWAY_URL=http://"
                   "127.0.0.1:8000\nSGRN_PROMPT_IDENTITY_PROVIDER=datastore\nSGRN_PROMPT_LLM_MODEL=qwen3:8b\nSGRN_PROMPT_EMBED_MODEL=bge-"
                   "m3\nSGRN_PROMPT_EXECUTION_ENABLED=false\nSGRN_PROMPT_VSTORE_PATH=" +
                       (t_data_dir / "prompt" / "sgrn_vectors.json").string() +
                       "\nSGRN_PROMPT_PROPOSALS_DB=" + (t_data_dir / "prompt" / "sgrn_proposals.sqlite3").string() + "\n"},
        {"semantic",
            "GARAGE_ACCESS_KEY=\nGARAGE_SECRET_KEY=\nSGRN_SEMANTIC_EMBED_MODEL=bge-m3\nSGRN_SEMANTIC_DATABASE_URL=postgresql://"
            "sgrn_datastore@127.0.0.1/sgrn\nSGRN_SEMANTIC_S3_ENDPOINT=http://127.0.0.1:3900\nSGRN_SEMANTIC_S3_BUCKET=sgrn-uploads\n"},
    };
    for (const auto& [name, env] : services) {
        const fs::path package = root / name;
        const fs::path venv = t_data_dir / "venv" / name;
        if (!fs::is_regular_file(package / "pyproject.toml"))
            continue;
        if (run(shellQuote(python) + " -m venv --system-site-packages " + shellQuote(venv)) != 0 ||
            run(shellQuote(venv / "bin" / "python") + " -m pip install -e " + shellQuote(package)) != 0) {
            std::cerr << "Python runtime installation failed for " << name << "\n";
            return 1;
        }
        fs::create_directories(t_data_dir / name);
        if (name == "prompt") {
            fs::create_directories(t_data_dir / "prompt" / "dashboard");
        }
        const fs::path env_path = t_data_dir / (name + ".env");
        // Credentials are operator-owned deployment state. Preserve an
        // existing semantic.env across supervisor installations.
        if (name == "semantic" && fs::is_regular_file(env_path))
            continue;
        const auto written = sgrn::utils::deployment::writeFileAtomic(env_path, env);
        if (written.hasError()) {
            std::cerr << "Python runtime configuration failed for " << name << ": " << written.error() << "\n";
            return 1;
        }
    }
    return 0;
}

int models(const Options& options, DeploymentJournal* journal = nullptr) {
    if (!safeToken(options.llm_model) || !safeToken(options.embedding_model)) {
        std::cerr << "invalid model name\n";
        return 2;
    }
    const auto provision = [&](const std::string& t_id, const std::string& t_model) {
        if (journal)
            journal->artifactStarted(t_id, "ollama-model", t_model, t_model);
        const int rc = run("ollama pull " + t_model);
        if (rc != 0) {
            if (journal)
                journal->artifactFailed(t_id, "ollama pull failed with exit " + std::to_string(rc));
            return rc;
        }
        if (journal)
            journal->artifactDone(t_id, "ollama-managed", "model available after ollama pull");
        return 0;
    };
    const int first = provision("model.llm", options.llm_model);
    if (first != 0)
        return first;
    return provision("model.embedding", options.embedding_model);
}

int stack(const std::string& action, const fs::path& t_data_dir);

std::pair<int, std::string> captureOutput(const std::string& command) {
    std::array<char, 512> buffer{};
    std::string output;
    FILE* pipe = ::popen(command.c_str(), "r");
    if (!pipe)
        return {127, {}};
    while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr)
        output += buffer.data();
    const int status = ::pclose(pipe);
#ifndef _WIN32
    if (WIFEXITED(status))
        return {WEXITSTATUS(status), output};
#endif
    return {status, output};
}

std::string envFileValue(const fs::path& t_env_file, const std::string& t_key) {
    std::ifstream in(t_env_file);
    std::string line;
    const std::string prefix = t_key + "=";
    while (std::getline(in, line)) {
        if (line.starts_with(prefix))
            return line.substr(prefix.size());
    }
    return {};
}

bool setEnvFileValue(const fs::path& t_env_file, const std::string& t_key, const std::string& t_value) {
    std::vector<std::string> lines;
    std::ifstream in(t_env_file);
    std::string line;
    const std::string prefix = t_key + "=";
    bool replaced = false;
    while (std::getline(in, line)) {
        if (line.starts_with(prefix)) {
            line = prefix + t_value;
            replaced = true;
        }
        lines.push_back(std::move(line));
    }
    if (!replaced)
        lines.push_back(prefix + t_value);
    std::string content;
    for (const auto& item : lines)
        content += item + '\n';
    const auto written = sgrn::utils::deployment::writeFileAtomic(t_env_file, content);
    if (written.hasError()) {
        std::cerr << "cannot update " << t_env_file << ": " << written.error() << "\n";
        return false;
    }
    return true;
}

int reindex(const Options& options) {
    if (!safeToken(options.embedding_model)) {
        std::cerr << "invalid embedding model name\n";
        return 2;
    }
    if (run("ollama pull " + shellQuote(fs::path(options.embedding_model))) != 0)
        return 1;

    const fs::path semantic_env = options.data_dir / "semantic.env";
    const fs::path prompt_env = options.data_dir / "prompt.env";
    if (!setEnvFileValue(semantic_env, "SGRN_SEMANTIC_EMBED_MODEL", options.embedding_model))
        return 1;
    if (fs::is_regular_file(prompt_env) && !setEnvFileValue(prompt_env, "SGRN_PROMPT_EMBED_MODEL", options.embedding_model))
        return 1;

    if (fs::exists("/etc/systemd/system/SGRN-prompt.service")) {
        const int prompt_rc = systemctl("restart SGRN-prompt.service");
        if (prompt_rc != 0)
            return prompt_rc;
    }
    std::cout << "Reindexing extracted documents with " << options.embedding_model << "\n";
    return systemctl("start SGRN-semantic-index.service");
}

bool garageReady() {
    return run("curl -fsS --max-time 2 http://127.0.0.1:3903/health >/dev/null 2>&1") == 0;
}

int provisionGarage(const fs::path& t_data_dir) {
    const fs::path config = t_data_dir / "garage" / "garage.toml";
    const std::string garage = "garage -c " + shellQuote(config);
    if (run("command -v garage >/dev/null 2>&1") != 0) {
        std::cerr << "Garage CLI is not on PATH; cannot initialize the local Garage layout automatically.\n";
        return 1;
    }

    const auto status = captureOutput(garage + " status 2>&1");
    if (status.first != 0) {
        std::cerr << "Garage status failed:\n" << status.second;
        return status.first == 0 ? 1 : status.first;
    }
    std::smatch node_match;
    const std::regex node_pattern("(^|\\n)[[:space:]]*([0-9a-f]{16,64})[[:space:]]");
    if (!std::regex_search(status.second, node_match, node_pattern)) {
        std::cerr << "Garage status did not expose a node ID; automatic layout setup stopped.\n" << status.second;
        return 1;
    }
    const std::string node_id = node_match[2].str();

    const auto layout = captureOutput(garage + " layout show 2>&1");
    int current_version = 0;
    std::smatch version_match;
    if (std::regex_search(layout.second, version_match, std::regex("Current cluster layout version[^0-9]*([0-9]+)", std::regex::icase)))
        current_version = std::stoi(version_match[1].str());

    if (status.second.find("NO ROLE ASSIGNED") != std::string::npos) {
        const char* capacity = std::getenv("SGRN_GARAGE_CAPACITY");
        const std::string capacity_value = capacity && *capacity ? capacity : "50G";
        if (run(garage + " layout assign -z dc1 -c " + shellQuote(fs::path(capacity_value)) + " " + node_id) != 0) {
            std::cerr << "Garage layout assignment failed.\n";
            return 1;
        }
    }

    const int target_version = current_version + 1;
    if (run(garage + " layout apply --version " + std::to_string(target_version)) != 0) {
        std::cerr << "Garage layout application failed.\n";
        return 1;
    }

    const std::string access_key = envFileValue(t_data_dir / ".env", "GARAGE_ACCESS_KEY");
    const std::string secret_key = envFileValue(t_data_dir / ".env", "GARAGE_SECRET_KEY");
    if (access_key.empty() || secret_key.empty() || access_key.starts_with("change_me_")) {
        std::cerr << "Garage credentials are missing or still placeholders in " << (t_data_dir / ".env") << ".\n";
        return 1;
    }

    if (run(garage + " key info sgrn-datastore >/dev/null 2>&1") != 0) {
        const std::string import = garage + " key import " + shellQuote(fs::path(access_key)) + " " + shellQuote(fs::path(secret_key)) +
                                   " -n sgrn-datastore --yes";
        if (run(import) != 0) {
            std::cerr << "Garage SGRN access-key import failed.\n";
            return 1;
        }
    }
    if (run(garage + " bucket info sgrn-uploads >/dev/null 2>&1") != 0 && run(garage + " bucket create sgrn-uploads") != 0) {
        std::cerr << "Garage sgrn-uploads bucket creation failed.\n";
        return 1;
    }
    if (run(garage + " bucket allow --read --write sgrn-uploads --key sgrn-datastore") != 0) {
        std::cerr << "Garage sgrn-uploads permission setup failed.\n";
        return 1;
    }
    return 0;
}

int waitForGarage(const fs::path& t_data_dir) {
    constexpr int attempts = 30;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (garageReady())
            return 0;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    const std::string health = captureOutput("curl -sS --max-time 3 http://127.0.0.1:3903/health 2>&1").second;
    if (health.find("Quorum is not available") != std::string::npos || health.find("503") != std::string::npos) {
        std::cerr << "Garage is reachable but has no applied quorum; initializing the single-node layout automatically.\n";
        if (provisionGarage(t_data_dir) == 0) {
            for (int attempt = 0; attempt < attempts; ++attempt) {
                if (garageReady())
                    return 0;
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
    }
    std::cerr << "Garage is reachable but not ready. Health response:\n";
    (void)run("curl -sS --max-time 3 http://127.0.0.1:3903/health || true");
    const fs::path garage_config = t_data_dir / "garage" / "garage.toml";
    std::cerr << "\nGarage quorum/layout is probably not initialized. Run:\n"
              << "  garage -c '" << garage_config.string() << "' status\n"
              << "  garage -c '" << garage_config.string() << "' layout show\n"
              << "  garage -c '" << garage_config.string() << "' layout assign -z dc1 -c 50G <node-id>\n"
              << "  garage -c '" << garage_config.string() << "' layout apply --version 1\n";
    return 1;
}

bool copyDoclingModels(const Options& options, DeploymentJournal& journal) {
    const fs::path target = options.data_dir / "docling" / "models";
    if (fs::is_regular_file(target / "layout_heron.onnx")) {
        for (const fs::directory_entry& item : fs::directory_iterator(target)) {
            if (!item.is_regular_file())
                continue;
            const std::string id = "docling." + item.path().filename().string();
            journal.artifactStarted(id, "docling-model", "existing", item.path().string());
            const auto digest = sgrn::utils::deployment::sha256File(item.path());
            if (digest.hasError()) {
                journal.artifactFailed(id, digest.error());
                return false;
            }
            journal.artifactDone(id, digest.value(), "already staged");
        }
        return true;
    }
    const std::vector<fs::path> candidates = {
        fs::path(std::getenv("DOCLING_RS_MODELS_DIR") ? std::getenv("DOCLING_RS_MODELS_DIR") : ""),
        fs::current_path() / "third_party" / "docling" / ".models",
        fs::path(std::getenv("HOME") ? std::getenv("HOME") : ".") / ".local/share/sgrn/docling/models",
    };
    for (const fs::path& source : candidates) {
        if (source.empty() || source == target || !fs::is_regular_file(source / "layout_heron.onnx"))
            continue;
        fs::create_directories(target);
        for (const fs::directory_entry& item : fs::directory_iterator(source)) {
            const fs::path destination = target / item.path().filename();
            if (!item.is_regular_file())
                continue;
            const std::string id = "docling." + item.path().filename().string();
            journal.artifactStarted(id, "docling-model", item.path().string(), destination.string());
            const auto copied = sgrn::utils::deployment::copyFileAtomic(item.path(), destination);
            if (copied.hasError()) {
                journal.artifactFailed(id, copied.error());
                std::cerr << "warning: Docling model copy failed: " << copied.error() << "\n";
                return false;
            }
            const auto digest = sgrn::utils::deployment::sha256File(destination);
            if (digest.hasError()) {
                journal.artifactFailed(id, digest.error());
                std::cerr << "warning: Docling model hash failed: " << digest.error() << "\n";
                return false;
            }
            journal.artifactDone(id, digest.value());
        }
        std::cout << "Docling models: " << target << "\n";
        return true;
    }
    std::cerr << "warning: Docling models not found; PDF/OCR indexing may be unavailable\n";
    return true;
}

bool garageConfigNeedsRefresh(const fs::path& t_config) {
    std::ifstream in(t_config);
    if (!in)
        return true;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // Older generated configs used [::] while the datastore readiness gate
    // and local SGRN endpoints use IPv4 loopback. Refresh that known shape;
    // operator-edited current configs remain untouched.
    return text.find("api_bind_addr = \"[::]:3903\"") != std::string::npos;
}

int install(const Options& options, const char* argv0) {
    try {
        fs::create_directories(options.data_dir);
        DeploymentLock lock(options.data_dir);
        DeploymentJournal journal(options.data_dir);
        journal.begin();
        ::setenv("SGRN_DATA_DIR", options.data_dir.c_str(), 1);

        journal.phaseStarted("preflight", "locate binaries and prepare data directory");
        if (!copyDoclingModels(options, journal)) {
            journal.failed("preflight", 1, "Docling model artifact preparation failed");
            return 1;
        }
        journal.phaseStarted("runtime", "extract embedded Python services and prepare virtual environments");
        if (materializePythonRuntime(options.data_dir, journal) != 0) {
            journal.failed("runtime", 1, "embedded Python runtime preparation failed");
            return 1;
        }
        journal.phaseDone("runtime", "embedded Python services staged under " + (options.data_dir / "runtime" / "python").string());

        journal.phaseStarted("dashboard", "extract embedded platform dashboard");
        if (materializePlatformDashboard(options.data_dir, journal) != 0) {
            journal.failed("dashboard", 1, "platform dashboard extraction failed");
            return 1;
        }
        journal.phaseDone("dashboard", "platform dashboard staged under " + (options.data_dir / "platform" / "dashboard").string());

        journal.phaseStarted("prompt-dashboard", "extract embedded prompt dashboard");
        if (materializePromptDashboard(options.data_dir, journal) != 0) {
            journal.failed("prompt-dashboard", 1, "prompt dashboard extraction failed");
            return 1;
        }
        journal.phaseDone("prompt-dashboard", "prompt dashboard staged under " + (options.data_dir / "prompt" / "dashboard").string());

        const fs::path self = fs::absolute(argv0);
        const fs::path bin_dir = self.parent_path();
        journal.artifactStarted("binary.sgrn", "binary", self.string(), self.string());
        const auto supervisor_digest = sgrn::utils::deployment::sha256File(self);
        if (supervisor_digest.hasError()) {
            journal.artifactFailed("binary.sgrn", supervisor_digest.error());
            journal.failed("preflight", 1, "cannot hash sgrn supervisor binary");
            return 1;
        }
        journal.artifactDone("binary.sgrn", supervisor_digest.value());
        std::vector<fs::path> datastore_candidates = {
            bin_dir / "sgrn_datastore",
            bin_dir.parent_path() / "linux" / "x86_64" / "release" / "sgrn_datastore",
            bin_dir.parent_path() / "linux" / "x86_64" / "debug" / "sgrn_datastore",
            bin_dir.parent_path() / "sgrn" / "apps" / "datastore" / "sgrn_datastore",
        };
        fs::path datastore;
        for (const fs::path& candidate : datastore_candidates) {
            if (fs::is_regular_file(candidate)) {
                datastore = candidate;
                break;
            }
        }
        if (datastore.empty()) {
            journal.failed("preflight", 1, "missing companion sgrn_datastore binary");
            std::cerr << "missing companion binary; looked beside sgrn, under .build/linux/x86_64/{release,debug}, and under build-tree "
                         "sgrn/apps/datastore\n";
            return 1;
        }
        journal.artifactStarted("binary.sgrn_datastore", "binary", datastore.string(), datastore.string());
        const auto datastore_digest = sgrn::utils::deployment::sha256File(datastore);
        if (datastore_digest.hasError()) {
            journal.artifactFailed("binary.sgrn_datastore", datastore_digest.error());
            journal.failed("preflight", 1, "cannot hash sgrn_datastore binary");
            return 1;
        }
        journal.artifactDone("binary.sgrn_datastore", datastore_digest.value());
        journal.phaseDone("preflight", "datastore=" + datastore.string());

        const std::string env_prefix = "env SGRN_DATA_DIR=" + shellQuote(options.data_dir) + " SGRN_BIN_DIR=" + shellQuote(bin_dir) +
                                       " SGRN_DEFER_SERVICES=1 SGRN_DEV_INSTALL=" +
                                       shellQuote(std::getenv("SGRN_DEV_INSTALL") ? std::getenv("SGRN_DEV_INSTALL") : "0");
        const bool existing_install = fs::is_regular_file(options.data_dir / ".env");
        const std::string init_command = env_prefix + " " + shellQuote(datastore) + " --init";
        journal.phaseStarted("initialize", existing_install ? "existing .env; preserve database" : "initialize secrets and database");
        if (existing_install) {
            std::cout << "Existing SGRN configuration found; skipping database initialization to preserve its data.\n"
                         "For a deliberate database rebuild, run the datastore --init command directly.\n";
        }
#ifndef _WIN32
        int rc = existing_install ? 0 : ((::geteuid() == 0) ? run(init_command) : run("sudo " + init_command));
#else
        int rc = existing_install ? 0 : run(init_command);
#endif
        if (rc != 0) {
            journal.failed("initialize", rc, "datastore --init failed");
            return rc;
        }
        journal.phaseDone("initialize", existing_install ? "skipped; existing installation" : "database initialized");

        journal.phaseStarted("render", "ensure generated configuration exists");
        // Older builds omitted TOML assets, leaving Garage permanently in a
        // restart loop. Regenerate defaults when the Garage config is absent;
        // existing installs keep their live configuration untouched.
        const fs::path garage_config = options.data_dir / "garage" / "garage.toml";
        if (garageConfigNeedsRefresh(garage_config)) {
            const std::string config_command = env_prefix + " " + shellQuote(datastore) + " --generate-config";
#ifndef _WIN32
            rc = (::geteuid() == 0) ? run(config_command) : run("sudo " + config_command);
#else
            rc = run(config_command);
#endif
            if (rc != 0) {
                journal.failed("render", rc, "datastore --generate-config failed");
                return rc;
            }
        }
        journal.phaseDone("render", "configuration staged under " + options.data_dir.string());

        journal.phaseStarted("deploy", "install systemd units and reload daemon");
        const std::string config_command = env_prefix + " " + shellQuote(datastore) + " --config-systemd";
#ifndef _WIN32
        rc = (::geteuid() == 0) ? run(config_command) : run("sudo " + config_command);
#else
        rc = run(config_command);
#endif
        if (rc != 0) {
            journal.failed("deploy", rc, "datastore --config-systemd failed");
            return rc;
        }
        journal.artifactStarted("systemd.generated", "service-set", "sgrn_datastore --config-systemd", "/etc/systemd/system");
        journal.artifactDone("systemd.generated", "managed-by-sgrn", "systemd units reconciled atomically by datastore");
        journal.phaseDone("deploy", "systemd units reconciled");

        journal.phaseStarted("start", "start managed service stack");
        // Bring up the API and dashboard even if model provisioning later fails.
        // The installer must not leave nginx serving 502s just because Ollama is
        // stopped or model downloads are unavailable.
        rc = stack("start", options.data_dir);
        if (rc != 0) {
            journal.failed("start", rc, "managed service stack failed to start");
            return rc;
        }
        journal.phaseDone("start", "managed service stack started");

        journal.phaseStarted("models", "start Ollama and provision configured models");
        // Ollama is an external runtime. Start its system service when installed;
        // if it is already running manually, the subsequent pulls still work.
        (void)systemctl("start ollama.service");
        rc = models(options, &journal);
        if (rc != 0) {
            journal.failed("models", rc, "model provisioning failed; retry with `sgrn models`");
            std::cerr << "The SGRN services are running, but model provisioning failed. "
                         "Start Ollama and run `sgrn models` to retry.\n";
            return rc;
        }
        journal.phaseDone("models", options.llm_model + "," + options.embedding_model);
        rc = systemctl("daemon-reload");
        if (rc != 0) {
            journal.failed("finalize", rc, "systemd daemon-reload failed");
            return rc;
        }
        journal.complete();
        std::cout << "Deployment complete. State: " << options.data_dir / "var" / "deployment.state" << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "deployment aborted: " << error.what() << "\n";
        return 75;
    }
}

std::string managedUnits() {
    // Keep the umbrella unit from recursively starting itself when its
    // ExecStart invokes this binary.
    std::string units = "SGRN-garage.service SGRN-datastore.service SGRN-nginx.service";
    // Platform and prompt are optional Python runtimes. Their units are only
    // deployed after their respective environments exist; do not fail the
    // core API startup because an optional unit has not been installed.
    for (const char* optional : {"SGRN-platform.service", "SGRN-platform-control.service", "SGRN-prompt.service", "SGRN-gateway.service"}) {
        if (fs::is_regular_file(fs::path("/etc/systemd/system") / optional))
            units += " " + std::string(optional);
    }
    return units;
}

int startStack(const fs::path& t_data_dir) {
    int rc = systemctl("enable " + managedUnits());
    if (rc != 0)
        return rc;
    rc = systemctl("start SGRN-garage.service");
    if (rc != 0)
        return rc;
    rc = waitForGarage(t_data_dir);
    if (rc != 0)
        return rc;

    rc = systemctl("start SGRN-nginx.service");
    if (rc != 0)
        return rc;
    rc = systemctl("start SGRN-datastore.service");
    if (rc != 0)
        return rc;

    for (const char* optional : {"SGRN-platform.service", "SGRN-platform-control.service", "SGRN-prompt.service", "SGRN-gateway.service"}) {
        if (fs::is_regular_file(fs::path("/etc/systemd/system") / optional)) {
            rc = systemctl(std::string("start ") + optional);
            if (rc != 0)
                return rc;
        }
    }
    return 0;
}

int stack(const std::string& action, const fs::path& t_data_dir) {
    if (action == "start")
        return startStack(t_data_dir);
    if (action == "restart") {
        int rc = systemctl("stop " + managedUnits());
        if (rc != 0)
            return rc;
        return startStack(t_data_dir);
    }
    return systemctl(action + " " + managedUnits());
}

void report(const Options& options) {
    std::cout << "data_dir=" << options.data_dir << "\n";
    DeploymentJournal(options.data_dir).print();
    run("systemctl --no-pager --plain status sgrn.service");
    run("systemctl --no-pager --plain status SGRN-datastore.service");
    run("systemctl --no-pager --plain status SGRN-gateway.service");
    run("systemctl --no-pager --plain status SGRN-prompt.service");
    run("systemctl --no-pager --plain status SGRN-semantic-index.timer");
    run("ollama list");
}

} // namespace

int main(int argc, char** argv) {
    // Development seeding is enabled only by the explicit `dev` subcommand,
    // never by an inherited environment variable.
    ::unsetenv("SGRN_DEV_INSTALL");
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            usage();
            return 0;
        }
        if (arg == "--data-dir" && i + 1 < argc) {
            options.data_dir = argv[++i];
            continue;
        }
        if (arg == "--llm-model" && i + 1 < argc) {
            options.llm_model = argv[++i];
            continue;
        }
        if (arg == "--embedding-model" && i + 1 < argc) {
            options.embedding_model = argv[++i];
            continue;
        }
        if (arg.starts_with("--")) {
            std::cerr << "unknown option: " << arg << "\n";
            return 2;
        }
        if (arg == "dev") {
            ::setenv("SGRN_DEV_INSTALL", "1", 1);
        }
        options.command = arg;
    }

    if (options.command == "help") {
        usage();
        return 0;
    }
    if (options.command == "dev") {
        // `sgrn dev install` is intentionally explicit. It uses the normal
        // deployment pipeline but enables only the development SQL fixtures.
        ::setenv("SGRN_DEV_INSTALL", "1", 1);
        options.command = "install";
    }
    if (options.command == "install")
        return install(options, argv[0]);
    if (options.command == "models")
        return models(options);
    if (options.command == "index")
        return run("systemctl start SGRN-semantic-index.service");
    if (options.command == "reindex")
        return reindex(options);
    if (options.command == "start" || options.command == "stop" || options.command == "restart")
        return stack(options.command, options.data_dir);
    if (options.command == "status") {
        report(options);
        return 0;
    }
    std::cerr << "unknown command: " << options.command << "\n";
    usage();
    return 2;
}
