#include <sgrn/gateway/security/DatastoreIdentityProvider.hpp>

#include <sgrn/datastore/wire/auth.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/utils/glaze.hpp>
#include <sgrn/utils/hashing.hpp>
#include <sgrn/utils/strings.hpp>

#include <httplib.h>

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace sgrn::gateway::security
{

namespace
{
std::time_t timegmUtc(std::tm* tp_tm) noexcept {
#ifdef _WIN32
    return _mkgmtime(tp_tm);
#else
    return ::timegm(tp_tm);
#endif
}
} // namespace

DatastoreIdentityProvider::DatastoreIdentityProvider(config::IdentityConfig t_cfg)
    : cfg_(std::move(t_cfg))
    , base_url_(normalizeBaseUrl(cfg_.datastore_url))
    , fallback_local_(sgrn::utils::strings::toLower(cfg_.unreachable_policy) == "fallback_local") {
    if (!base_url_.empty()) {
        http_client_ = std::make_unique<httplib::Client>(base_url_);
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
        http_client_->enable_server_certificate_verification(cfg_.verify_tls);
        if (!cfg_.ca_cert_path.empty()) {
            http_client_->set_ca_cert_path(cfg_.ca_cert_path);
        }
#endif
        const auto timeout_ms = std::max<long>(100, static_cast<long>(cfg_.timeout_s * 1000.0));
        http_client_->set_connection_timeout(std::chrono::milliseconds(timeout_ms));
        http_client_->set_read_timeout(std::chrono::milliseconds(timeout_ms));
        http_client_->set_write_timeout(std::chrono::milliseconds(timeout_ms));
        http_client_->set_keep_alive(true);
    }
}

DatastoreIdentityProvider::~DatastoreIdentityProvider() = default;

std::string DatastoreIdentityProvider::normalizeBaseUrl(std::string t_url) {
    while (!t_url.empty() && t_url.back() == '/') {
        t_url.pop_back();
    }
    static constexpr std::string_view kUiSuffix = "/datastore";
    if (t_url.size() > kUiSuffix.size() && t_url.compare(t_url.size() - kUiSuffix.size(), kUiSuffix.size(), kUiSuffix) == 0) {
        t_url.erase(t_url.size() - kUiSuffix.size());
    }
    return t_url;
}

std::string DatastoreIdentityProvider::hashToken(const std::string& t_token) {
    auto res = sgrn::utils::computeSha256Data(t_token, sgrn::utils::HashEncoding::hex);
    return res.hasValue() ? res.value() : t_token;
}

std::optional<std::chrono::steady_clock::time_point> DatastoreIdentityProvider::parseIsoExpiryToSteady(const std::string& t_iso) {
    if (t_iso.size() < 19) {
        return std::nullopt;
    }
    std::tm tm{};
    if (std::sscanf(t_iso.c_str(), "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) < 6) {
        return std::nullopt;
    }
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    tm.tm_isdst = 0;
    const std::time_t exp_t = timegmUtc(&tm);
    if (exp_t <= 0) {
        return std::nullopt;
    }
    const auto sys_exp = std::chrono::system_clock::from_time_t(exp_t);
    const auto delta = sys_exp - std::chrono::system_clock::now();
    return std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(delta);
}

sgrn::common::IdentityLookup DatastoreIdentityProvider::resolve(const std::string& t_token) {
    if (t_token.empty()) {
        return {sgrn::common::IdentityStatus::Anonymous, std::nullopt};
    }

    const std::string key = hashToken(t_token);
    const auto now = std::chrono::steady_clock::now();

    // 1. Fast path: positive and negative caches
    {
        std::shared_lock lock(cache_mu_);
        if (const auto pos = positive_cache_.find(key); pos != positive_cache_.end()) {
            if (pos->second.expires_at > now) {
                return {sgrn::common::IdentityStatus::Authenticated, pos->second.identity};
            }
        }
        if (const auto neg = negative_cache_.find(key); neg != negative_cache_.end()) {
            if (neg->second > now) {
                return {sgrn::common::IdentityStatus::Invalid, std::nullopt};
            }
        }
    }

    // 2. Cache miss / TTL expired: query datastore /api/v1/auth/introspect
    auto unreachableOutcome = [this]() -> sgrn::common::IdentityLookup {
        if (fallback_local_) {
            return {sgrn::common::IdentityStatus::Anonymous, std::nullopt};
        }
        return {sgrn::common::IdentityStatus::Unavailable, std::nullopt};
    };

    if (!http_client_) {
        SGRN_WARN_LOG("DatastoreIdentityProvider: datastore_url is not configured");
        return unreachableOutcome();
    }

    httplib::Headers headers;
    headers.emplace("Authorization", "Bearer " + t_token);
    headers.emplace("Accept", "application/json");

    httplib::Result res;
    {
        std::lock_guard<std::mutex> http_lock(http_mu_);
        res = http_client_->Get("/api/v1/auth/introspect", headers);
    }

    if (!res) {
        SGRN_WARN_LOG("DatastoreIdentityProvider: introspect request failed (unreachable)");
        return unreachableOutcome();
    }

    if (res->status == 401 || res->status == 403) {
        const auto neg_until = std::chrono::steady_clock::now() + std::chrono::seconds(std::max<uint32_t>(1, cfg_.negative_cache_ttl_s));
        std::unique_lock lock(cache_mu_);
        positive_cache_.erase(key);
        negative_cache_[key] = neg_until;
        return {sgrn::common::IdentityStatus::Invalid, std::nullopt};
    }

    if (res->status != 200) {
        SGRN_WARN_LOG("DatastoreIdentityProvider: introspect returned HTTP {}", res->status);
        return unreachableOutcome();
    }

    auto parsed = sgrn::json::read<sgrn::datastore::auth::IntrospectResponse>(res->body);
    if (parsed.hasError()) {
        SGRN_WARN_LOG("DatastoreIdentityProvider: invalid introspect JSON: {}", parsed.error().message);
        return unreachableOutcome();
    }

    const auto& claims = parsed.value();
    sgrn::common::ResolvedIdentity ident;
    ident.id = claims.id;
    ident.email = claims.email;
    ident.organisation = claims.organisation;
    ident.domain = claims.domain;
    ident.admin_level = claims.admin_level;
    ident.is_platform_admin = claims.is_platform_admin;
    ident.actor_type = claims.actor_type;
    ident.expires_at = claims.expires_at;
    ident.authenticated = true;

    const auto steady_now = std::chrono::steady_clock::now();
    auto ttl_until = steady_now + std::chrono::seconds(std::max<uint32_t>(1, cfg_.cache_ttl_s));
    if (auto token_exp = parseIsoExpiryToSteady(claims.expires_at); token_exp.has_value()) {
        if (*token_exp <= steady_now) {
            const auto neg_until = steady_now + std::chrono::seconds(std::max<uint32_t>(1, cfg_.negative_cache_ttl_s));
            std::unique_lock lock(cache_mu_);
            positive_cache_.erase(key);
            negative_cache_[key] = neg_until;
            return {sgrn::common::IdentityStatus::Invalid, std::nullopt};
        }
        ttl_until = std::min(ttl_until, *token_exp);
    }

    {
        std::unique_lock lock(cache_mu_);
        if (positive_cache_.size() > 2048 || negative_cache_.size() > 2048) {
            for (auto it = positive_cache_.begin(); it != positive_cache_.end();) {
                it = (it->second.expires_at <= steady_now) ? positive_cache_.erase(it) : std::next(it);
            }
            for (auto it = negative_cache_.begin(); it != negative_cache_.end();) {
                it = (it->second <= steady_now) ? negative_cache_.erase(it) : std::next(it);
            }
        }
        negative_cache_.erase(key);
        positive_cache_[key] = PositiveEntry{ident, ttl_until};
    }

    return {sgrn::common::IdentityStatus::Authenticated, std::move(ident)};
}

void DatastoreIdentityProvider::evict(const std::string& t_token) {
    if (t_token.empty()) {
        return;
    }
    const std::string key = hashToken(t_token);
    const auto neg_until = std::chrono::steady_clock::now() + std::chrono::seconds(std::max<uint32_t>(1, cfg_.negative_cache_ttl_s));
    std::unique_lock lock(cache_mu_);
    positive_cache_.erase(key);
    negative_cache_[key] = neg_until;
}

void DatastoreIdentityProvider::pruneExpired() {
    const auto now = std::chrono::steady_clock::now();
    std::unique_lock lock(cache_mu_);
    for (auto it = positive_cache_.begin(); it != positive_cache_.end();) {
        it = (it->second.expires_at <= now) ? positive_cache_.erase(it) : std::next(it);
    }
    for (auto it = negative_cache_.begin(); it != negative_cache_.end();) {
        it = (it->second <= now) ? negative_cache_.erase(it) : std::next(it);
    }
}

} // namespace sgrn::gateway::security
