#pragma once

#include <cstdint>
#include <string>

namespace sgrn::gateway::config
{

/**
 * @brief Gateway northbound identity configuration.
 *
 * Defaults to `provider = "local"` so the gateway stays completely standalone
 * without a datastore dependency (Independence Invariant).
 */
struct IdentityConfig {
    /// "local" (default, IP/CIDR/protocol PolicyEngine rules only) or "datastore".
    std::string provider{"local"};

    /// Base URL of the datastore (falls back to `datastore.url` when empty).
    std::string datastore_url;

    /// Positive introspection cache lifetime in seconds.
    uint32_t cache_ttl_s{30};

    /// Negative cache lifetime in seconds for rejected/revoked tokens.
    uint32_t negative_cache_ttl_s{5};

    /// Behavior once cached TTL expires and the datastore is unreachable:
    /// "deny" (default, fail-closed) or "fallback_local".
    std::string unreachable_policy{"deny"};

    /// HTTP timeout for `GET /api/v1/auth/introspect` in seconds.
    double timeout_s{5.0};

    /// TLS verification for HTTPS datastore endpoints.
    bool verify_tls{true};
    std::string ca_cert_path;

    /// Optional HMAC-SHA256 secret for verifying datastore revocation webhooks
    /// delivered to `POST /api/identity/webhook`.
    std::string webhook_secret;

    /// Periodic revalidation interval (seconds) for long-lived WebSocket sessions.
    uint32_t ws_revalidate_interval_s{30};
};

} // namespace sgrn::gateway::config
