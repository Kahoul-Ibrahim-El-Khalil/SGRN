// =============================================================================
// Datastore.cpp — SGRN Datastore cloud/storage sync bindings for AngelScript
//
// Wraps sgrn::datastore::client::DatastoreClient & StorageClient so s7shell
// scripts can authenticate with an SGRN Datastore server, upload/download
// files or in-memory snapshots, list remote Drive paths, and drain local
// Persistence WAL directories (<dir>/unsynced -> <dir>/synced).
//
//   DatastoreClient@ ds = DatastoreClient(
//       "https://datastore.example.com",
//       getEnv("DS_PUBLIC_TOKEN"),
//       getEnv("DS_PRIVATE_TOKEN"));
//   if (ds.connect()) {
//       ds.syncDir("./wal", "/plant-a/wal");
//   }
// =============================================================================

#include <sgrn/datastore/client/Client.hpp>
#include <sgrn/s7shell/bindings/registration.hpp>
#include <sgrn/utils/json-serialization.hpp>

#include <fmt/color.h>
#include <fmt/format.h>
#include <algorithm>
#include <angelscript.h>
#include <cctype>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace sgrn::s7shell::bindings
{

namespace fs = std::filesystem;
using sgrn::datastore::client::AuthMode;
using sgrn::datastore::client::AutomatedServiceConfig;
using sgrn::datastore::client::DatastoreClient;
using sgrn::datastore::client::TransferOutcome;
using sgrn::s7shell::AngelScriptObject;

namespace
{

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool isAlreadyStoredDetail(const std::string& t_detail) {
    const std::string lower = toLowerCopy(t_detail);
    return lower.find("duplicate") != std::string::npos || lower.find("already exists") != std::string::npos;
}

std::string joinRemotePath(const std::string& t_prefix, const std::string& t_rel) {
    std::string prefix = t_prefix;
    while (!prefix.empty() && prefix.back() == '/')
        prefix.pop_back();
    std::string rel = t_rel;
    std::replace(rel.begin(), rel.end(), '\\', '/');
    while (!rel.empty() && rel.front() == '/')
        rel.erase(rel.begin());
    if (prefix.empty())
        return "/" + rel;
    if (rel.empty())
        return prefix;
    return prefix + "/" + rel;
}

} // namespace

class DatastoreClientWrapper : public AngelScriptObject {
public:
    DatastoreClientWrapper(std::string t_url, std::string t_public_token, std::string t_private_token) {
        cfg_.backend_url = std::move(t_url);
        cfg_.auth_mode = AuthMode::AutomatedService;
        cfg_.public_token = std::move(t_public_token);
        cfg_.private_token = std::move(t_private_token);
    }

    DatastoreClientWrapper(std::string t_url, std::string t_session_token) {
        cfg_.backend_url = std::move(t_url);
        cfg_.auth_mode = AuthMode::SessionToken;
        cfg_.session_token = std::move(t_session_token);
    }

    ~DatastoreClientWrapper() {
        disconnect();
    }

    std::string url() const {
        std::lock_guard<std::mutex> lock(mu_);
        return cfg_.backend_url;
    }

    std::string lastError() const {
        std::lock_guard<std::mutex> lock(mu_);
        return last_error_;
    }

    void setUserAuth(const std::string& t_email, const std::string& t_password) {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.auth_mode = AuthMode::UserPassword;
        cfg_.email = t_email;
        cfg_.password = t_password;
        client_.reset();
    }

    void setVerifyTls(bool t_verify) {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.verify_tls = t_verify;
        client_.reset();
    }

    void setCaCert(const std::string& t_ca_path) {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.ca_cert_path = t_ca_path;
        client_.reset();
    }

    void setTimeout(uint32_t t_timeout_ms) {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.storage_timeout_s = static_cast<double>(t_timeout_ms) / 1000.0;
        client_.reset();
    }

    bool connect() {
        std::lock_guard<std::mutex> lock(mu_);
        return ensureConnectedLocked();
    }

    bool isConnected() const {
        std::lock_guard<std::mutex> lock(mu_);
        return client_ && client_->hasSessionToken();
    }

    void disconnect() {
        std::lock_guard<std::mutex> lock(mu_);
        if (client_) {
            (void)client_->signOut();
            client_.reset();
        }
    }

    bool upload(const std::string& t_remote_path, const std::string& t_local_path) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureConnectedLocked())
            return false;
        const TransferOutcome outcome = client_->storage().upload(t_remote_path, t_local_path);
        if (!outcome.ok && !isAlreadyStoredDetail(outcome.detail)) {
            last_error_ = outcome.detail.empty() ? "upload failed" : outcome.detail;
            return false;
        }
        last_error_.clear();
        return true;
    }

    bool uploadText(const std::string& t_remote_path, const std::string& t_content) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureConnectedLocked())
            return false;
        const auto res = client_->doUpload(t_remote_path, t_content);
        if (!res.ok && !isAlreadyStoredDetail(res.message)) {
            last_error_ = res.message.empty() ? fmt::format("upload failed (HTTP {})", res.http_status) : res.message;
            return false;
        }
        last_error_.clear();
        return true;
    }

    bool download(const std::string& t_remote_path, const std::string& t_local_path) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureConnectedLocked())
            return false;
        const TransferOutcome outcome = client_->storage().download(t_remote_path, t_local_path);
        if (!outcome.ok) {
            last_error_ = outcome.detail.empty() ? "download failed" : outcome.detail;
            return false;
        }
        last_error_.clear();
        return true;
    }

    bool mkdir(const std::string& t_remote_path) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureConnectedLocked())
            return false;
        if (!client_->storage().createDirectory(t_remote_path)) {
            last_error_ = fmt::format("failed to create remote directory '{}'", t_remote_path);
            return false;
        }
        last_error_.clear();
        return true;
    }

    std::string list(const std::string& t_remote_path) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureConnectedLocked())
            return "{}";
        auto res = client_->storage().tryListDrive(t_remote_path.empty() ? "/" : t_remote_path);
        if (res.hasError()) {
            last_error_ = res.error();
            return "{}";
        }
        auto json = sgrn::json::write(res.value());
        if (json.hasError()) {
            last_error_ = json.error().what();
            return "{}";
        }
        last_error_.clear();
        return json.value();
    }

    /// Scan `localDir/unsynced` (or `localDir` directly if `unsynced/` does not exist)
    /// and upload every regular file under `<remotePrefix>/<relative>`, moving
    /// uploaded files to `<localDir>/synced/<relative>`. Returns uploaded count or -1.
    int syncDir(const std::string& t_local_dir, const std::string& t_remote_prefix) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!ensureConnectedLocked())
            return -1;

        std::error_code ec;
        const fs::path base(t_local_dir);
        if (!fs::exists(base, ec) || !fs::is_directory(base, ec)) {
            last_error_ = fmt::format("local directory does not exist: {}", t_local_dir);
            return -1;
        }

        const fs::path unsynced_dir = base / "unsynced";
        const fs::path synced_dir = base / "synced";
        const fs::path scan_root = fs::is_directory(unsynced_dir, ec) ? unsynced_dir : base;

        std::vector<fs::path> files;
        for (const auto& entry : fs::recursive_directory_iterator(scan_root, ec)) {
            if (ec)
                break;
            if (!entry.is_regular_file(ec))
                continue;
            // When scanning base directly, skip synced/ outputs.
            if (scan_root == base) {
                const fs::path rel = fs::relative(entry.path(), base, ec);
                if (!ec && !rel.empty() && *rel.begin() == "synced")
                    continue;
            }
            files.push_back(entry.path());
        }
        if (ec) {
            last_error_ = fmt::format("directory scan failed: {}", ec.message());
            return -1;
        }
        std::sort(files.begin(), files.end());

        int uploaded = 0;
        for (const auto& local_file : files) {
            const fs::path rel = fs::relative(local_file, scan_root, ec);
            if (ec) {
                last_error_ = ec.message();
                return -1;
            }
            const std::string remote = joinRemotePath(t_remote_prefix, rel.string());
            const TransferOutcome outcome = client_->storage().upload(remote, local_file.string());
            if (!outcome.ok && !isAlreadyStoredDetail(outcome.detail)) {
                last_error_ = outcome.detail.empty() ? fmt::format("upload failed for {}", local_file.string()) : outcome.detail;
                return uploaded > 0 ? uploaded : -1;
            }

            const fs::path dest = synced_dir / rel;
            fs::create_directories(dest.parent_path(), ec);
            if (!ec) {
                fs::rename(local_file, dest, ec);
            }
            if (ec) {
                last_error_ = fmt::format("uploaded {} but failed to move to synced: {}", local_file.string(), ec.message());
                return -1;
            }
            ++uploaded;
        }

        last_error_.clear();
        return uploaded;
    }

