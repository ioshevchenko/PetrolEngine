#ifndef PETROLENGINE_HTTPRESPONSE_HPP
#define PETROLENGINE_HTTPRESPONSE_HPP

#include <string>

namespace network::request {
    struct HttpResponse {
        int statusCode = 0;
        std::string body;
        bool success = false;
        std::string error;

        explicit operator bool() const { return success; }
    };
}

#endif