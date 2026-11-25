#pragma once

#include <drogon/HttpTypes.h>
#include <string>

namespace sgrn
{

inline std::string httpMethodName(drogon::HttpMethod t_method) {
    switch (t_method) {
        case drogon::Get:
            return "GET";
        case drogon::Post:
            return "POST";
        case drogon::Put:
            return "PUT";
        case drogon::Delete:
            return "DELETE";
        case drogon::Head:
            return "HEAD";
        default:
            return "GET";
    }
}

} // namespace sgrn