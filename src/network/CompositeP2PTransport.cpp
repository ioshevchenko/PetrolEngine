#include "CompositeP2PTransport.hpp"

namespace network::rpc {

    CompositeP2PTransport::CompositeP2PTransport(IP2PTransport& distribution, IP2PTransport& ip)
        : m_distribution(distribution), m_ip(ip) {
        attach();
    }

    CompositeP2PTransport::CompositeP2PTransport(std::unique_ptr<IP2PTransport> distribution,
                                                 std::unique_ptr<IP2PTransport> ip)
        : m_ownedDistribution(std::move(distribution)), m_ownedIp(std::move(ip)),
          m_distribution(*m_ownedDistribution), m_ip(*m_ownedIp) {
        attach();
    }

    CompositeP2PTransport::~CompositeP2PTransport() {
        m_distribution.setReceiveCallback({});
        m_ip.setReceiveCallback({});
    }

    void CompositeP2PTransport::attach() {
        // A child callback outlives nothing: the destructor detaches both before members die.
        m_distribution.setReceiveCallback([this](uint64_t id, const uint8_t* d, size_t n) { forward(id, d, n); });
        m_ip.setReceiveCallback([this](uint64_t id, const uint8_t* d, size_t n) { forward(id, d, n); });
    }

    void CompositeP2PTransport::forward(uint64_t id, const uint8_t* data, size_t size) {
        if (!m_recv) return;
        ReceiveCallback cb = m_recv;
        cb(id, data, size);
    }

    void CompositeP2PTransport::setAccepting(bool on) {
        m_distribution.setAccepting(on);
        m_ip.setAccepting(on);
    }

    bool CompositeP2PTransport::send(uint64_t remoteId, const uint8_t* data, size_t size, Channel ch) {
        return (IPv4Endpoint::isToken(remoteId) ? m_ip : m_distribution).send(remoteId, data, size, ch);
    }

    void CompositeP2PTransport::pump() {
        m_distribution.pump();
        m_ip.pump();
    }

    void CompositeP2PTransport::closeSession(uint64_t remoteId) {
        (IPv4Endpoint::isToken(remoteId) ? m_ip : m_distribution).closeSession(remoteId);
    }

}
