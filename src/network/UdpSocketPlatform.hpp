#pragma once
// Thin Winsock/BSD socket shim private to the IPv4 transport (src/network). Not for other modules.
#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <iphlpapi.h>
#  pragma comment(lib, "ws2_32.lib")
#  pragma comment(lib, "iphlpapi.lib")
#else
#  include <arpa/inet.h>
#  include <cerrno>
#  include <fcntl.h>
#  include <ifaddrs.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <sys/ioctl.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif

namespace network::rpc::udp_platform {
#ifdef _WIN32
    using Socket = SOCKET;
    inline constexpr Socket kInvalid = INVALID_SOCKET;
    inline int lastError() { return WSAGetLastError(); }
    inline void closeSocket(Socket s) { ::closesocket(s); }
    inline bool setNonBlocking(Socket s) { u_long on = 1; return ::ioctlsocket(s, FIONBIO, &on) == 0; }
    inline bool isWouldBlock(int e) { return e == WSAEWOULDBLOCK; }
    inline bool isConnReset(int e) { return e == WSAECONNRESET; }
    inline bool isMsgSize(int e) { return e == WSAEMSGSIZE; }
    inline void ensureSocketsStarted() {
        static const int rc = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }();
        (void)rc;
    }
#else
    using Socket = int;
    inline constexpr Socket kInvalid = -1;
    inline int lastError() { return errno; }
    inline void closeSocket(Socket s) { ::close(s); }
    inline bool setNonBlocking(Socket s) { return ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL, 0) | O_NONBLOCK) == 0; }
    inline bool isWouldBlock(int e) { return e == EWOULDBLOCK || e == EAGAIN; }
    inline bool isConnReset(int e) { return e == ECONNREFUSED || e == ECONNRESET; }
    inline bool isMsgSize(int e) { return e == EMSGSIZE; }
    inline void ensureSocketsStarted() {}
#endif
}
