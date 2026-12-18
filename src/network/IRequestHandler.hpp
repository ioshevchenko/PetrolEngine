#ifndef PETROLENGINE_REQUESTHANDLER_HPP
#define PETROLENGINE_REQUESTHANDLER_HPP

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace network::request {
    using HttpCallback = std::function<void(bool, std::string_view)>;

    class IRequestHandler {
    public:
        virtual ~IRequestHandler() = default;

        virtual void httpRequest(
            std::string_view url,
            HttpCallback callback,
            const std::unordered_map<std::string, std::string> &headers
        ) = 0;

        virtual void httpRequestPost(
            std::string_view url,
            HttpCallback callback,
            std::string_view contentType,
            std::string_view body,
            size_t bodySize,
            const std::unordered_map<std::string, std::string> &headers
        ) = 0;

        virtual void httpRequestPut(
            std::string_view url,
            HttpCallback callback,
            std::string_view contentType,
            std::string_view body,
            size_t bodySize,
            const std::unordered_map<std::string, std::string> &headers
        ) = 0;
    };
}

#endif