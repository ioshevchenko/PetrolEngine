#include "test_main.hpp"
#include "network/CurlRequestHandler.hpp"
#include <winsock2.h>
#include <chrono>
#include <thread>
#include <string>

using network::request::CurlRequestHandler;
using network::request::HttpResponse;

TEST_CASE(http_invalid_body_size_is_rejected_before_enqueue) {
    CurlRequestHandler h;
    int calls = 0;
    h.request("POST", "http://127.0.0.1:9", [&](const HttpResponse& r) {
        ++calls; CHECK(!r.success); CHECK_EQ(r.statusCode, 0);
    }, {}, "abc", 4, {});
    CHECK_EQ(calls, 1);
}

TEST_CASE(http_patch_runs_asynchronously_and_preserves_error_status) {
    WSADATA data;
    CHECK_EQ(WSAStartup(MAKEWORD(2, 2), &data), 0);
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(listener != INVALID_SOCKET);
    sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK_EQ(bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);
    CHECK_EQ(listen(listener, 1), 0);
    int n = sizeof(addr);
    CHECK_EQ(getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &n), 0);
    std::string received;
    std::thread server([&] {
        fd_set ready; FD_ZERO(&ready); FD_SET(listener, &ready);
        timeval wait{5, 0};
        if (select(0, &ready, nullptr, nullptr, &wait) <= 0) return;
        SOCKET peer = accept(listener, nullptr, nullptr);
        if (peer == INVALID_SOCKET) return;
        DWORD timeout = 3000;
        setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        char buf[4096];
        while (received.find("\r\n\r\n") == std::string::npos) {
            int count = recv(peer, buf, sizeof(buf), 0);
            if (count <= 0) break;
            received.append(buf, count);
        }
        const std::string response = "HTTP/1.1 418 Teapot\r\nContent-Length: 3\r\nConnection: close\r\n\r\ntea";
        send(peer, response.data(), static_cast<int>(response.size()), 0);
        closesocket(peer);
    });
    CurlRequestHandler h;
    bool called = false;
    std::string url = "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port)) + "/test";
    const size_t size = url.size();
    url += "ignored";
    const auto start = std::chrono::steady_clock::now();
    h.request("PATCH", std::string_view(url.data(), size), [&](const HttpResponse& r) {
        called = true; CHECK(r.success); CHECK_EQ(r.statusCode, 418); CHECK_EQ(r.body, std::string("tea"));
    }, "text/plain", "abc", 3, {});
    CHECK(!called);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(200));
    while (!called && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
        CurlRequestHandler::updateAll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    server.join();
    closesocket(listener);
    WSACleanup();
    CHECK(called);
    CHECK(received.starts_with("PATCH /test HTTP/1.1\r\n"));
}

TEST_CASE(http_teardown_drops_pending_callback) {
    CurlRequestHandler h;
    int calls = 0;
    h.request("GET", "http://127.0.0.1:9", [&](const HttpResponse&) { ++calls; }, {}, {}, 0, {});
    CurlRequestHandler::clearAllCallbacks();
    CurlRequestHandler::updateAll();
    CHECK_EQ(calls, 0);
}
