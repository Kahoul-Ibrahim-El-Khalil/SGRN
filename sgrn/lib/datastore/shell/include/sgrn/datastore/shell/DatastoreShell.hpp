#pragma once
// DatastoreShell.hpp — AngelScript-powered administration shell for the SGRN datastore API.

#include <sgrn/AngelScriptEngine.hpp>
#include <sgrn/Result.hpp>
#include <sgrn/datastore/client/Client.hpp>
#include <sgrn/datastore/client/StorageClient.hpp>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sgrn::datastore::shell
{

/// Connection defaults from CLI flags / environment variables.
struct ConnDefaults {
    std::string url;
    std::string token;
    std::string secret;
    std::string email;
    std::string password;
    std::string session_token;
};

class DatastoreShell : public sgrn::scripting::AngelScriptEngine {
public:
    DatastoreShell();

    /// Set connection defaults (from CLI flags / env vars).
    void setDefaults(ConnDefaults t_def);

    /// Auto-connect using current defaults (for one-shot mode).
    bool autoConnect();

    /// Dispatch a single line of input: expansion, shell escapes, pipelines,
    /// then builtins. Returns exit status; -1 means quit, 127 means "not a
    /// shell line" (caller falls through to AngelScript evaluation).
    int dispatchLine(const std::string& t_text);

    /// Run a one-shot command from pre-parsed words.  Returns exit status.
    int runOneShot(const std::vector<std::string>& t_words);

    /// True when a backend session is active.
    bool connected() const;

    /// Build the prompt string for the REPL.
    std::string promptString() const;

    /// Execute an AngelScript batch script file.
    void runScript(const std::string& t_filename);

    /// Display help text.
    void printHelp();
    void showHelp() const override;

    static size_t editDistance(const std::string& t_a, const std::string& t_b);

    /// Tab completion generator for REPL.
    std::vector<std::string> generateCompletions(const std::string& t_line_buffer, const std::string& t_text, int t_start);
#ifndef _WIN32
    static char** completionDispatch(const char* tp_text, int t_start, int t_end);
#endif

protected:
    void onStart() override;
    std::string getPrompt() const override;
    bool handleMetaCommand(const std::string& t_line) override;

private:
    // ── shell state ─────────────────────────────────────────────────────────
    std::unique_ptr<sgrn::datastore::client::DatastoreClient> client_;
    std::unique_ptr<sgrn::datastore::client::StorageClient> storage_;
    std::string url_;
    std::string cwd_{"/"};
    sgrn::datastore::client::StorageScope scope_{sgrn::datastore::client::StorageScope::Auto};
    std::string auth_desc_{"-"};
    ConnDefaults defaults_;
    int last_exit_code_{0};

    // ── path resolution ─────────────────────────────────────────────────────
    struct Resolved {
        std::optional<int64_t> id;
        sgrn::datastore::client::DriveItemType type{sgrn::datastore::client::DriveItemType::File};
        bool is_dir{false};
    };

    static std::vector<std::string> splitWords(const std::string& t_line);
    struct ScopedPath {
        std::string path;
        sgrn::datastore::client::StorageScope scope;
    };
    ScopedPath resolveScopedPath(const std::string& t_arg) const;
    std::string normalizePath(const std::string& t_arg);
    static std::string baseName(const std::string& t_path);
    static std::string dirName(const std::string& t_path);
    static std::string humanBytes(int64_t t_bytes);
    sgrn::Result<std::optional<Resolved>> resolve(
        const std::string& t_abs, std::optional<sgrn::datastore::client::StorageScope> t_scope = std::nullopt);
    static sgrn::Result<void> requireId(const std::string& t_path, const Resolved& t_hit);
    sgrn::Result<uint64_t> duRecursive(const std::string& t_abs);
    sgrn::Result<void> treeRecursive(const std::string& t_abs, const std::string& t_prefix);

    // ── connection helpers ───────────────────────────────────────────────────
    sgrn::Result<void> establish(sgrn::datastore::client::DatastoreClientConfig t_cfg, const std::string& t_desc);
    static std::string promptVisibleInput(const std::string& t_prompt);
    static std::string promptSecretInput(const std::string& t_prompt);
    sgrn::Result<int64_t> resolveServiceId(const std::string& t_ref);
    static std::string maskSecret(const std::string& t_secret);
    static std::optional<sgrn::datastore::client::StorageScope> parseScope(const std::string& t_name);

    // ── command implementations ─────────────────────────────────────────────
    sgrn::Result<void> cmdConnect(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdLogin(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdLogout();
    sgrn::Result<void> cmdOrgs();
    sgrn::Result<void> cmdDomains(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdStatuses(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdUsers();
    sgrn::Result<void> cmdUseradd(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdServices();
    sgrn::Result<void> cmdServiceAdd(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdServiceRotate(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdPasswd(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdWhoami();
    sgrn::Result<void> cmdStats();
    sgrn::Result<void> cmdInfo();
    sgrn::Result<void> cmdStorageOverview(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdStorageOrphans(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdStoragePurge(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdStorageSearch(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdLs(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdCd(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdCat(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdGet(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdPut(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdMkdir(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdMv(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdCp(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdRm(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdTree(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdDu(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdSession();
    sgrn::Result<void> cmdScope(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdSwitch(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdZip(const std::vector<std::string>& t_args);
    // File version history
    sgrn::Result<void> cmdVersions(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdVersionGet(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdVersionRestore(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdVersionPrune(const std::vector<std::string>& t_args);
    // Resumable upload
    sgrn::Result<void> cmdRput(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdUploadStatus(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdUploadAbort(const std::vector<std::string>& t_args);
    // Live sessions & webhooks (admin)
    sgrn::Result<void> cmdSessions();
    sgrn::Result<void> cmdWebhooks();
    sgrn::Result<void> cmdWebhookAdd(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdWebhookDel(const std::vector<std::string>& t_args);
    // Domain permissions & governance (admin)
    sgrn::Result<void> cmdPerms(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdPermGrant(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdPermRevoke(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdRoles(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdRoleAssign(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdRoleRevoke(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdIndexAcl(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdAdminAssign(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdAuditVerify(const std::vector<std::string>& t_args);
    // Indexing & search
    sgrn::Result<void> cmdIndexStatus(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdIndexQueue(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdIndexBootstrap(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdIndexFile(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdIndexPending(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdIndexRm(const std::vector<std::string>& t_args);
    sgrn::Result<void> cmdSearch(const std::vector<std::string>& t_args);
    int dispatch(const std::vector<std::string>& t_words);

    // ── shell escape & process piping ─────────────────────────────────────
    void runShellCommand(const std::string& t_cmd);
    static std::string pipeToProcess(const std::string& t_input, const std::string& t_cmd);
    int executePipeline(const std::string& t_line);
    void setReplVariable(const std::string& t_var_name, const std::string& t_val);

    // ── AngelScript binding registration ────────────────────────────────────
    void registerBindings();

    // AS wrapper methods (registered as global functions via asCALL_THISCALL_ASGLOBAL)
    void as_connectService(const std::string& t_url, const std::string& t_token, const std::string& t_secret);
    void as_loginUser(const std::string& t_url, const std::string& t_email, const std::string& t_password);
    void as_logout();
    std::string as_createUser(const std::string& t_first, const std::string& t_family, const std::string& t_email,
        const std::string& t_password, const std::string& t_org, const std::string& t_status);
    void as_listUsers();
    std::string as_createService(const std::string& t_name, const std::string& t_org);
    void as_listServices();
    std::string as_rotateServiceToken(const std::string& t_name_or_id);
    void as_listOrgs();
    void as_listDomains();
    void as_listStatuses(const std::string& t_org);
    std::string as_whoami();
    std::string as_storageStats();
    std::string as_storageInfo();
    void as_changePassword(const std::string& t_old_pw, const std::string& t_new_pw);
    void as_setScope(const std::string& t_name);
    std::string as_getScope();
    std::string as_currentPath();
    void as_sessionInfo();
    bool as_isConnected();
    std::string as_cat(const std::string& t_remote_path);
    std::string as_pipe(const std::string& t_input, const std::string& t_shell_cmd);
    std::string as_exec(const std::string& t_shell_cmd, const std::string& t_input);
    // Resumable upload AS bindings
    std::string as_rput(const std::string& t_local, const std::string& t_remote, int64_t t_chunk_size, bool t_encrypt = false);
    // Admin AS bindings
    std::string as_sessions();
    std::string as_webhooks();
    std::string as_webhookAdd(const std::string& t_url, const std::string& t_secret);
    std::string as_webhookDel(int32_t t_id);
};

} // namespace sgrn::datastore::shell

namespace sgrn::datastore_shell
{
using namespace sgrn::datastore::shell;
}