private:
    bool ensureConnectedLocked() {
        if (cfg_.backend_url.empty()) {
            last_error_ = "Datastore URL is empty";
            return false;
        }
        if (!client_) {
            client_ = std::make_unique<DatastoreClient>(cfg_);
        }
        if (client_->hasSessionToken()) {
            last_error_.clear();
            return true;
        }
        if (!client_->signIn()) {
            last_error_ = fmt::format("signIn failed for {}", cfg_.backend_url);
            return false;
        }
        last_error_.clear();
        return true;
    }

    AutomatedServiceConfig cfg_;
    mutable std::mutex mu_;
    std::unique_ptr<DatastoreClient> client_;
    std::string last_error_;
};

static DatastoreClientWrapper* DatastoreClient_ServiceFactory(
    const std::string& t_url, const std::string& t_public_token, const std::string& t_private_token) {
    if (t_url.empty()) {
        if (auto* p_ctx = asGetActiveContext())
            p_ctx->SetException("DatastoreClient: URL must not be empty");
        return nullptr;
    }
    return new DatastoreClientWrapper(t_url, t_public_token, t_private_token);
}

static DatastoreClientWrapper* DatastoreClient_SessionFactory(const std::string& t_url, const std::string& t_session_token) {
    if (t_url.empty()) {
        if (auto* p_ctx = asGetActiveContext())
            p_ctx->SetException("DatastoreClient: URL must not be empty");
        return nullptr;
    }
    return new DatastoreClientWrapper(t_url, t_session_token);
}

