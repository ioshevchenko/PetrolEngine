#ifndef PETROLENGINE_CURLREQUESTHANDLER_HPP
#define PETROLENGINE_CURLREQUESTHANDLER_HPP

#include "IRequestHandler.hpp"
#include "HttpResponse.hpp"
#include <curl/curl.h>
#include <memory>
#include <vector>

namespace network::request {
    class CurlRequestHandler : public IRequestHandler {
        struct Pending;
        CURLM* m_multi = nullptr;
        std::vector<std::unique_ptr<Pending>> m_pending;
        std::vector<std::unique_ptr<Pending>> m_ready;
        void update();


    public:
        CurlRequestHandler();
        ~CurlRequestHandler() override;
        CurlRequestHandler(const CurlRequestHandler&) = delete;
        CurlRequestHandler& operator=(const CurlRequestHandler&) = delete;
        using ResponseCallback = std::function<void(const HttpResponse&)>;
        void request(std::string_view method, std::string_view url, ResponseCallback callback,
                     std::string_view contentType, std::string_view body, size_t bodySize,
                     const std::unordered_map<std::string, std::string>& headers);
        static void updateAll();
        static void clearAllCallbacks();

        void httpRequest(
            std::string_view url,
            HttpCallback callback,
            const std::unordered_map<std::string, std::string> &headers
        ) override;

        void httpRequestPost(
            std::string_view url,
            HttpCallback callback,
            std::string_view contentType,
            std::string_view body,
            size_t bodySize,
            const std::unordered_map<std::string, std::string> &headers
        ) override;

        void httpRequestPut(
            std::string_view url,
            HttpCallback callback,
            std::string_view contentType,
            std::string_view body,
            size_t bodySize,
            const std::unordered_map<std::string, std::string> &headers
        ) override;
    };
}

#endif
