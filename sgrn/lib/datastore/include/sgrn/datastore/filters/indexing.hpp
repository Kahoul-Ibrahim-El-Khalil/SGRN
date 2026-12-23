#pragma once

#include <drogon/HttpFilter.h>
#include <drogon/utils/coroutine.h>
#include <sgrn/datastore/filters/types.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sgrn::datastore::filters
{

struct DomainPermissionGrant {
    std::string domain;
    std::string allowed_subpath{"/"};
    bool can_read{false};
    bool can_write{false};
    bool can_delete{false};
    bool can_index{false};
    bool can_search{false};
};

struct HydratedAccessContext {
    int32_t user_id{0};
    std::optional<int32_t> automated_service_id;
    std::string organisation;
    std::string domain;
    AdminLevel admin_level{AdminLevel::NONE};
    bool is_platform_admin{false};
    bool can_read_personal{true};
    bool can_write_personal{true};
    bool can_delete_personal{true};

    bool has_index_acl_deny{false};
    std::vector<int32_t> admin_domain_ids;
    std::vector<DomainPermissionGrant> domain_permissions;

    [[nodiscard]] bool hasAnyIndexCapability() const noexcept;
    [[nodiscard]] bool hasAnySearchCapability() const noexcept;

    [[nodiscard]] bool canAccessFile(const std::string& t_org, const std::string& t_domain, std::optional<int32_t> t_domain_id,
        const std::string& t_full_path, std::optional<int32_t> t_owner_user_id, std::optional<int32_t> t_owner_service_id,
        bool t_for_indexing, bool t_for_delete = false) const noexcept;
};

/// In-process TTL cache for user domain permissions and domain-admin
/// assignments. Hydrates the request session once without hitting Postgres
/// per request, and is invalidated on permission/role changes.
class DocumentAccessCache {
public:
    static DocumentAccessCache& instance();

    struct CachedGrants {
        std::vector<int32_t> admin_domain_ids;
        std::vector<DomainPermissionGrant> domain_permissions;
    };

    drogon::Task<CachedGrants> resolveUserGrants(int32_t t_user_id, const std::string& t_org);

    void invalidateUser(int32_t t_user_id);
    void invalidateAll();

    void setTtl(std::chrono::seconds t_ttl) {
        std::unique_lock lock(m_mutex);
        m_ttl = t_ttl;
    }

private:
    DocumentAccessCache() = default;

    struct CacheKey {
        int32_t user_id{0};
        std::string org;

        bool operator==(const CacheKey& other) const {
            return user_id == other.user_id && org == other.org;
        }
    };

    struct CacheKeyHash {
        std::size_t operator()(const CacheKey& k) const {
            return std::hash<int32_t>{}(k.user_id) ^ (std::hash<std::string>{}(k.org) << 1);
        }
    };

    struct CacheEntry {
        CachedGrants grants;
        std::chrono::steady_clock::time_point expiry;
    };

    std::unordered_map<CacheKey, CacheEntry, CacheKeyHash> m_cache;
    mutable std::shared_mutex m_mutex;
    std::chrono::seconds m_ttl{30};
};

/// Hydrates `HydratedAccessContext` onto `tsp_req->attributes()` ("hydrated_access")
/// and enforces pre-flight indexing capability without per-request SQL queries.
class IndexingAuthFilter : public drogon::HttpFilter<IndexingAuthFilter, false> {
public:
    IndexingAuthFilter() = default;

    void doFilter(const drogon::HttpRequestPtr& tsp_req, drogon::FilterCallback&& tsp_filter_callback,
        drogon::FilterChainCallback&& t_filter_chain_callback) override;
};

/// Hydrates `HydratedAccessContext` onto `tsp_req->attributes()` ("hydrated_access")
/// and enforces pre-flight search capability without per-request SQL queries.
class SearchAuthFilter : public drogon::HttpFilter<SearchAuthFilter, false> {
public:
    SearchAuthFilter() = default;

    void doFilter(const drogon::HttpRequestPtr& tsp_req, drogon::FilterCallback&& tsp_filter_callback,
        drogon::FilterChainCallback&& t_filter_chain_callback) override;
};

} // namespace sgrn::datastore::filters
