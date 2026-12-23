#pragma once

#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sgrn::common
{

/**
 * @brief Normalized caller identity resolved from a Bearer token.
 *
 * Mirrors the datastore `GET /api/v1/auth/introspect` claims object without
 * carrying secrets or raw tokens.
 */
struct ResolvedIdentity {
    int32_t id{0};
    std::string email;
    std::string organisation;
    std::string domain;
    int32_t admin_level{0};
    bool is_platform_admin{false};
    std::string actor_type; // "user" | "service" | "" (anonymous)
    std::string expires_at;
    bool authenticated{false};
};

enum class IdentityStatus : uint8_t {
    Anonymous = 0, // No token provided, or local provider active
    Authenticated, // Token verified and resolved to an identity
    Invalid,       // Token rejected (401/403, malformed, or negative cache hit)
    Unavailable,   // Identity provider unreachable after cache TTL expiry (fail-closed)
};

struct IdentityLookup {
    IdentityStatus status{IdentityStatus::Anonymous};
    std::optional<ResolvedIdentity> identity;
};

/**
 * @brief Abstract identity provider boundary next to ISecurityPolicy.
 *
 * Implementations:
 *   - LocalIdentityProvider (default): no external dependency; returns Anonymous
 *     so existing IP/CIDR/protocol PolicyEngine rules continue unchanged.
 *   - DatastoreIdentityProvider: resolves Bearer tokens against the datastore's
 *     `GET /api/v1/auth/introspect` with TTL + negative caching.
 */
struct IIdentityProvider {
    virtual ~IIdentityProvider() = default;

    /// Resolve a Bearer token (empty when no Authorization header was sent).
    virtual IdentityLookup resolve(const std::string& t_token) = 0;

    /// Evict a token from positive cache (e.g. on user.signout webhook).
    virtual void evict(const std::string& t_token) = 0;

    /// Human-readable provider mode ("local" | "datastore").
    virtual std::string providerName() const = 0;
};

/**
 * @brief Default standalone identity provider ("local").
 *
 * Preserves existing gateway behavior with no datastore required.
 */
class LocalIdentityProvider final : public IIdentityProvider {
public:
    IdentityLookup resolve(const std::string& /*t_token*/) override {
        return {IdentityStatus::Anonymous, std::nullopt};
    }

    void evict(const std::string& /*t_token*/) override {
    }

    std::string providerName() const override {
        return "local";
    }
};

/// Case-insensitive `Authorization: Bearer <token>` parser shared by HTTP and WebSocket.
inline std::optional<std::string> extractBearerToken(std::string_view t_auth_header) {
    constexpr std::string_view kPrefix = "bearer ";
    if (t_auth_header.size() <= kPrefix.size()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < kPrefix.size(); ++i) {
        if (static_cast<char>(std::tolower(static_cast<unsigned char>(t_auth_header[i]))) != kPrefix[i]) {
            return std::nullopt;
        }
    }
    std::string_view tok = t_auth_header.substr(kPrefix.size());
    while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t')) {
        tok.remove_prefix(1);
    }
    while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t')) {
        tok.remove_suffix(1);
    }
    if (tok.empty()) {
        return std::nullopt;
    }
    return std::string(tok);
}

/// Format resolved caller identity for write-path audit logs (never includes tokens).
inline std::string formatIdentityForLog(const IdentityLookup* tp_lookup, std::string_view t_client_ip) {
    if (tp_lookup && tp_lookup->status == IdentityStatus::Authenticated && tp_lookup->identity.has_value()) {
        const auto& id = *tp_lookup->identity;
        return "actor=" + (id.actor_type.empty() ? std::string("user") : id.actor_type) + ":" + std::to_string(id.id) + "(" + id.email +
               ",org=" + id.organisation + ",admin=" + std::to_string(id.admin_level) + ") ip=" + std::string(t_client_ip);
    }
    return "actor=local ip=" + std::string(t_client_ip);
}

} // namespace sgrn::common
