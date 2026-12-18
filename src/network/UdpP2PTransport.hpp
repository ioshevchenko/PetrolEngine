#pragma once
#include "IP2PTransport.hpp"
#include "IPv4Endpoint.hpp"
#include <cstdint>
#include <functional>
#include <unordered_set>

namespace network::rpc {

    struct UdpBindOptions {
        bool reuseAddress = false; // SO_REUSEADDR (always on in the original); default exclusive bind
        bool broadcast = false;    // SO_BROADCAST (always on in the original)
        size_t maxDatagramsPerPump = 256;
    };

    // IPv4 datagram transport (original: AF_INET/SOCK_DGRAM, nonblocking).
    // One RPC frame == one UDP datagram, sent/received byte-exact with no prefix, magic or
    // handshake. Peers are IPv4Endpoint tokens (see IPv4Endpoint).
    //
    // Admission (our policy, the original transport has no equivalent): a datagram from a peer is
    // delivered when we are accepting OR we have sent to that peer; closeSession() blocks a peer
    // until allowPeer() or a new send() to it.
    class UdpP2PTransport : public IP2PTransport {
    public:
        static constexpr size_t kMaxReceiveBytes = 3000;   // recvfrom length
        static constexpr size_t kMaxSendBytes = 65507;     // IPv4 UDP payload limit

        using BindOptions = UdpBindOptions;
        enum class SendResult { Sent, WouldBlock, Error };
        // Test seam: replaces the real sendto (so no packet touches the network).
        using SendOverride = std::function<SendResult(const IPv4Endpoint& to, const uint8_t* data, size_t size)>;

        UdpP2PTransport() = default;
        ~UdpP2PTransport() override;
        UdpP2PTransport(const UdpP2PTransport&) = delete;
        UdpP2PTransport& operator=(const UdpP2PTransport&) = delete;

        // Binds a new socket; address 0 == INADDR_ANY, port 0 == OS-assigned. On failure the
        // previous socket (if any) stays active and nativeError() holds the OS error.
        bool bind(IPv4Endpoint local, const BindOptions& options = {});
        void closeSocket();
        [[nodiscard]] bool isBound() const { return m_socket != kNoSocket; }
        [[nodiscard]] IPv4Endpoint localEndpoint() const { return m_local; }
        [[nodiscard]] int nativeError() const { return m_nativeError; }
        [[nodiscard]] uint64_t droppedWouldBlock() const { return m_droppedWouldBlock; }
        [[nodiscard]] uint64_t droppedOversize() const { return m_droppedOversize; }
        [[nodiscard]] uint64_t droppedUnadmitted() const { return m_droppedUnadmitted; }

        bool allowPeer(uint64_t token); // false when `token` is not an IPv4 token
        void setSendOverride(SendOverride fn) { m_sendOverride = std::move(fn); }

        void setReceiveCallback(ReceiveCallback cb) override { m_recv = std::move(cb); }
        void setAccepting(bool on) override { m_accepting = on; }
        bool send(uint64_t remoteId, const uint8_t* data, size_t size, Channel ch) override;
        void pump() override;
        void closeSession(uint64_t remoteId) override;

    private:
        static constexpr uintptr_t kNoSocket = ~uintptr_t{0};
        bool admitted(uint64_t token) const;
        SendResult rawSend(const IPv4Endpoint& to, const uint8_t* data, size_t size);

        uintptr_t m_socket = kNoSocket; // SOCKET / fd, opaque here to keep platform headers out
        IPv4Endpoint m_local{};
        BindOptions m_options{};
        int m_nativeError = 0;
        bool m_accepting = false;
        bool m_inPump = false;
        ReceiveCallback m_recv;
        SendOverride m_sendOverride;
        std::unordered_set<uint64_t> m_known;   // peers we have sent to
        std::unordered_set<uint64_t> m_blocked; // peers closed by closeSession / send error
        uint64_t m_droppedWouldBlock = 0, m_droppedOversize = 0, m_droppedUnadmitted = 0;
    };

}
