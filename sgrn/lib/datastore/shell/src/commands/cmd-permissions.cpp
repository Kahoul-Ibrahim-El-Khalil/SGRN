// cmd-permissions.cpp — domain permission administration (read, write, delete, index, search).
#include "../shell-common.hpp"

#include <sgrn/utils/glaze.hpp>

namespace sgrn::datastore::shell
{

namespace
{

struct PermissionRow {
    int64_t id{0};
    int32_t user_id{0};
    std::string email;
    std::string organisation;
    std::string domain;
    std::string allowed_subpath;
    bool can_read{false};
    bool can_write{false};
    bool can_delete{false};
    bool can_index{false};
    bool can_search{false};
    std::optional<std::string> note;
};

struct PermissionListResponse {
    std::vector<PermissionRow> permissions;
    int64_t count{0};
};

struct GrantPermissionBody {
    std::optional<int32_t> user_id;
    std::optional<std::string> email;
    std::string domain;
    std::optional<std::string> organisation;
    std::string allowed_subpath{"/"};
    bool can_read{true};
    bool can_write{true};
    bool can_delete{false};
    bool can_index{false};
    bool can_search{true};
};

struct RevokePermissionResponse {
    std::string revoked;
    std::optional<std::string> warning;
};

// Glaze reflection requires namespace-scope types (no local classes).
struct RoleTargetBody {
    int32_t role_id{0};
    std::optional<int32_t> user_id;
};

struct AdminAssignmentBody {
    int32_t user_id{0};
    std::string scope;
    std::optional<int32_t> domain_id;
    bool can_manage_users{true};
    bool can_manage_keys{true};
};

std::string urlEncode(const std::string& t_val) {
    std::string out;
    out.reserve(t_val.size());
    for (unsigned char c : t_val) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out += fmt::format("%{:02X}", c);
        }
    }
    return out;
}

/// --name sets the value, --no-name clears it (and wins when both are given).
void applyToggle(const std::vector<std::string>& t_args, const std::string& t_name, bool& t_value) {
    if (shellHasFlag(t_args, "--" + t_name))
        t_value = true;
    if (shellHasFlag(t_args, "--no-" + t_name))
        t_value = false;
}

Result<void> printResponse(const sgrn::json::Value& t_doc, const char* t_failure) {
    RETURN_ERROR_IF(t_doc.is_null(), t_failure);
    fmt::print("{}\n", sgrn::json::write(t_doc).value_or("{}"));
    return {};
}

template <typename Client>
Result<void> changeRole(Client& t_client, const std::vector<std::string>& t_args, const std::string& t_verb) {
    RETURN_ERROR_IF(t_args.size() < 2, fmt::format("usage: role-{} <ROLE-ID> <USER-ID>", t_verb));
    const std::optional<int32_t> role_id = parseInt<int32_t>(t_args[0]);
    const std::optional<int32_t> user_id = parseInt<int32_t>(t_args[1]);
    RETURN_ERROR_IF(!role_id || !user_id, "role_id and user_id must be integers");
    RoleTargetBody body;
    body.role_id = *role_id;
    body.user_id = *user_id;
    const sgrn::json::Value doc = t_client.makeRequest("POST", "/api/v1/admin/roles/" + t_verb, sgrn::json::write(body).value_or("{}"));
    return printResponse(doc, t_verb == "assign" ? "role-assign failed" : "role-revoke failed");
}

} // namespace

Result<void> DatastoreShell::cmdPerms(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    std::string query;
    auto appendParam = [&](const std::string& k, const std::string& v) {
        if (v.empty())
            return;
        query += (query.empty() ? "?" : "&");
        query += k + "=" + urlEncode(v);
    };

    appendParam("email", shellFlag(t_args, "--email"));
    appendParam("domain", shellFlag(t_args, "--domain"));
    appendParam("user_id", shellFlag(t_args, "--user-id"));
    appendParam("organisation", shellFlag(t_args, "--org"));
    appendParam("limit", shellFlag(t_args, "--limit"));

    Result<PermissionListResponse, std::string> res =
        client_->makeTypedRequest<PermissionListResponse>("GET", "/api/v1/admin/permissions" + query);
    RETURN_IF(res.hasError(), res.error());

    if (res.value().permissions.empty()) {
        fmt::print("(no domain permissions)\n");
        return {};
    }

    std::vector<std::vector<std::string>> rows;
    rows.reserve(res.value().permissions.size());
    for (const PermissionRow& p : res.value().permissions) {
        rows.push_back({
            std::to_string(p.id),
            p.email.empty() ? ("#" + std::to_string(p.user_id)) : p.email,
            p.organisation,
            p.domain,
            p.allowed_subpath,
            p.can_read ? "yes" : "-",
            p.can_write ? "yes" : "-",
            p.can_delete ? "yes" : "-",
            p.can_index ? "yes" : "-",
            p.can_search ? "yes" : "-",
        });
    }
    printTable({"ID", "USER", "ORG", "DOMAIN", "SUBPATH", "READ", "WRITE", "DELETE", "INDEX", "SEARCH"}, std::move(rows), {0});
    return {};
}

