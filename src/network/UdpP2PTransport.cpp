#include "UdpP2PTransport.hpp"
#include "UdpSocketPlatform.hpp"
#include <vector>

namespace network::rpc {

    namespace up = udp_platform;

    namespace {
        up::Socket asSocket(uintptr_t s) { return static_cast<up::Socket>(s); }

        sockaddr_in toSockaddr(const IPv4Endpoint& ep) {
            sockaddr_in sa{};
            sa.sin_family = AF_INET;
            sa.sin_addr.s_addr = htonl(ep.address);
            sa.sin_port = htons(ep.port);
            return sa;
        }
    }

    UdpP2PTransport::~UdpP2PTransport() { closeSocket(); }

    void UdpP2PTransport::closeSocket() {
        if (m_socket == kNoSocket) return;
        up::closeSocket(asSocket(m_socket));
        m_socket = kNoSocket;
        m_local = {};
    }

    bool UdpP2PTransport::bind(IPv4Endpoint local, const BindOptions& options) {
        up::ensureSocketsStarted();
        // Re-binding the endpoint we already own would fail against ourselves: treat as success.
        if (m_socket != kNoSocket && local.port != 0 && local.port == m_local.port &&
            (local.address == m_local.address || local.address == 0) &&
            options.reuseAddress == m_options.reuseAddress && options.broadcast == m_options.broadcast) {
            m_options = options;
            return true;
        }
        const up::Socket s = ::socket(AF_INET, SOCK_DGRAM, 0); // original selector 1
        if (s == up::kInvalid) { m_nativeError = up::lastError(); return false; }
        auto fail = [&] { m_nativeError = up::lastError(); up::closeSocket(s); return false; };

        if (!up::setNonBlocking(s)) return fail(); // FIONBIO 1, as in the original
        if (options.reuseAddress) {
            const int on = 1;
            if (::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on) != 0) return fail();
        }
#ifdef _WIN32
        else {
            const int on = 1; // exclusive ownership of the port: nobody can hijack it with SO_REUSEADDR
            if (::setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on) != 0) return fail();
        }
#endif
        if (options.broadcast) {
            const int on = 1;
            if (::setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on) != 0) return fail();
        }
        sockaddr_in sa = toSockaddr(local);
        if (::bind(s, reinterpret_cast<sockaddr*>(&sa), sizeof sa) != 0) return fail();
        sockaddr_in actual{};
#ifdef _WIN32
        int len = sizeof actual;
#else
        socklen_t len = sizeof actual;
#endif
        if (::getsockname(s, reinterpret_cast<sockaddr*>(&actual), &len) != 0) return fail();

        closeSocket(); // success: only now release the previous socket
        m_socket = static_cast<uintptr_t>(s);
        m_local = IPv4Endpoint{ntohl(actual.sin_addr.s_addr), ntohs(actual.sin_port)};
        m_options = options;
        m_nativeError = 0;
        return true;
    }

    bool UdpP2PTransport::allowPeer(uint64_t token) {
        if (!IPv4Endpoint::isToken(token)) return false;
        m_blocked.erase(token);
        m_known.insert(token);
        return true;
    }

    void UdpP2PTransport::closeSession(uint64_t remoteId) {
        if (!IPv4Endpoint::isToken(remoteId)) return;
        m_known.erase(remoteId);
        m_blocked.insert(remoteId);
    }

    bool UdpP2PTransport::admitted(uint64_t token) const {
        if (m_blocked.count(token)) return false;
        return m_accepting || m_known.count(token) != 0;
    }

    UdpP2PTransport::SendResult UdpP2PTransport::rawSend(const IPv4Endpoint& to, const uint8_t* data, size_t size) {
        if (m_sendOverride) return m_sendOverride(to, data, size);
        const sockaddr_in sa = toSockaddr(to);
        const auto n = ::sendto(asSocket(m_socket), reinterpret_cast<const char*>(data), static_cast<int>(size), 0,
                                reinterpret_cast<const sockaddr*>(&sa), sizeof sa);
        if (n >= 0) return SendResult::Sent;
        return up::isWouldBlock(up::lastError()) ? SendResult::WouldBlock : SendResult::Error;
    }

    bool UdpP2PTransport::send(uint64_t remoteId, const uint8_t* data, size_t size, Channel) {
        if (m_socket == kNoSocket || !data || size == 0 || size > kMaxSendBytes) return false;
        const auto to = IPv4Endpoint::fromToken(remoteId);
        if (!to || to->address == 0 || to->port == 0) return false;
        m_blocked.erase(remoteId); // an explicit send (re)opens the peer
        m_known.insert(remoteId);
        switch (rawSend(*to, data, size)) {
            case SendResult::Sent: return true;
            case SendResult::WouldBlock: ++m_droppedWouldBlock; return false; // original: packet dropped
            case SendResult::Error:
                // The original closes the peer on any other send error.
                m_known.erase(remoteId);
                m_blocked.insert(remoteId);
                return false;
        }
        return false;
    }

    void UdpP2PTransport::pump() {
        if (m_inPump) return; // a receive callback re-entering pump must not recurse
        m_inPump = true;
        std::vector<uint8_t> buffer(kMaxReceiveBytes);
        for (size_t handled = 0; m_socket != kNoSocket && handled < m_options.maxDatagramsPerPump; ++handled) {
            sockaddr_in from{};
#ifdef _WIN32
            int fromLen = sizeof from;
#else
            socklen_t fromLen = sizeof from;
#endif
#ifdef _WIN32
            constexpr int recvFlags = 0;
#else
            // On POSIX, recvfrom silently truncates oversize datagrams unless MSG_TRUNC is set,
            // in which case it returns the real datagram length so we can drop it like WSAEMSGSIZE.
            constexpr int recvFlags = MSG_TRUNC;
#endif
            const auto n = ::recvfrom(asSocket(m_socket), reinterpret_cast<char*>(buffer.data()),
                                      static_cast<int>(buffer.size()), recvFlags,
                                      reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n < 0) {
                const int e = up::lastError();
                if (up::isWouldBlock(e)) break;
                if (up::isMsgSize(e)) { ++m_droppedOversize; continue; } // larger than 3000: truncated, dropped
                if (up::isConnReset(e)) continue; // original closes the peer; the OS does not say which one
                m_nativeError = e;
                break;
            }
            if (static_cast<size_t>(n) > buffer.size()) {
                ++m_droppedOversize;
                continue;
            }
            const IPv4Endpoint source{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)};
            const uint64_t token = source.token();
            if (!admitted(token)) { ++m_droppedUnadmitted; continue; }
            if (!m_recv) continue;
            ReceiveCallback cb = m_recv; // callback may replace/clear m_recv or close the socket
            cb(token, buffer.data(), static_cast<size_t>(n));
        }
        m_inPump = false;
    }

}
