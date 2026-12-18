#include "IPv4Endpoint.hpp"
#include "UdpSocketPlatform.hpp"

namespace network::rpc {

    namespace {
        bool parseDecimal(std::string_view s, unsigned maxDigits, unsigned maxValue, unsigned& out, bool allowLeadingZero) {
            if (s.empty() || s.size() > maxDigits) return false;
            if (!allowLeadingZero && s.size() > 1 && s[0] == '0') return false;
            unsigned v = 0;
            for (char c : s) {
                if (c < '0' || c > '9') return false;
                v = v * 10 + static_cast<unsigned>(c - '0');
            }
            if (v > maxValue) return false;
            out = v;
            return true;
        }

        bool parseAddress(std::string_view s, uint32_t& out) {
            uint32_t value = 0;
            for (int part = 0; part < 4; ++part) {
                const size_t dot = s.find('.');
                if ((part < 3) != (dot != std::string_view::npos)) return false;
                unsigned octet = 0;
                if (!parseDecimal(s.substr(0, dot), 3, 255, octet, false)) return false;
                value = (value << 8) | octet;
                if (part < 3) s.remove_prefix(dot + 1);
            }
            out = value;
            return true;
        }

        bool validOverride(std::optional<int> o) { return !o || (*o >= 0 && *o <= 65535); }
        constexpr std::string_view kTcpIpPrefix = "TCP_IP:";
    }

    std::string IPv4Endpoint::toString() const {
        return std::to_string((address >> 24) & 0xFF) + '.' + std::to_string((address >> 16) & 0xFF) + '.' +
               std::to_string((address >> 8) & 0xFF) + '.' + std::to_string(address & 0xFF) + ':' + std::to_string(port);
    }

    std::optional<IPv4Endpoint> IPv4Endpoint::parse(std::string_view text, std::optional<int> portOverride) {
        if (!validOverride(portOverride)) return std::nullopt;
        const size_t colon = text.find(':');
        const std::string_view host = text.substr(0, colon);
        IPv4Endpoint ep;
        if (!parseAddress(host, ep.address)) return std::nullopt;
        std::optional<unsigned> textPort;
        if (colon != std::string_view::npos) {
            unsigned p = 0;
            if (!parseDecimal(text.substr(colon + 1), 5, 65535, p, true)) return std::nullopt;
            textPort = p;
        }
        if (portOverride) ep.port = static_cast<uint16_t>(*portOverride);
        else if (textPort) ep.port = static_cast<uint16_t>(*textPort);
        else return std::nullopt;
        return ep;
    }

    std::optional<uint32_t> IPv4Endpoint::resolveHost(std::string_view host) {
        uint32_t numeric = 0;
        if (parseAddress(host, numeric)) return numeric;
        if (host.empty() || host.size() > 255) return std::nullopt;
        udp_platform::ensureSocketsStarted();
        const std::string name(host);
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* result = nullptr;
        if (getaddrinfo(name.c_str(), nullptr, &hints, &result) != 0 || !result) return std::nullopt;
        std::optional<uint32_t> out;
        for (auto* it = result; it; it = it->ai_next) {
            if (it->ai_family == AF_INET && it->ai_addr) {
                out = ntohl(reinterpret_cast<sockaddr_in*>(it->ai_addr)->sin_addr.s_addr);
                break;
            }
        }
        freeaddrinfo(result);
        return out;
    }

    std::optional<IPv4Endpoint> IPv4Endpoint::resolve(std::string_view text, std::optional<int> portOverride) {
        if (!validOverride(portOverride)) return std::nullopt;
        if (text.substr(0, kTcpIpPrefix.size()) == kTcpIpPrefix) text.remove_prefix(kTcpIpPrefix.size());
        const size_t colon = text.find(':');
        IPv4Endpoint ep;
        if (colon != std::string_view::npos) {
            unsigned p = 0;
            if (!parseDecimal(text.substr(colon + 1), 5, 65535, p, true)) return std::nullopt;
            ep.port = static_cast<uint16_t>(p);
        } else if (!portOverride) {
            return std::nullopt;
        }
        if (portOverride) ep.port = static_cast<uint16_t>(*portOverride);
        const auto address = resolveHost(text.substr(0, colon));
        if (!address) return std::nullopt;
        ep.address = *address;
        return ep;
    }

    std::string IPv4Endpoint::hostName() {
        udp_platform::ensureSocketsStarted();
        char buffer[256] = {};
        if (::gethostname(buffer, sizeof(buffer) - 1) != 0 || buffer[0] == '\0') return "127.0.0.1";
        return buffer;
    }

}
