#include "LanDiscovery.hpp"
#include "UdpSocketPlatform.hpp"
#include <algorithm>

namespace network::rpc {

    std::vector<IPv4Endpoint> LanDiscovery::broadcastTargets(const std::vector<uint32_t>& interfaceAddresses, uint16_t port) {
        std::vector<IPv4Endpoint> out;
        const auto add = [&](uint32_t address) {
            const IPv4Endpoint ep{address, port};
            if (std::find(out.begin(), out.end(), ep) == out.end()) out.push_back(ep);
        };
        for (uint32_t address : interfaceAddresses) {
            add(address);
            add((address & 0xFFFF0000u) | 0xFFFFu); // fixed /16 directed broadcast, netmask ignored (6AE22C)
        }
        return out;
    }

    namespace {
        std::vector<uint32_t> enumerateInterfaces() {
            std::vector<uint32_t> out;
            udp_platform::ensureSocketsStarted();
#ifdef _WIN32
            ULONG size = 16 * 1024;
            std::vector<uint8_t> buffer;
            ULONG rc = ERROR_BUFFER_OVERFLOW;
            const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
            for (int attempt = 0; attempt < 3 && rc == ERROR_BUFFER_OVERFLOW; ++attempt) {
                buffer.resize(size);
                rc = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
            }
            if (rc != NO_ERROR) return out;
            for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
                if (a->OperStatus != IfOperStatusUp) continue;
                for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
                    if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
                    const auto* sa = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
                    out.push_back(ntohl(sa->sin_addr.s_addr));
                }
            }
#else
            ifaddrs* list = nullptr;
            if (getifaddrs(&list) != 0) return out;
            for (auto* i = list; i; i = i->ifa_next) {
                if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & 1u /*IFF_UP*/)) continue;
                out.push_back(ntohl(reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr));
            }
            freeifaddrs(list);
#endif
            return out;
        }
    }

    const std::vector<uint32_t>& LanDiscovery::localInterfaceAddresses(bool refresh) {
        static std::vector<uint32_t> cache;
        static bool filled = false;
        if (!filled || refresh) { cache = enumerateInterfaces(); filled = true; }
        return cache;
    }

    size_t LanDiscovery::sendToAll(const std::vector<IPv4Endpoint>& targets, const uint8_t* data, size_t size,
                                   const SendFn& send) {
        size_t ok = 0;
        if (!send) return 0;
        for (const auto& target : targets) if (send(target, data, size)) ++ok;
        return ok;
    }

    bool LanDiscovery::start(IPv4Endpoint local, std::vector<IPv4Endpoint> targets, std::vector<uint8_t> query,
                             int resends, double timeoutSeconds, ResponseCallback onResponse, const Options& options) {
        cancel();
        if (targets.empty() || query.empty() || !onResponse || timeoutSeconds <= 0) return false;
        UdpP2PTransport::BindOptions bindOptions;
        bindOptions.broadcast = true;
        if (!m_transport.bind(local, bindOptions)) return false;
        m_transport.setAccepting(true); // replies come from the responders' unicast addresses, unknown to us
        m_transport.setReceiveCallback([this](uint64_t id, const uint8_t* data, size_t size) {
            if (!m_active) return;
            const auto from = IPv4Endpoint::fromToken(id);
            if (!from || size > m_options.maxResponseBytes) return;
            ++m_responses;
            ResponseCallback cb = m_callback;
            cb(*from, std::vector<uint8_t>(data, data + size));
            if (m_active && m_responses >= m_options.maxResponses) cancel();
        });
        m_targets = std::move(targets);
        m_query = std::move(query);
        m_callback = std::move(onResponse);
        m_options = options;
        m_resends = std::max(0, resends);
        m_resent = 0;
        m_timeout = timeoutSeconds;
        m_elapsed = 0;
        m_responses = 0;
        m_active = true;
        sendQuery();
        return true;
    }

    void LanDiscovery::sendQuery() {
        for (const auto& target : m_targets) m_transport.send(target.token(), m_query.data(), m_query.size(), Channel::Unreliable);
    }

    void LanDiscovery::pump(double dtSeconds) {
        if (!m_active) return;
        m_transport.pump();
        if (!m_active) return;
        m_elapsed += std::max(0.0, dtSeconds);
        const double interval = m_timeout / (m_resends + 1);
        while (m_resent < m_resends && m_elapsed >= interval * (m_resent + 1) && m_elapsed < m_timeout) {
            ++m_resent;
            sendQuery();
        }
        if (m_elapsed >= m_timeout) cancel();
    }

    void LanDiscovery::cancel() {
        const bool wasActive = m_active;
        m_active = false;
        if (wasActive || m_transport.isBound()) {
            m_transport.closeSocket();
            m_transport.setReceiveCallback({});
        }
        m_callback = nullptr;
    }

}
