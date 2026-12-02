
// DatastoreShell.cpp — Implementation of AngelScript-powered datastore shell
#include "render-kit.hpp"
#include <sgrn/datastore/shell/DatastoreShell.hpp>

namespace sgrn::datastore::shell
{
void DatastoreShell::printHelp() {
    auto section = [](std::string_view title) { fmt::print(styleAccent(), "\n{}\n", title); };

    fmt::print(styleHeader(), "datastore-shell");
    fmt::print(styleDim(), " — SGRN Datastore CLI & AngelScript REPL\n");

    section("Shell Commands");
    const std::vector<std::vector<std::string>> cmd_rows = {
        {"Session", "connect [--url URL] [--email E --password P]", "sign in (--insecure / --ca-cert supported)"},
        {"", "connect --token T --secret S | --session-token S", "sign in as automated service or token"},
        {"", "login [--email E]", "interactive user sign-in (password hidden)"},
        {"", "session | whoami | logout", "inspect session or sign out"},
        {"", "passwd [--old O --new N]", "change password (min 8 chars)"},
        {"", "scope [personal|users|automated-services|domain]", "show or switch namespace scope"},
        {"Drive", "ls [PATH]  |  tree [PATH]  |  du [PATH]", "list folders/files or recursive usage"},
        {"", "cd <PATH>  |  pwd  |  mkdir <PATH>", "navigate or create virtual folders"},
        {"", "mv <SRC> <DST>  |  rm [-r] <PATH>", "move/rename or delete files/folders"},
        {"", "cat <FILE>  |  get <REMOTE> [LOCAL]", "print or download a file"},
        {"", "put <LOCAL> [REMOTE]  |  zip <DIR> [LOCAL.zip]", "upload a file or download folder as ZIP"},
        {"", "rput <LOCAL> [REMOTE] [--chunk-size B] [--encrypt]", "resumable chunked upload with progress"},
        {"", "upload-status <ID>  |  upload-abort <ID>", "inspect or cancel resumable upload"},
        {"Versioning", "versions <FILE>", "list immutable versions (newest first)"},
        {"", "version-get <FILE> <N> [LOCAL]", "download historical version N"},
        {"", "version-restore <FILE> <N> [--comment TEXT]", "promote version N to new current"},
        {"", "version-prune <FILE> --keep N [--execute]", "prune older versions (dry-run by default)"},
        {"Search", "search <QUERY> [--domain D] [--mode fts|trigram]", "full-text or trigram document search"},
        {"", "index-status | index-queue | index-bootstrap", "inspect or populate indexing queue"},
        {"", "index-file <ID|PATH> [--force] | index-pending", "extract & index documents"},
        {"", "index-rm <ID|PATH>", "remove document from search index"},
        {"Admin", "orgs | domains | statuses <ORG>", "list organisations, domains, or statuses"},
        {"", "users | useradd ...", "list or register users"},
        {"", "services | service-add ... | service-token-rotate", "manage automated services & tokens"},
        {"", "perms | perm-grant ... | perm-revoke <ID>", "manage domain permissions"},
        {"", "sessions | webhooks | webhook-add | webhook-del", "live sessions & event webhooks"},
        {"", "storage-overview | storage-orphans | storage-purge", "Garage vs DB census & orphan cleanup"},
        {"", "storage-search <HASH | --prefix P> | stats | info", "hash lookup, stats & server constraints"},
        {"Scripting", "!<cmd>  |  <cmd> | <cmd> [> FILE|VAR]  |  $VAR", "shell escape, pipelines & REPL variables"},
        {"", "help  |  quit | exit", "show this help or exit"},
    };
    printTable({"Category", "Command", "Description"}, cmd_rows, {}, {styleWarn(), styleDir(), styleDim()});

    section("AngelScript Functions & Admin API");
    const std::vector<std::vector<std::string>> api_rows = {
        {"connectService(url, token, secret)", "sign in as automated service"},
        {"loginUser(url, email, password)", "sign in with email and password"},
        {"logout()", "close current session"},
        {"whoami() -> string", "current authenticated identity"},
        {"sessionInfo()", "print active session details"},
        {"isConnected() -> bool", "check active connection state"},
        {"changePassword(oldPw, newPw)", "update user password"},
        {"setScope(scopeName) / getScope() -> string", "switch or query namespace scope"},
        {"currentPath() -> string", "current virtual drive working directory"},
        {"rput(localPath, remotePath, chunkSizeBytes, encrypt=false) -> string", "resumable chunked upload"},
        {"createUser(first, family, email, pw, org, status) -> string", "register user (admin)"},
        {"listUsers() / listOrgs() / listDomains() / listStatuses(org)", "query directory entities (admin)"},
        {"createService(name, org) / listServices() / rotateServiceToken(id)", "manage automated services (admin)"},
        {"storageStats() -> string / storageInfo() -> string", "storage usage & server constraints"},
        {"sessions() -> string", "live session JSON (admin)"},
        {"webhooks() -> string", "webhook list JSON (admin)"},
        {"webhookAdd(url, secret) -> string", "register webhook (admin)"},
        {"webhookDel(id)", "remove webhook by ID (admin)"},
    };
    printTable({"Function", "Description"}, api_rows, {}, {styleString(), styleDim()});

    section("CLI & Environment");
    const std::vector<std::vector<std::string>> env_rows = {
        {"Script Execution", "datastore-shell script.as [args...]"},
        {"Environment Vars", "SGRN_DATASTORE_URL, TOKEN, SECRET, EMAIL, PASSWORD, SESSION_TOKEN"},
    };
    printTable({"Topic", "Usage"}, env_rows, {}, {styleWarn(), styleDim()});
}

} // namespace sgrn::datastore::shell
