#pragma once

#include <sgrn/common/IdentityPort.hpp>
#include <sgrn/gateway/config/identity.hpp>

#include <chrono>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace httplib
{
class Client;
}

namespace sgrn::gateway::security
{

/**
 * @brief Identity provider backed by datastore `GET /api/v1/auth/introspect`.
 *
 * Features:
 *   - Positive TTL cache (bounded by `cache_ttl_s` and token `expires_at`)
 *   - Short negative cache (`negative_cache_ttl_s`) for rejected/evicted tokens
 *   - Immediate `evict(token)` for `user.signout` / `service.signout` webhooks
 *   - Fail-safe behavior when datastore is unreachable after cache TTL expiry:
 *     `deny` (default, returns IdentityStatus::Unavailable) or
 *     `fallback_local` (returns IdentityStatus::Anonymous).
 */
class DatastoreIdentityProvider final : public sgrn::common::IIdentityProvider {
public:
    explicit DatastoreIdentityProvider(config::IdentityConfig t_cfg);
    ~DatastoreIdentityProvider() override;

    sgrn::common::IdentityLookup resolve(const std::string& t_token) override;
    void evict(const std::string& t_token) override;
    std::string providerName() const override {
        return "datastore";
    }

    /// Remove expired entries (exposed for tests / maintenance).
    void pruneExpired();

private:
    struct PositiveEntry {
        sgrn::common::ResolvedIdentity identity;
        std::chrono::steady_clock::time_point expires_at;
    };

    static std::string normalizeBaseUrl(std::string t_url);
    static std::string hashToken(const std::string& t_token);
    static std::optional<std::chrono::steady_clock::time_point> parseIsoExpiryToSteady(const std::string& t_iso);

    config::IdentityConfig cfg_;
    std::string base_url_;
    bool fallback_local_{false};

    mutable std::shared_mutex cache_mu_;
    std::unordered_map<std::string, PositiveEntry> positive_cache_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> negative_cache_;

    std::mutex http_mu_;
    std::unique_ptr<httplib::Client> http_client_;
};

} // namespace sgrn::gateway::security
