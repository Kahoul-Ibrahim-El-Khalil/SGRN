#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace sgrn::datastore::services
{

struct CachedDomainPermission {
    bool found{false};
    std::string allowed_subpath{"/"};
    bool can_read{false};
    bool can_write{false};
    bool can_delete{false};
};

class DomainPermissionCache {
public:
    static DomainPermissionCache& instance() {
        static DomainPermissionCache cache;
        return cache;
    }

    std::optional<CachedDomainPermission> get(int32_t t_user_id, const std::string& t_org, const std::string& t_domain) {
        const std::string key = makeKey(t_user_id, t_org, t_domain);
        std::shared_lock lock(mu_);
        auto it = entries_.find(key);
        if (it == entries_.end())
            return std::nullopt;
        if (std::chrono::steady_clock::now() > it->second.expires_at)
            return std::nullopt;
        return it->second.value;
    }

    void put(int32_t t_user_id, const std::string& t_org, const std::string& t_domain, CachedDomainPermission t_val) {
        const std::string key = makeKey(t_user_id, t_org, t_domain);
        std::unique_lock lock(mu_);
        entries_[key] = {std::move(t_val), std::chrono::steady_clock::now() + std::chrono::seconds(5)};
    }

    void invalidateUser(int32_t t_user_id) {
        const std::string prefix = std::to_string(t_user_id) + "|";
        std::unique_lock lock(mu_);
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->first.rfind(prefix, 0) == 0)
                it = entries_.erase(it);
            else
                ++it;
        }
    }

private:
    struct Entry {
        CachedDomainPermission value;
        std::chrono::steady_clock::time_point expires_at;
    };

    static std::string makeKey(int32_t t_user_id, const std::string& t_org, const std::string& t_domain) {
        return std::to_string(t_user_id) + "|" + t_org + "|" + t_domain;
    }

    std::shared_mutex mu_;
    std::unordered_map<std::string, Entry> entries_;
};

} // namespace sgrn::datastore::services
