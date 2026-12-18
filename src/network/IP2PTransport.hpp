#pragma once
#include <cstdint>
#include <cstddef>
#include <functional>

namespace network::rpc {

    // Datagram delivery mode requested by the caller.
    enum class Channel : uint8_t {
        Unreliable = 0,
        Reliable   = 1,
        Ordered    = 2,
    };

    // Peer-to-peer transport preserving datagram boundaries, with opaque 64-bit peer IDs.
    struct IP2PTransport {
        using ReceiveCallback = std::function<void(uint64_t remoteId, const uint8_t* data, size_t size)>;

        virtual ~IP2PTransport() = default;

        virtual void setReceiveCallback(ReceiveCallback cb) = 0;
        virtual void setAccepting(bool on) = 0;
        virtual bool send(uint64_t remoteId, const uint8_t* data, size_t size, Channel ch) = 0;
        virtual void pump() = 0;
        virtual void closeSession(uint64_t remoteId) = 0;
    };

}