Result<void> DatastoreShell::cmdPermGrant(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");

    std::vector<std::string> pos = shellPositionals(t_args, {"--subpath", "--org"});
    RETURN_ERROR_IF(pos.size() < 2,
        "usage: perm-grant <USER-ID-or-EMAIL> <DOMAIN> [--subpath P] [--org O] "
        "[--read|--no-read] [--write|--no-write] [--delete|--no-delete] [--index|--no-index] [--search|--no-search]");

    GrantPermissionBody body;
    const std::string& target = pos[0];
    if (const std::optional<int32_t> id = parseInt<int32_t>(target); id && *id > 0) {
        body.user_id = *id;
    } else {
        body.email = target;
    }

    body.domain = pos[1];
    if (std::string sp = shellFlag(t_args, "--subpath"); !sp.empty())
        body.allowed_subpath = sp;
    if (std::string org = shellFlag(t_args, "--org"); !org.empty())
        body.organisation = org;

    applyToggle(t_args, "read", body.can_read);
    applyToggle(t_args, "write", body.can_write);
    applyToggle(t_args, "delete", body.can_delete);
    applyToggle(t_args, "index", body.can_index);
    applyToggle(t_args, "search", body.can_search);

    Result<std::string, sgrn::json::JsonError> payload = sgrn::json::writeOmitNull(body);
    RETURN_IF(payload.hasError(), Error("Failed to serialize request"));

    Result<PermissionRow, std::string> res = client_->makeTypedRequest<PermissionRow>("POST", "/api/v1/admin/permissions", payload.value());
    RETURN_IF(res.hasError(), res.error());

    const PermissionRow& r = res.value();
    fmt::print("granted permission #{} for {} on {} ({}): read={} write={} delete={} index={} search={}\n", r.id,
        r.email.empty() ? ("user #" + std::to_string(r.user_id)) : r.email, r.domain, r.allowed_subpath, r.can_read ? "yes" : "no",
        r.can_write ? "yes" : "no", r.can_delete ? "yes" : "no", r.can_index ? "yes" : "no", r.can_search ? "yes" : "no");
    if (r.note && !r.note->empty())
        fmt::print("note: {}\n", *r.note);
    return {};
}

Result<void> DatastoreShell::cmdPermRevoke(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");
    RETURN_ERROR_IF(t_args.empty(), "usage: perm-revoke <PERMISSION-ID>");

    const std::optional<int64_t> parsed = parseInt<int64_t>(t_args[0]);
    RETURN_ERROR_IF(!parsed || *parsed <= 0, "permission ID must be a positive integer");
    const int64_t id = *parsed;

    Result<RevokePermissionResponse, std::string> res =
        client_->makeTypedRequest<RevokePermissionResponse>("DELETE", "/api/v1/admin/permissions?id=" + std::to_string(id));
    RETURN_IF(res.hasError(), res.error());

    fmt::print("revoked: {}\n", res.value().revoked);
    if (res.value().warning && !res.value().warning->empty())
        fmt::print("warning: {}\n", *res.value().warning);
    return {};
}

Result<void> DatastoreShell::cmdRoles(const std::vector<std::string>&) {
    RETURN_ERROR_IF(!client_, "not connected");
    return printResponse(client_->makeRequest("GET", "/api/v1/admin/roles"), "failed to fetch roles");
}

Result<void> DatastoreShell::cmdRoleAssign(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");
    return changeRole(*client_, t_args, "assign");
}

Result<void> DatastoreShell::cmdRoleRevoke(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");
    return changeRole(*client_, t_args, "revoke");
}

Result<void> DatastoreShell::cmdIndexAcl(const std::vector<std::string>&) {
    RETURN_ERROR_IF(!client_, "not connected");
    return printResponse(client_->makeRequest("GET", "/api/v1/admin/index-acl"), "failed to fetch index ACLs");
}

Result<void> DatastoreShell::cmdAdminAssign(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(!client_, "not connected");
    RETURN_ERROR_IF(t_args.size() < 2, "usage: admin-assign <USER-ID> <organisation|domain> [DOMAIN-ID]");
    const std::optional<int32_t> user_id = parseInt<int32_t>(t_args[0]);
    RETURN_ERROR_IF(!user_id, "user_id and domain_id must be integers");
    AdminAssignmentBody body;
    body.user_id = *user_id;
    body.scope = t_args[1];
    if (t_args.size() >= 3) {
        body.domain_id = parseInt<int32_t>(t_args[2]);
        RETURN_ERROR_IF(!body.domain_id, "user_id and domain_id must be integers");
    }
    sgrn::json::Value doc = client_->makeRequest("POST", "/api/v1/admin/admin-assignments", sgrn::json::writeOmitNull(body).value_or("{}"));
    return printResponse(doc, "admin-assign failed");
}

Result<void> DatastoreShell::cmdAuditVerify(const std::vector<std::string>&) {
    RETURN_ERROR_IF(!client_, "not connected");
    return printResponse(client_->makeRequest("GET", "/api/v1/admin/audit-logs/verify"), "audit-verify failed");
}

} // namespace sgrn::datastore::shell
