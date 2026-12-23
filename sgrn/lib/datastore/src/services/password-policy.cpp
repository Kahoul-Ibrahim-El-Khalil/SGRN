#include <sgrn/datastore/services/password-policy.hpp>

#include <algorithm>
#include <cctype>

namespace sgrn::datastore::auth
{

std::optional<std::string> validatePassword(std::string_view t_password, std::string_view t_email) {
    if (t_password.size() < 12)
        return "Password must be at least 12 characters long";
    if (t_password.size() > 1024)
        return "Password must be at most 1024 characters long";

    std::string lowered;
    lowered.reserve(t_password.size());
    for (const unsigned char c : t_password)
        lowered.push_back(static_cast<char>(std::tolower(c)));
    if (lowered == "adminroot" || lowered == "password" || lowered == "changeme")
        return "Password is not allowed by the password policy";

    if (!t_email.empty()) {
        std::string email;
        email.reserve(t_email.size());
        for (const unsigned char c : t_email)
            email.push_back(static_cast<char>(std::tolower(c)));
        if (lowered == email)
            return "Password must differ from the user's email";
    }
    return std::nullopt;
}

} // namespace sgrn::datastore::auth
