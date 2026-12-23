#include <sgrn/datastore/filters/indexing.hpp>

#include <drogon/HttpAppFramework.h>
#include <drogon/HttpTypes.h>
#include <drogon/utils/coroutine.h>
#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/wire/auth.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/drogon_compat.hpp>

#include <algorithm>
#include <string>

namespace sgrn::datastore::filters
{

namespace detail
{

struct DomainAdminRow {
    int32_t domain_id{0};
};

struct DomainPermRow {
    std::string domain;
    std::string allowed_subpath;
    bool can_read{false};
    bool can_write{false};
    bool can_delete{false};
    bool can_index{false};
    bool can_search{false};
};

static constexpr char kDomainAdminIdsQuery[] = "SELECT domain_id FROM core.admin_assignments "
                                               "WHERE user_id = $1 AND organisation = $2 AND scope = 'domain' AND domain_id IS NOT NULL";

static constexpr char kDomainPermsQuery[] = "SELECT domain, allowed_subpath, can_read, can_write, can_delete, can_index, can_search "
                                            "FROM core.user_domain_permissions "
                                            "WHERE user_id = $1 AND organisation = $2";

static constexpr char kIndexAclDenyUserQuery[] =
    "SELECT 1 FROM core.index_acl "
    "WHERE subject_type = 'user' AND subject_id = $1::bigint AND organisation = $2 AND target_type = 'file' AND effect = 'deny'";

static constexpr char kIndexAclDenyServiceQuery[] =
    "SELECT 1 FROM core.index_acl "
    "WHERE subject_type = 'service' AND subject_id = $1::bigint AND organisation = $2 AND target_type = 'file' AND effect = 'deny'";

bool pathMatchesSubpath(std::string_view t_full_path, std::string_view t_allowed_subpath) noexcept {
    if (t_allowed_subpath.empty() || t_allowed_subpath == "/") {
        return true;
    }
    while (t_allowed_subpath.size() > 1 && t_allowed_subpath.back() == '/') {
        t_allowed_subpath.remove_suffix(1);
    }
    if (t_full_path == t_allowed_subpath) {
        return true;
    }
    if (t_full_path.size() > t_allowed_subpath.size() && t_full_path.compare(0, t_allowed_subpath.size(), t_allowed_subpath) == 0 &&
        t_full_path[t_allowed_subpath.size()] == '/') {
        return true;
    }
    return false;
}

drogon::Task<std::optional<HydratedAccessContext>> hydrateFromRequest(const drogon::HttpRequestPtr& tsp_req) {
    if (!tsp_req->attributes()->find("session_claims")) {
        co_return std::nullopt;
    }

    const ::sgrn::datastore::auth::SessionClaims& claims =
        tsp_req->attributes()->get<::sgrn::datastore::auth::SessionClaims>("session_claims");
    AdminLevel level = AdminLevel::NONE;
    if (tsp_req->attributes()->find("admin_level")) {
        level = tsp_req->attributes()->get<AdminLevel>("admin_level");
    } else if (claims.user.is_platform_admin) {
        level = AdminLevel::PLATFORM;
    } else {
        level = static_cast<AdminLevel>(claims.user.admin_level);
    }

    HydratedAccessContext ctx;
    ctx.user_id = claims.user.id;
    ctx.automated_service_id = claims.user.automated_service_id;
    ctx.organisation = claims.user.organisation;
    ctx.domain = claims.user.domain;
    ctx.admin_level = level;

    // Check index_acl for deny grants - if there's a deny for this user on files, deny access
    if (ctx.user_id > 0) {
        const drogon::orm::DbClientPtr db = sgrn::drogon_compat::db_client_if_present("default");
        if (db) {
            try {
                // Check for user deny grants on files
                drogon::orm::Result user_deny_res =
                    co_await db->execSqlCoro(detail::kIndexAclDenyUserQuery, static_cast<int64_t>(ctx.user_id), ctx.organisation);
                if (!user_deny_res.empty()) {
                    // User has a deny grant in index_acl - set a flag to block access
                    ctx.has_index_acl_deny = true;
                }
                // Check for service deny grants on files
                if (ctx.automated_service_id.has_value() && *ctx.automated_service_id > 0) {
                    drogon::orm::Result service_deny_res = co_await db->execSqlCoro(
                        detail::kIndexAclDenyServiceQuery, static_cast<int64_t>(*ctx.automated_service_id), ctx.organisation);
                    if (!service_deny_res.empty()) {
                        ctx.has_index_acl_deny = true;
                    }
                }
            } catch (const std::exception& e) {
                SGRN_ERROR_LOG("IndexingAuthFilter: failed to resolve index ACL: {}", e.what());
                co_return std::nullopt;
            }
        }
    }

    if (ctx.user_id > 0 && static_cast<uint8_t>(ctx.admin_level) < static_cast<uint8_t>(AdminLevel::ORG)) {
        DocumentAccessCache::CachedGrants grants =
            co_await DocumentAccessCache::instance().resolveUserGrants(ctx.user_id, ctx.organisation);
        ctx.admin_domain_ids = std::move(grants.admin_domain_ids);
        ctx.domain_permissions = std::move(grants.domain_permissions);
    }

    co_return ctx;
}

} // namespace detail

bool HydratedAccessContext::hasAnyIndexCapability() const noexcept {
    if (has_index_acl_deny) {
        return false;
    }
    if (static_cast<uint8_t>(admin_level) >= static_cast<uint8_t>(AdminLevel::ORG) || is_platform_admin) {
        return true;
    }
    if (automated_service_id.has_value() && *automated_service_id > 0) {
        return true;
    }
    if (can_read_personal && can_write_personal) {
        return true;
    }
    if (!admin_domain_ids.empty()) {
        return true;
    }
    return std::any_of(
        domain_permissions.begin(), domain_permissions.end(), [](const DomainPermissionGrant& g) { return g.can_read && g.can_index; });
}

bool HydratedAccessContext::hasAnySearchCapability() const noexcept {
    if (has_index_acl_deny) {
        return false;
    }
    if (static_cast<uint8_t>(admin_level) >= static_cast<uint8_t>(AdminLevel::ORG) || is_platform_admin) {
        return true;
    }
    if (automated_service_id.has_value() && *automated_service_id > 0) {
        return true;
    }
    if (can_read_personal) {
        return true;
    }
    if (!admin_domain_ids.empty()) {
        return true;
    }
    return std::any_of(
        domain_permissions.begin(), domain_permissions.end(), [](const DomainPermissionGrant& g) { return g.can_read && g.can_search; });
}

bool HydratedAccessContext::canAccessFile(const std::string& t_org, const std::string& t_domain, std::optional<int32_t> t_domain_id,
    const std::string& t_full_path, std::optional<int32_t> t_owner_user_id, std::optional<int32_t> t_owner_service_id, bool t_for_indexing,
    bool t_for_delete) const noexcept {
    if (has_index_acl_deny) {
        return false;
    }
    if (is_platform_admin || admin_level == AdminLevel::PLATFORM) {
        return true;
    }
    if (t_org != organisation) {
        return false;
    }
    if (admin_level == AdminLevel::ORG) {
        return true;
    }
    if (admin_level == AdminLevel::DOMAIN && t_domain_id.has_value()) {
        if (std::find(admin_domain_ids.begin(), admin_domain_ids.end(), *t_domain_id) != admin_domain_ids.end()) {
            return true;
        }
    }
    if (t_owner_user_id.has_value() && *t_owner_user_id == user_id && !t_domain_id.has_value()) {
        if (t_for_delete) {
            return can_write_personal || can_delete_personal;
        }
        return t_for_indexing ? (can_read_personal && can_write_personal) : can_read_personal;
    }
    if (automated_service_id.has_value() && *automated_service_id > 0 && t_owner_service_id.has_value() &&
        *t_owner_service_id == *automated_service_id) {
        return true;
    }
    for (const DomainPermissionGrant& grant : domain_permissions) {
        if (grant.domain != t_domain) {
            continue;
        }
        bool allowed = false;
        if (t_for_delete) {
            allowed = grant.can_read && (grant.can_write || grant.can_delete || grant.can_index);
        } else if (t_for_indexing) {
            allowed = grant.can_read && grant.can_index;
        } else {
            allowed = grant.can_read && grant.can_search;
        }
        if (allowed && detail::pathMatchesSubpath(t_full_path, grant.allowed_subpath)) {
            return true;
        }
    }
    return false;
}

DocumentAccessCache& DocumentAccessCache::instance() {
    static DocumentAccessCache cache;
    return cache;
}

drogon::Task<DocumentAccessCache::CachedGrants> DocumentAccessCache::resolveUserGrants(int32_t t_user_id, const std::string& t_org) {
    const CacheKey key{t_user_id, t_org};

    {
        std::shared_lock lock(m_mutex);
        const std::unordered_map<CacheKey, CacheEntry, CacheKeyHash>::const_iterator it = m_cache.find(key);
        if (it != m_cache.end() && std::chrono::steady_clock::now() < it->second.expiry) {
            co_return it->second.grants;
        }
    }

    CachedGrants grants;
    bool db_ok = false;

    try {
        const drogon::orm::DbClientPtr db = sgrn::drogon_compat::db_client_if_present("default");
        if (db) {
            const drogon::orm::Result dom_rows = co_await db->execSqlCoro(detail::kDomainAdminIdsQuery, t_user_id, t_org);
            for (const detail::DomainAdminRow& r : sgrn::orm::fromResult<detail::DomainAdminRow, detail::kDomainAdminIdsQuery>(dom_rows)) {
                grants.admin_domain_ids.push_back(r.domain_id);
            }

            const drogon::orm::Result perm_rows = co_await db->execSqlCoro(detail::kDomainPermsQuery, t_user_id, t_org);
            for (const detail::DomainPermRow& p : sgrn::orm::fromResult<detail::DomainPermRow, detail::kDomainPermsQuery>(perm_rows)) {
                grants.domain_permissions.push_back(DomainPermissionGrant{
                    .domain = p.domain,
                    .allowed_subpath = p.allowed_subpath,
                    .can_read = p.can_read,
                    .can_write = p.can_write,
                    .can_delete = p.can_delete,
                    .can_index = p.can_index,
                    .can_search = p.can_search,
                });
            }
            db_ok = true;
        }
    } catch (const std::exception& e) {
        SGRN_WARN_LOG("DocumentAccessCache: Failed to resolve user grants: {}", e.what());
    }

    if (db_ok) {
        std::unique_lock lock(m_mutex);
        m_cache[key] = CacheEntry{grants, std::chrono::steady_clock::now() + m_ttl};
    }

    co_return grants;
}

void DocumentAccessCache::invalidateUser(int32_t t_user_id) {
    std::unique_lock lock(m_mutex);
    for (std::unordered_map<CacheKey, CacheEntry, CacheKeyHash>::iterator it = m_cache.begin(); it != m_cache.end();) {
        if (it->first.user_id == t_user_id) {
            it = m_cache.erase(it);
        } else {
            ++it;
        }
    }
}

void DocumentAccessCache::invalidateAll() {
    std::unique_lock lock(m_mutex);
    m_cache.clear();
}

void IndexingAuthFilter::doFilter(const drogon::HttpRequestPtr& tsp_req, drogon::FilterCallback&& tsp_filter_callback,
    drogon::FilterChainCallback&& t_filter_chain_callback) {
    drogon::async_run(
        [tsp_req, tsp_cb = std::move(tsp_filter_callback), t_chain = std::move(t_filter_chain_callback)]() mutable -> drogon::Task<void> {
            std::optional<HydratedAccessContext> ctx_opt = co_await detail::hydrateFromRequest(tsp_req);
            if (!ctx_opt) {
                tsp_cb(createTypedResponse(BackendErrorResponse{"Unauthorized: Session missing", drogon::k401Unauthorized}));
                co_return;
            }
            if (!ctx_opt->hasAnyIndexCapability()) {
                tsp_cb(createTypedResponse(BackendErrorResponse{"Forbidden: Missing indexing permissions", drogon::k403Forbidden}));
                co_return;
            }
            tsp_req->attributes()->insert("hydrated_access", std::move(*ctx_opt));
            t_chain();
        });
}

void SearchAuthFilter::doFilter(const drogon::HttpRequestPtr& tsp_req, drogon::FilterCallback&& tsp_filter_callback,
    drogon::FilterChainCallback&& t_filter_chain_callback) {
    drogon::async_run(
        [tsp_req, tsp_cb = std::move(tsp_filter_callback), t_chain = std::move(t_filter_chain_callback)]() mutable -> drogon::Task<void> {
            std::optional<HydratedAccessContext> ctx_opt = co_await detail::hydrateFromRequest(tsp_req);
            if (!ctx_opt) {
                tsp_cb(createTypedResponse(BackendErrorResponse{"Unauthorized: Session missing", drogon::k401Unauthorized}));
                co_return;
            }
            if (!ctx_opt->hasAnySearchCapability()) {
                tsp_cb(createTypedResponse(BackendErrorResponse{"Forbidden: Missing search permissions", drogon::k403Forbidden}));
                co_return;
            }
            tsp_req->attributes()->insert("hydrated_access", std::move(*ctx_opt));
            t_chain();
        });
}

} // namespace sgrn::datastore::filters
