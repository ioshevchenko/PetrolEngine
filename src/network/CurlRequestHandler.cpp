#include "CurlRequestHandler.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>

namespace network::request {
namespace {
constexpr size_t kMaxResponse = 16 * 1024 * 1024;
std::vector<CurlRequestHandler*>& handlers() {
    static auto* list = new std::vector<CurlRequestHandler*>;
    return *list;
}
bool initializeCurl() {
    static const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    return ready;
}
uint64_t& callbackGeneration() { static uint64_t value = 0; return value; }
}
struct CurlRequestHandler::Pending {
    CURL* easy = nullptr;
    curl_slist* headers = nullptr;
    std::string url, method, body;
    HttpResponse response;
    ResponseCallback callback;
    uint64_t generation = callbackGeneration();
    ~Pending() {
        if (easy) curl_easy_cleanup(easy);
        curl_slist_free_all(headers);
    }
    static size_t write(char* ptr, size_t size, size_t count, void* user) {
        auto& body = static_cast<Pending*>(user)->response.body;
        if (size && count > (std::numeric_limits<size_t>::max)() / size) return 0;
        const size_t n = size * count;
        if (n > kMaxResponse - body.size()) return 0;
        try { body.append(ptr, n); } catch (...) { return 0; }
        return n;
    }
};
CurlRequestHandler::CurlRequestHandler() {
    if (initializeCurl()) m_multi = curl_multi_init();
    handlers().push_back(this);
}
CurlRequestHandler::~CurlRequestHandler() {
    std::erase(handlers(), this);
    if (m_multi) {
        for (auto& p : m_pending) curl_multi_remove_handle(m_multi, p->easy);
        m_pending.clear();
        curl_multi_cleanup(m_multi);
    }
}
void CurlRequestHandler::request(std::string_view method, std::string_view url,
                                ResponseCallback callback, std::string_view contentType,
                                std::string_view body, size_t bodySize,
                                const std::unordered_map<std::string, std::string>& headers) {
    auto fail = [&] {
        if (callback) { HttpResponse r; r.error = "Invalid or unavailable HTTP request"; callback(r); }
    };
    if (!m_multi || bodySize > body.size() || bodySize > kMaxResponse || m_pending.size() >= 32 ||
        (method != "GET" && method != "POST" && method != "PUT" && method != "DELETE" &&
         method != "OPTIONS" && method != "PATCH" && method != "HEAD")) { fail(); return; }
    auto p = std::make_unique<Pending>();
    p->easy = curl_easy_init();
    if (!p->easy) { fail(); return; }
    p->url = url;
    p->method = method;
    p->body = body.substr(0, bodySize);
    p->callback = std::move(callback);
    auto* easy = p->easy;
    curl_easy_setopt(easy, CURLOPT_URL, p->url.c_str());
    curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, p->method.c_str());
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_USERAGENT, "PetrolEngine");
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, Pending::write);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, p.get());
    if (method == "HEAD") curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
    if (method == "POST" || method == "PUT" || method == "PATCH" || bodySize > 0) {
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, p->body.c_str());
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(bodySize));
    }
    if (!contentType.empty()) {
        const std::string header = "Content-Type: " + std::string(contentType);
        p->headers = curl_slist_append(p->headers, header.c_str());
    }
    for (const auto& [key, value] : headers) {
        const std::string header = key + ": " + value;
        p->headers = curl_slist_append(p->headers, header.c_str());
    }
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, p->headers);
    if (curl_multi_add_handle(m_multi, easy) != CURLM_OK) {
        if (p->callback) { p->response.error = "Could not enqueue HTTP request"; p->callback(p->response); }
        return;
    }
    m_pending.push_back(std::move(p));
}
void CurlRequestHandler::update() {
    if (!m_multi) return;
    int running = 0;
    curl_multi_perform(m_multi, &running);
    int remaining = 0;
    while (auto* msg = curl_multi_info_read(m_multi, &remaining)) {
        if (msg->msg != CURLMSG_DONE) continue;
        auto it = std::find_if(m_pending.begin(), m_pending.end(), [&](const auto& p) {
            return p->easy == msg->easy_handle;
        });
        if (it == m_pending.end()) continue;
        auto p = std::move(*it);
        m_pending.erase(it);
        long status = 0;
        curl_easy_getinfo(p->easy, CURLINFO_RESPONSE_CODE, &status);
        p->response.statusCode = static_cast<int>(status);
        p->response.success = msg->data.result == CURLE_OK;
        if (!p->response.success) p->response.error = curl_easy_strerror(msg->data.result);
        curl_multi_remove_handle(m_multi, p->easy);
        m_ready.push_back(std::move(p));
    }
    while (!m_ready.empty()) {
        auto p = std::move(m_ready.front());
        m_ready.erase(m_ready.begin());
        if (p->generation != callbackGeneration()) p->callback = nullptr;
        if (p->callback) p->callback(p->response);
    }
}
void CurlRequestHandler::updateAll() {
    const auto copy = handlers();
    for (auto* h : copy) h->update();
}
void CurlRequestHandler::clearAllCallbacks() {
    ++callbackGeneration();
    for (auto* h : handlers()) {
        for (auto& p : h->m_pending) curl_multi_remove_handle(h->m_multi, p->easy);
        h->m_pending.clear();
        h->m_ready.clear();
    }
}
void CurlRequestHandler::httpRequest(std::string_view url, HttpCallback cb,
                                   const std::unordered_map<std::string, std::string>& headers) {
    request("GET", url, [cb = std::move(cb)](const HttpResponse& r) {
        if (cb) cb(r.success && r.statusCode >= 200 && r.statusCode < 300, r.body);
    }, {}, {}, 0, headers);
}
void CurlRequestHandler::httpRequestPost(std::string_view url, HttpCallback cb,
                                        std::string_view type, std::string_view body, size_t n,
                                        const std::unordered_map<std::string, std::string>& headers) {
    request("POST", url, [cb = std::move(cb)](const HttpResponse& r) {
        if (cb) cb(r.success && r.statusCode >= 200 && r.statusCode < 300, r.body);
    }, type, body, n, headers);
}
void CurlRequestHandler::httpRequestPut(std::string_view url, HttpCallback cb,
                                       std::string_view type, std::string_view body, size_t n,
                                       const std::unordered_map<std::string, std::string>& headers) {
    request("PUT", url, [cb = std::move(cb)](const HttpResponse& r) {
        if (cb) cb(r.success && r.statusCode >= 200 && r.statusCode < 300, r.body);
    }, type, body, n, headers);
}
}
