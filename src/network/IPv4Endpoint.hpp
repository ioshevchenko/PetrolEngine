#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace network::rpc {

    // IPv4 address + UDP port in HOST byte order (the original engine stores both host-order in its
    // SocketAddress). Converted to a 64-bit peer token so the
    // existing IP2PTransport interface (which addresses peers by uint64_t) can carry it.
    //
    // Token layout: 0xFFFF | address(32) | port(16). A SteamID64 has its top 16 bits equal to the
    // universe/type bits (0x0110....), never 0xFFFF, so the two id spaces cannot collide.
    struct IPv4Endpoint {
        uint32_t address = 0; // host order, 0x7f000001 == 127.0.0.1
        uint16_t port = 0;    // host order

        static constexpr uint64_t kTokenTag = 0xFFFF000000000000ull;
        static constexpr uint64_t kTokenMask = 0xFFFF000000000000ull;

        [[nodiscard]] static constexpr bool isToken(uint64_t id) { return (id & kTokenMask) == kTokenTag; }
        [[nodiscard]] constexpr uint64_t token() const {
            return kTokenTag | (static_cast<uint64_t>(address) << 16) | port;
        }
        [[nodiscard]] static constexpr std::optional<IPv4Endpoint> fromToken(uint64_t id) {
            if (!isToken(id)) return std::nullopt;
            return IPv4Endpoint{static_cast<uint32_t>((id >> 16) & 0xFFFFFFFFu), static_cast<uint16_t>(id & 0xFFFFu)};
        }
        [[nodiscard]] std::string toString() const; // "a.b.c.d:port"

        friend constexpr bool operator==(const IPv4Endpoint&, const IPv4Endpoint&) = default;

        // Strict numeric parse of "a.b.c.d[:port]" (no DNS, never blocks, no leading zeros, no
        // signs/whitespace). `portOverride` (the explicit numeric Lua port argument) wins over a
        // parsed port and also makes the textual port optional. Without a port anywhere -> nullopt.
        [[nodiscard]] static std::optional<IPv4Endpoint> parse(std::string_view text,
                                                               std::optional<int> portOverride = std::nullopt);

        // Handshake address in the original: optional literal "TCP_IP:" prefix, then host[:port]
        // where the FIRST colon splits host and decimal port. Host may be a hostname; it is
        // resolved with resolveHost() (blocking DNS - call only at explicit handshake time).
        // nullopt when the port is malformed or the host cannot be resolved (original: zero address).
        [[nodiscard]] static std::optional<IPv4Endpoint> resolve(std::string_view text,
                                                                 std::optional<int> portOverride = std::nullopt);

        // gethostbyname-equivalent: first IPv4 of `host`; numeric hosts are parsed without DNS.
        [[nodiscard]] static std::optional<uint32_t> resolveHost(std::string_view host);

        // Network:hostname() (matching the original): gethostname(), or "127.0.0.1" when it fails.
        [[nodiscard]] static std::string hostName();
    };

}
