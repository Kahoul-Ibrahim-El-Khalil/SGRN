#pragma once

// Deprecated compatibility header. The generic ordered broker now lives in
// <sgrn/utils/event-bus.hpp> (sgrn::utils::EventBus<T>); this alias keeps
// older includes compiling.
#include <sgrn/utils/event-bus.hpp>

namespace sgrn::utils
{

template <typename T>
using EventBroker = EventBus<T>;

} // namespace sgrn::utils
