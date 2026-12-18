#pragma once
#include "IP2PTransport.hpp"
#include "IPv4Endpoint.hpp"
#include <memory>

namespace network::rpc {

    // Routes by peer id: IPv4Endpoint tokens go to the IPv4 transport, everything else (SteamID64)
    // to the distribution (Steam P2P) transport. Receive callbacks of both children are forwarded
    // to this transport's callback with the child's own ids, so the Steam id space is untouched.
    // The children's callbacks are detached on destruction.
    class CompositeP2PTransport : public IP2PTransport {
    public:
        // Non-owning: both transports must outlive the composite.
        CompositeP2PTransport(IP2PTransport& distribution, IP2PTransport& ip);
        // Owning variant used by RpcManager.
        CompositeP2PTransport(std::unique_ptr<IP2PTransport> distribution, std::unique_ptr<IP2PTransport> ip);
        ~CompositeP2PTransport() override;
        CompositeP2PTransport(const CompositeP2PTransport&) = delete;
        CompositeP2PTransport& operator=(const CompositeP2PTransport&) = delete;

        void setReceiveCallback(ReceiveCallback cb) override { m_recv = std::move(cb); }
        void setAccepting(bool on) override;
        bool send(uint64_t remoteId, const uint8_t* data, size_t size, Channel ch) override;
        void pump() override;
        void closeSession(uint64_t remoteId) override;

        [[nodiscard]] IP2PTransport& distribution() { return m_distribution; }
        [[nodiscard]] IP2PTransport& ip() { return m_ip; }

    private:
        void attach();
        void forward(uint64_t id, const uint8_t* data, size_t size);

        std::unique_ptr<IP2PTransport> m_ownedDistribution, m_ownedIp;
        IP2PTransport& m_distribution;
        IP2PTransport& m_ip;
        ReceiveCallback m_recv;
    };

}
