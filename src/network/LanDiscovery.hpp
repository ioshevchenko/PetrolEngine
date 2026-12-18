#pragma once
#include "IPv4Endpoint.hpp"
#include "UdpP2PTransport.hpp"
#include <cstdint>
#include <functional>
#include <vector>

namespace network::rpc {

    struct LanDiscoveryOptions {
        size_t maxResponses = 64;       // session stops after this many accepted responses
        size_t maxResponseBytes = 3000; // larger replies are dropped
    };

    // LAN discovery primitives. Discovery in the original is NOT a separate wire protocol:
    // Network:broadcast(port) returns an RPC caller that sends the normal RPC (discover_host / server_up)
    // to a cached list of broadcast addresses. This header provides
    //   * the target list rule (each local interface IPv4 address plus its fixed /16 broadcast, netmask
    //     ignored),
    //   * a sender-injected broadcast caller (sendToAll), used by RpcManager::broadcastLan, and
    //   * a self-contained query/response session (start/pump/cancel) with bounded responses and teardown.
    class LanDiscovery {
    public:
        using Options = LanDiscoveryOptions;
        using ResponseCallback = std::function<void(IPv4Endpoint from, const std::vector<uint8_t>& bytes)>;
        using SendFn = std::function<bool(const IPv4Endpoint& to, const uint8_t* data, size_t size)>;

        // For each interface address: the address itself, then (addr & 0xFFFF0000) | 0xFFFF. Duplicates
        // (several interfaces in one /16) are collapsed, keeping first-seen order.
        [[nodiscard]] static std::vector<IPv4Endpoint> broadcastTargets(const std::vector<uint32_t>& interfaceAddresses,
                                                                        uint16_t port);
        // Host-order IPv4 addresses of the operational local interfaces; enumerated once and cached for the
        // process (like the original list). refresh=true re-enumerates.
        [[nodiscard]] static const std::vector<uint32_t>& localInterfaceAddresses(bool refresh = false);
        [[nodiscard]] static std::vector<IPv4Endpoint> localBroadcastTargets(uint16_t port) {
            return broadcastTargets(localInterfaceAddresses(), port);
        }
        // Sends the same datagram to every target through `send`; returns how many sends succeeded.
        static size_t sendToAll(const std::vector<IPv4Endpoint>& targets, const uint8_t* data, size_t size,
                                const SendFn& send);

        // Binds `local` (SO_BROADCAST on), sends `query` to every target now and `resends` more times evenly
        // spread over `timeoutSeconds`, then collects replies (from any endpoint) until the timeout, the
        // response cap, or cancel(). Time only advances through pump(dt).
        bool start(IPv4Endpoint local, std::vector<IPv4Endpoint> targets, std::vector<uint8_t> query,
                   int resends, double timeoutSeconds, ResponseCallback onResponse, const Options& options);
        void pump(double dtSeconds);
        void cancel(); // idempotent; safe from inside the response callback
        [[nodiscard]] bool active() const { return m_active; }
        [[nodiscard]] size_t responses() const { return m_responses; }

    private:
        void sendQuery();

        UdpP2PTransport m_transport;
        std::vector<IPv4Endpoint> m_targets;
        std::vector<uint8_t> m_query;
        ResponseCallback m_callback;
        Options m_options;
        bool m_active = false;
        int m_resends = 0, m_resent = 0;
        double m_timeout = 0, m_elapsed = 0;
        size_t m_responses = 0;
    };

}
