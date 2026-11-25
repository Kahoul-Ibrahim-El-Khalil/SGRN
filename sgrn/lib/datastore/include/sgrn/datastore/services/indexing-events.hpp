#pragma once

#include <drogon/HttpResponse.h>

#include <memory>

namespace sgrn::datastore::services::indexing
{

/// Process-local, non-sensitive refresh hints for browser queue subscribers.
class IndexingEventHub {
public:
    static IndexingEventHub& instance();
    ~IndexingEventHub();
    void subscribe(drogon::ResponseStream* tsp_stream);
    void publishRefresh();

private:
    IndexingEventHub() = default;
    IndexingEventHub(const IndexingEventHub&) = delete;
    IndexingEventHub& operator=(const IndexingEventHub&) = delete;
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace sgrn::datastore::services::indexing
