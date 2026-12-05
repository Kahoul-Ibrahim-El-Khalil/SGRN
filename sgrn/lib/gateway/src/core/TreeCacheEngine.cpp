#include <sgrn/gateway/core/TreeCacheEngine.hpp>

namespace sgrn::gateway::core
{

std::shared_ptr<const std::string> TreeCacheEngine::get(const twin::TreePath& t_path, twin::PlcState& t_state) {
    auto path_str = t_path.toDotted();
    auto it = t_state.nodes().find(path_str);
    if (it == t_state.nodes().end() || !it->second) {
        return std::make_shared<const std::string>("null");
    }

    uint64_t current_version = it->second->state_ ? it->second->state_->version_.load(std::memory_order_acquire) : 0;

    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        auto cache_it = cache_.find(t_path);
        if (cache_it != cache_.end()) {
            if (cache_it->second.version_built_at == current_version) {
                return cache_it->second.json;
            }
        }
    }

    // Cache miss or stale
    std::string new_json;
    const auto& node = *it->second;

    // Use getJsonString for struct nodes and array fields (count_ > 1, not scalar strings)
    bool is_s7_string = (node.type_ == s7codec::Type::String || node.type_ == s7codec::Type::WString ||
                         node.type_ == s7codec::Type::XString || node.type_ == s7codec::Type::XWString);
    bool is_array = (node.count_ > 1 && !is_s7_string);

    if (node.children_.empty() && !is_array) {
        // Scalar leaf — we already have the node, so skip the second lookup
        // that getScalarString(path) would perform.
        new_json = t_state.getScalarString(node);
    } else {
        // Struct or array field - use getJsonString for proper serialization
        new_json = t_state.getJsonString(path_str);
    }

    auto new_shared_json = std::make_shared<const std::string>(std::move(new_json));

    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        cache_[t_path] = CacheEntry{current_version, new_shared_json};
        evictIfOverCapacity();
    }

    return new_shared_json;
}

void TreeCacheEngine::evictIfOverCapacity() {
    while (cache_.size() > max_cache_entries_) {
        auto it = cache_.begin();
        while (it != cache_.end() && pinned_.count(it->first) > 0) {
            ++it;
        }
        if (it != cache_.end()) {
            cache_.erase(it);
        } else {
            break;
        }
    }
}

void TreeCacheEngine::setMaxCacheEntries(size_t t_max) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    max_cache_entries_ = t_max;
    evictIfOverCapacity();
}

void TreeCacheEngine::pin(const twin::TreePath& t_path) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    pinned_.insert(t_path);
}

void TreeCacheEngine::unpin(const twin::TreePath& t_path) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    pinned_.erase(t_path);
}

void TreeCacheEngine::clear() {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    cache_.clear();
}

std::shared_ptr<const std::string> TreeCacheEngine::getRoot(twin::PlcState& t_state) {
    // Snapshot current per-DB versions with lock-free atomic loads. Versions
    // only ever increase, so a snapshot torn by a racing write can at worst
    // trigger one redundant rebuild — never a stale hit.
    std::vector<std::pair<std::string, uint64_t>> current;
    current.reserve(t_state.segments().size());
    for (const auto& [name, seg] : t_state.segments()) {
        (void)seg;
        const twin::PlcNode* node = t_state.find(name);
        const uint64_t v = (node && node->state_) ? node->state_->version_.load(std::memory_order_acquire) : 0;
        current.emplace_back(name, v);
    }
    {
        std::lock_guard<std::mutex> lock(root_mutex_);
        if (root_cache_.json && root_cache_.db_versions == current)
            return root_cache_.json;
    }

    auto fresh = std::make_shared<const std::string>(t_state.getFullSnapshot());
    {
        std::lock_guard<std::mutex> lock(root_mutex_);
        root_cache_.db_versions = std::move(current);
        root_cache_.json = fresh;
    }
    return fresh;
}

} // namespace sgrn::gateway::core
