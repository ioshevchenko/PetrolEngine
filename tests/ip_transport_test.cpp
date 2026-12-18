#include "test_main.hpp"
#include "network/IPv4Endpoint.hpp"
#include "network/UdpP2PTransport.hpp"
#include "network/CompositeP2PTransport.hpp"
#include "network/LanDiscovery.hpp"
#include <chrono>
#include <thread>
#include <optional>
#include <vector>
using namespace network::rpc;

namespace {
IPv4Endpoint loopback() { return {0x7f000001u, 0}; }
template<class Predicate> bool until(UdpP2PTransport& transport, Predicate ready) {
    for (int i=0; i<100; ++i) {
        transport.pump();
        if (ready()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
struct FakeDistribution : IP2PTransport {
    ReceiveCallback receive;
    uint64_t sent=0, closed=0;
    bool accepting=false;
    void setReceiveCallback(ReceiveCallback cb) override { receive=std::move(cb); }
    void setAccepting(bool value) override { accepting=value; }
    bool send(uint64_t id,const uint8_t*,size_t,Channel) override { sent=id; return true; }
    void pump() override {}
    void closeSession(uint64_t id) override { closed=id; }
};
}
TEST_CASE(ip_endpoint_strict_parse_token_and_native_host_order) {
    auto parsed=IPv4Endpoint::parse("127.0.0.1:24800");
    CHECK(parsed.has_value()); if (!parsed) return;
    CHECK_EQ(parsed->address,0x7f000001u);
    CHECK_EQ(parsed->port,24800);
    CHECK_EQ(parsed->toString(),std::string("127.0.0.1:24800"));
    CHECK_EQ(parsed->token(),0xffff7f00000160e0ull);
    CHECK_EQ(IPv4Endpoint::fromToken(parsed->token()),parsed);
    CHECK(!IPv4Endpoint::fromToken(76561198000000000ull));
    CHECK(!IPv4Endpoint::fromToken(42));
    CHECK_EQ(IPv4Endpoint::parse("127.0.0.1:200",300)->port,300);
    CHECK_EQ(IPv4Endpoint::parse("127.0.0.1",200)->port,200);
    for(auto text : {"", "127.0.0.1", "1.2.3", "256.0.0.1:1", "1.2.3.4:-1", "1.2.3.4:65536", "1.2.3.4:2x", "1.2.3.4:", "1.2.3.4:1:2", "[::1]:1", "1.2.3.4: 2", "01.2.3.4:2"}) CHECK(!IPv4Endpoint::parse(text));
    CHECK(IPv4Endpoint::parse("0.0.0.0:0").has_value());
    auto host=IPv4Endpoint::resolve("localhost:1234");
    CHECK(host.has_value()); if(host) CHECK_EQ(host->address,0x7f000001u);
}
TEST_CASE(ip_udp_raw_datagrams_real_loopback) {
    UdpP2PTransport a,b;
    CHECK(a.bind(loopback())); CHECK(b.bind(loopback()));
    if(!a.isBound()||!b.isBound()) return;
    b.setAccepting(true);
    std::vector<std::vector<uint8_t>> received;
    b.setReceiveCallback([&](uint64_t id,const uint8_t* bytes,size_t size){ CHECK_EQ(id,a.localEndpoint().token()); received.emplace_back(bytes,bytes+size); });
    const uint8_t nativeBytes[]{0x01,0x1a,0,0xff,0x80};
    CHECK(a.send(b.localEndpoint().token(),nativeBytes,sizeof(nativeBytes),Channel::Reliable));
    CHECK(a.send(b.localEndpoint().token(),nativeBytes,2,Channel::Ordered));
    CHECK(until(b,[&]{return received.size()==2;}));
    if(received.size()==2) { CHECK_EQ(received[0],std::vector<uint8_t>(nativeBytes,nativeBytes+5)); CHECK_EQ(received[1].size(),2u); }
    CHECK(!a.send(76561198000000000ull,nativeBytes,1,Channel::Unreliable));
    CHECK(!a.send(IPv4Endpoint{0,1}.token(),nativeBytes,1,Channel::Unreliable));
    CHECK(!a.send(IPv4Endpoint{0x7f000001u,0}.token(),nativeBytes,1,Channel::Unreliable));
    CHECK(!a.send(b.localEndpoint().token(),nullptr,1,Channel::Unreliable));
    CHECK(!a.send(b.localEndpoint().token(),nativeBytes,65508,Channel::Unreliable));
}
TEST_CASE(ip_udp_admission_close_reconnect_and_loss) {
    UdpP2PTransport a,b;
    CHECK(a.bind(loopback())); CHECK(b.bind(loopback()));
    if(!a.isBound()||!b.isBound()) return;
    int received=0; b.setReceiveCallback([&](uint64_t,const uint8_t*,size_t){++received;});
    uint8_t payload=0xa5;
    CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Unreliable));
    b.pump(); CHECK_EQ(received,0);
    b.setAccepting(true);
    CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Unreliable));
    CHECK(until(b,[&]{return received==1;}));
    b.closeSession(a.localEndpoint().token());
    CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Unreliable)); b.pump(); CHECK_EQ(received,1);
    CHECK(b.allowPeer(a.localEndpoint().token()));
    CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Reliable));
    CHECK(until(b,[&]{return received==2;}));
    // Loss is tolerated by the transport: closing peer does not block its socket.
    b.closeSocket(); CHECK(!b.isBound()); CHECK(!b.send(a.localEndpoint().token(),&payload,1,Channel::Unreliable));
    CHECK(b.bind(loopback())); b.setAccepting(true);
    CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Unreliable));
    CHECK(until(b,[&]{return received==3;}));
}
TEST_CASE(ip_udp_failed_rebind_retains_previous_socket) {
    UdpP2PTransport a,b;
    CHECK(a.bind(loopback())); CHECK(b.bind(loopback()));
    if(!a.isBound()||!b.isBound()) return;
    auto previous=b.localEndpoint();
    CHECK(!b.bind(a.localEndpoint())); CHECK_EQ(b.localEndpoint(),previous); CHECK(b.isBound()); CHECK(b.nativeError()!=0);
    b.setAccepting(true); int count=0; b.setReceiveCallback([&](uint64_t,const uint8_t*,size_t){++count;});
    uint8_t payload=1; CHECK(a.send(previous.token(),&payload,1,Channel::Unreliable)); CHECK(until(b,[&]{return count==1;}));
}
TEST_CASE(ip_udp_callback_teardown_and_bounded_pump) {
    UdpP2PTransport a,b;
    UdpP2PTransport::BindOptions options; options.maxDatagramsPerPump=2;
    CHECK(a.bind(loopback())); CHECK(b.bind(loopback(),options));
    if(!a.isBound()||!b.isBound()) return;
    b.setAccepting(true); int count=0;
    b.setReceiveCallback([&](uint64_t,const uint8_t*,size_t){++count; b.pump();});
    uint8_t payload=1; for(int i=0;i<4;++i) CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Unreliable));
    b.pump(); CHECK_EQ(count,2); b.pump(); CHECK_EQ(count,4);
    b.setReceiveCallback([&](uint64_t,const uint8_t*,size_t){++count; b.setReceiveCallback({}); b.closeSocket();});
    CHECK(a.send(b.localEndpoint().token(),&payload,1,Channel::Unreliable)); CHECK(until(b,[&]{return count==5;})); CHECK(!b.isBound());
}
TEST_CASE(ip_composite_preserves_distribution_ids_and_detaches_callbacks) {
    FakeDistribution steam; UdpP2PTransport ip,remote;
    CHECK(ip.bind(loopback())); CHECK(remote.bind(loopback())); if(!ip.isBound()||!remote.isBound()) return;
    int count=0;
    {
        CompositeP2PTransport composite(steam,ip); composite.setAccepting(true); CHECK(steam.accepting);
        composite.setReceiveCallback([&](uint64_t,const uint8_t*,size_t){++count;});
        uint8_t payload=42;
        CHECK(composite.send(123,&payload,1,Channel::Reliable)); CHECK_EQ(steam.sent,123u);
        CHECK(remote.send(ip.localEndpoint().token(),&payload,1,Channel::Unreliable)); CHECK(until(ip,[&]{return count==1;}));
        steam.receive(123,&payload,1); CHECK_EQ(count,2);
        composite.closeSession(123); CHECK_EQ(steam.closed,123u);
    }
    CHECK(!steam.receive);
}
TEST_CASE(ip_lan_discovery_bounded_response_cancel_and_timeout) {
    UdpP2PTransport host; CHECK(host.bind(loopback())); if(!host.isBound()) return;
    host.setAccepting(true);
    host.setReceiveCallback([&](uint64_t id,const uint8_t*,size_t){uint8_t reply[]{9,8}; host.send(id,reply,2,Channel::Unreliable);});
    LanDiscovery discovery; LanDiscovery::Options options; options.maxResponses=1; options.maxResponseBytes=2;
    int count=0;
    std::vector<IPv4Endpoint> targets{host.localEndpoint()}; std::vector<uint8_t> query{7};
    CHECK(discovery.start(loopback(),targets,query,0,1,[&](IPv4Endpoint,const std::vector<uint8_t>& bytes){CHECK_EQ(bytes,std::vector<uint8_t>({9,8})); ++count; discovery.cancel();},options));
    for(int i=0;i<100&&count==0;++i){host.pump(); discovery.pump(0.01); std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    CHECK_EQ(count,1); CHECK(!discovery.active());
    CHECK(discovery.start(loopback(),targets,query,1,0.1,[&](IPv4Endpoint,const std::vector<uint8_t>&){++count;},options));
    discovery.pump(1.2); CHECK(!discovery.active()); CHECK_EQ(count,1);
}

// ---- Added with the implementation: native-contract cases not covered above ----
TEST_CASE(ip_endpoint_native_handshake_address_and_zero_on_failure) {
    auto a = IPv4Endpoint::resolve("TCP_IP:127.0.0.1:9899");
    CHECK(a.has_value()); if (a) { CHECK_EQ(a->address, 0x7f000001u); CHECK_EQ(a->port, 9899); }
    auto b = IPv4Endpoint::resolve("TCP_IP:127.0.0.1:9899", 1234); // explicit numeric Lua port wins
    CHECK(b.has_value()); if (b) CHECK_EQ(b->port, 1234);
    auto c = IPv4Endpoint::resolve("10.1.2.3", 7); // no prefix, no text port
    CHECK(c.has_value()); if (c) { CHECK_EQ(c->address, 0x0a010203u); CHECK_EQ(c->port, 7); }
    CHECK(!IPv4Endpoint::resolve("10.1.2.3"));              // no port anywhere
    CHECK(!IPv4Endpoint::resolve("TCP_IP:10.1.2.3:70000")); // bad port
    CHECK(!IPv4Endpoint::resolve("TCP_IP:10.1.2.3:1x"));
    CHECK(!IPv4Endpoint::resolve("no-such-host.invalid:5")); // unresolved -> caller uses the zero endpoint
    CHECK(!IPv4Endpoint::parse("1.2.3.4:5", 70000));
    // The zero endpoint is a valid token that never sends.
    CHECK(IPv4Endpoint::fromToken(IPv4Endpoint{}.token()).has_value());
}
TEST_CASE(ip_token_never_collides_with_steamid64) {
    // SteamID64 layout: universe(8) | type(4) | instance(20) | account(32). Individual public = 0x0110000100000000 + id.
    for (uint64_t steam : {0x0110000100000000ull, 0x0110000100000001ull, 76561198000000000ull, 0x01100001FFFFFFFFull,
                           0x0170000000000000ull, 0x0ull, 1ull}) {
        CHECK(!IPv4Endpoint::isToken(steam));
        CHECK(!IPv4Endpoint::fromToken(steam).has_value());
    }
    // Every endpoint maps into the tagged range, and round-trips exactly.
    for (IPv4Endpoint ep : {IPv4Endpoint{0, 0}, IPv4Endpoint{0xffffffffu, 65535}, IPv4Endpoint{0x7f000001u, 1}}) {
        CHECK(IPv4Endpoint::isToken(ep.token()));
        CHECK_EQ(IPv4Endpoint::fromToken(ep.token()), std::optional<IPv4Endpoint>(ep));
    }
}
TEST_CASE(ip_udp_recv_bound_3000_and_exact_bytes) {
    UdpP2PTransport a, b;
    CHECK(a.bind(loopback())); CHECK(b.bind(loopback())); if (!a.isBound() || !b.isBound()) return;
    b.setAccepting(true);
    std::vector<size_t> sizes; std::vector<uint8_t> last;
    b.setReceiveCallback([&](uint64_t, const uint8_t* d, size_t n) { sizes.push_back(n); last.assign(d, d + n); });
    std::vector<uint8_t> exact(3000); for (size_t i = 0; i < exact.size(); ++i) exact[i] = static_cast<uint8_t>(i * 7);
    std::vector<uint8_t> tooBig(3001, 0x55), small{0, 0, 0}; // zero bytes must not be treated as terminators/prefix
    CHECK(a.send(b.localEndpoint().token(), tooBig.data(), tooBig.size(), Channel::Unreliable));
    CHECK(a.send(b.localEndpoint().token(), exact.data(), exact.size(), Channel::Unreliable));
    CHECK(a.send(b.localEndpoint().token(), small.data(), small.size(), Channel::Unreliable));
    CHECK(until(b, [&] { return sizes.size() == 2; }));
    CHECK_EQ(sizes, std::vector<size_t>({3000u, 3u}));
    CHECK_EQ(last, small);
    CHECK_EQ(b.droppedOversize(), uint64_t(1));
}
TEST_CASE(ip_udp_would_block_drops_packet_and_other_error_closes_peer) {
    UdpP2PTransport a; CHECK(a.bind(loopback())); if (!a.isBound()) return;
    UdpP2PTransport::SendResult next = UdpP2PTransport::SendResult::WouldBlock; int calls = 0;
    a.setSendOverride([&](const IPv4Endpoint&, const uint8_t*, size_t) { ++calls; return next; });
    const uint64_t peer = IPv4Endpoint{0x7f000001u, 5555}.token(); uint8_t byte = 1;
    CHECK(!a.send(peer, &byte, 1, Channel::Unreliable)); CHECK_EQ(a.droppedWouldBlock(), uint64_t(1)); CHECK_EQ(calls, 1);
    next = UdpP2PTransport::SendResult::Sent; CHECK(a.send(peer, &byte, 1, Channel::Unreliable)); // socket still usable
    // Any other send error closes the peer: its datagrams are refused until a new explicit send re-opens it.
    UdpP2PTransport b; CHECK(b.bind(loopback())); if (!b.isBound()) return;
    a.setAccepting(true); int got = 0;
    a.setReceiveCallback([&](uint64_t, const uint8_t*, size_t) { ++got; });
    const uint64_t bt = b.localEndpoint().token();
    next = UdpP2PTransport::SendResult::Error;
    CHECK(!a.send(bt, &byte, 1, Channel::Unreliable));
    CHECK(b.send(a.localEndpoint().token(), &byte, 1, Channel::Unreliable)); a.pump(); CHECK_EQ(got, 0);
    a.setSendOverride({}); CHECK(a.send(bt, &byte, 1, Channel::Unreliable));
    CHECK(b.send(a.localEndpoint().token(), &byte, 1, Channel::Unreliable)); CHECK(until(a, [&] { return got == 1; }));
}
TEST_CASE(ip_udp_unsolicited_from_unknown_endpoint_needs_accepting) {
    UdpP2PTransport a, b; CHECK(a.bind(loopback())); CHECK(b.bind(loopback())); if (!a.isBound() || !b.isBound()) return;
    int got = 0; b.setReceiveCallback([&](uint64_t, const uint8_t*, size_t) { ++got; });
    uint8_t byte = 9;
    CHECK(a.send(b.localEndpoint().token(), &byte, 1, Channel::Unreliable)); b.pump(); CHECK_EQ(got, 0); CHECK_EQ(b.droppedUnadmitted(), uint64_t(1));
    // A reply from a peer we already sent to is admitted even while not accepting (client side).
    CHECK(b.send(a.localEndpoint().token(), &byte, 1, Channel::Unreliable));
    int back = 0; a.setAccepting(true); a.setReceiveCallback([&](uint64_t, const uint8_t*, size_t) { ++back; });
    CHECK(until(a, [&] { return back == 1; }));
    CHECK(a.send(b.localEndpoint().token(), &byte, 1, Channel::Unreliable)); CHECK(until(b, [&] { return got == 1; }));
}
TEST_CASE(ip_lan_broadcast_targets_use_fixed_slash16) {
    const auto targets = LanDiscovery::broadcastTargets({0xC0A80105u, 0x0A0B0C0Du, 0xC0A80209u}, 9899);
    const std::vector<IPv4Endpoint> expected{
        {0xC0A80105u, 9899}, {0xC0A8FFFFu, 9899},   // address, then (addr & 0xFFFF0000) | 0xFFFF
        {0x0A0B0C0Du, 9899}, {0x0A0BFFFFu, 9899},
        {0xC0A80209u, 9899}};                       // same /16 as the first: broadcast not repeated
    CHECK(targets == expected);
    CHECK(LanDiscovery::broadcastTargets({}, 1).empty());
    CHECK(LanDiscovery::broadcastTargets({0x7f000001u}, 5)[1] == (IPv4Endpoint{0x7f00FFFFu, 5}));
}
TEST_CASE(ip_lan_broadcast_caller_sends_to_each_target_via_injected_sender) {
    std::vector<IPv4Endpoint> sentTo; std::vector<uint8_t> payload{1, 2, 3};
    const std::vector<IPv4Endpoint> targets{{0xC0A80105u, 9899}, {0xC0A8FFFFu, 9899}, {0x0A0BFFFFu, 9899}};
    size_t ok = LanDiscovery::sendToAll(targets, payload.data(), payload.size(),
        [&](const IPv4Endpoint& to, const uint8_t* d, size_t n) { sentTo.push_back(to); CHECK_EQ(n, size_t(3)); CHECK_EQ(d[2], 3); return to.address != 0xC0A8FFFFu; });
    CHECK_EQ(ok, size_t(2)); CHECK(sentTo == targets); // every target attempted, failures counted but not fatal
    CHECK_EQ(LanDiscovery::sendToAll(targets, payload.data(), 3, {}), size_t(0));
    const auto& locals = LanDiscovery::localInterfaceAddresses(); // cached; enumeration only reads the OS
    CHECK(LanDiscovery::localBroadcastTargets(1).size() >= locals.size());
}
TEST_CASE(ip_udp_rebind_to_own_port_is_noop_and_ports_are_exclusive) {
    UdpP2PTransport a, b; CHECK(a.bind(loopback())); if (!a.isBound()) return;
    const auto own = a.localEndpoint();
    CHECK(a.bind(own)); CHECK_EQ(a.localEndpoint(), own);   // rebinding our own port keeps the socket
    CHECK(!b.bind(own)); CHECK(!b.isBound());               // exclusive: nobody else can take it
}