Result<void, std::string> registerDatastoreTypes(asIScriptEngine* tp_engine) {
    int r = 0;

    SGRN_AS_TYPE(tp_engine, "DatastoreClient");
    SGRN_AS_REFCOUNTED(tp_engine, "DatastoreClient", DatastoreClientWrapper);

    SGRN_AS_REG(tp_engine->RegisterObjectBehaviour("DatastoreClient", asBEHAVE_FACTORY,
        "DatastoreClient@ f(const string &in, const string &in, const string &in)", asFUNCTION(DatastoreClient_ServiceFactory),
        asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterObjectBehaviour("DatastoreClient", asBEHAVE_FACTORY,
        "DatastoreClient@ f(const string &in, const string &in)", asFUNCTION(DatastoreClient_SessionFactory), asCALL_CDECL));

    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("DatastoreClient", "string url() const", asMETHOD(DatastoreClientWrapper, url), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "string lastError() const", asMETHOD(DatastoreClientWrapper, lastError), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("DatastoreClient", "void setUserAuth(const string &in, const string &in)",
        asMETHOD(DatastoreClientWrapper, setUserAuth), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "void setVerifyTls(bool)", asMETHOD(DatastoreClientWrapper, setVerifyTls), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "void setCaCert(const string &in)", asMETHOD(DatastoreClientWrapper, setCaCert), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "void setTimeout(uint)", asMETHOD(DatastoreClientWrapper, setTimeout), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("DatastoreClient", "bool connect()", asMETHOD(DatastoreClientWrapper, connect), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "bool isConnected() const", asMETHOD(DatastoreClientWrapper, isConnected), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "void disconnect()", asMETHOD(DatastoreClientWrapper, disconnect), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "bool upload(const string &in, const string &in)", asMETHOD(DatastoreClientWrapper, upload), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("DatastoreClient", "bool uploadText(const string &in, const string &in)",
        asMETHOD(DatastoreClientWrapper, uploadText), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("DatastoreClient", "bool download(const string &in, const string &in)",
        asMETHOD(DatastoreClientWrapper, download), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "bool mkdir(const string &in)", asMETHOD(DatastoreClientWrapper, mkdir), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod(
        "DatastoreClient", "string list(const string &in path = \"/\")", asMETHOD(DatastoreClientWrapper, list), asCALL_THISCALL));
    SGRN_AS_REG(
        tp_engine->RegisterObjectMethod("DatastoreClient", "int syncDir(const string &in, const string &in remotePrefix = \"/telemetry\")",
            asMETHOD(DatastoreClientWrapper, syncDir), asCALL_THISCALL));

    return {};
}

} // namespace sgrn::s7shell::bindings
