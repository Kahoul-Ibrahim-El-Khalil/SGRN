#include <sgrn/datastore/services/indexing-events.hpp>

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace sgrn::datastore::services::indexing
{

struct IndexingEventHub::State {
    std::mutex mutex;
    std::vector<drogon::ResponseStream*> streams;
};

IndexingEventHub& IndexingEventHub::instance() {
    static IndexingEventHub hub;
    if (!hub.state_)
        hub.state_ = std::make_unique<State>();
    return hub;
}

IndexingEventHub::~IndexingEventHub() = default;

void IndexingEventHub::subscribe(drogon::ResponseStream* tsp_stream) {
    std::lock_guard lock(state_->mutex);
    state_->streams.emplace_back(tsp_stream);
}

void IndexingEventHub::publishRefresh() {
    std::lock_guard lock(state_->mutex);
    constexpr std::string_view event = "event: indexing\ndata: {\"type\":\"refresh\"}\n\n";
    for (drogon::ResponseStream* stream : state_->streams) {
        if (stream != nullptr && !stream->send(std::string(event)))
            stream->close();
    }
}

} // namespace sgrn::datastore::services::indexing
