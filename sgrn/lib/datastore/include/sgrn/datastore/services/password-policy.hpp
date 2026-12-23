#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sgrn::datastore::auth
{

// Returns a user-facing validation error, or nullopt when the password meets
// the datastore policy.  Callers must not log the supplied password.
std::optional<std::string> validatePassword(std::string_view t_password, std::string_view t_email = {});

} // namespace sgrn::datastore::auth
