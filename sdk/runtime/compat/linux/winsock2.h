#pragma once
// Linux: the Winsock names system link is written against, on BSD sockets. The game is given Winsock's error
// numbers, so errno is translated to them.
#include <windows.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <thread>

using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;

enum : int {
    WSA_OPERATION_ABORTED = 995,
    WSA_IO_INCOMPLETE = 996,
    WSA_IO_PENDING = 997,
    WSAEINTR = 10004,
    WSAEINVAL = 10022,
    WSAEWOULDBLOCK = 10035,
    WSAENOTSOCK = 10038,
    WSAEMSGSIZE = 10040,
    WSAESOCKTNOSUPPORT = 10044,
    WSAEAFNOSUPPORT = 10047,
    WSAEADDRINUSE = 10048,
    WSAEADDRNOTAVAIL = 10049,
    WSAENETDOWN = 10050,
    WSAENETUNREACH = 10051,
    WSAECONNRESET = 10054,
    WSAEISCONN = 10056,
    WSAENOTCONN = 10057,
    WSAETIMEDOUT = 10060,
    WSAECONNREFUSED = 10061,
    WSAEHOSTUNREACH = 10065,
    WSAHOST_NOT_FOUND = 11001,
};

inline int WSAGetLastError() {
    switch (errno) {
        case 0: return 0;
        case EINTR: return WSAEINTR;
        case EINVAL: return WSAEINVAL;
        case EAGAIN:
        case EINPROGRESS:  // a connect under way is WSAEWOULDBLOCK on Windows
        case EALREADY: return WSAEWOULDBLOCK;
        case EBADF:
        case ENOTSOCK: return WSAENOTSOCK;
        case EMSGSIZE: return WSAEMSGSIZE;
        case EAFNOSUPPORT: return WSAEAFNOSUPPORT;
        case EADDRINUSE: return WSAEADDRINUSE;
        case EADDRNOTAVAIL: return WSAEADDRNOTAVAIL;
        case ENETUNREACH: return WSAENETUNREACH;
        case ECONNREFUSED:  // a UDP send to a closed port, which Windows reports as a reset
        case EPIPE:
        case ECONNRESET: return WSAECONNRESET;
        case EISCONN: return WSAEISCONN;
        case ENOTCONN: return WSAENOTCONN;
        case ETIMEDOUT: return WSAETIMEDOUT;
        case EHOSTUNREACH: return WSAEHOSTUNREACH;
        default: return WSAENETDOWN;
    }
}

struct WSADATA {};
#define MAKEWORD(a, b) ((a) | ((b) << 8))
inline int WSAStartup(int, WSADATA*) { return 0; }
inline int closesocket(SOCKET s) { return close(s); }
inline int ioctlsocket(SOCKET s, long request, u_long* value) {
    int v = int(*value);
    int r = ioctl(s, static_cast<unsigned long>(request), &v);
    *value = u_long(v);
    return r;
}
inline void Sleep(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
// Winsock's select ignores its first argument; here it is the highest descriptor's bound
inline int xnet_select(int, fd_set* r, fd_set* w, fd_set* e, timeval* t) { return ::select(FD_SETSIZE, r, w, e, t); }
#define select(n, r, w, e, t) xnet_select(n, r, w, e, t)

// Winsock's lengths are int, the system's socklen_t
inline int getsockname(SOCKET s, sockaddr* a, int* len) {
    socklen_t n = socklen_t(*len);
    int r = ::getsockname(s, a, &n);
    *len = int(n);
    return r;
}
inline int getpeername(SOCKET s, sockaddr* a, int* len) {
    socklen_t n = socklen_t(*len);
    int r = ::getpeername(s, a, &n);
    *len = int(n);
    return r;
}
inline int getsockopt(SOCKET s, int level, int name, char* value, int* len) {
    socklen_t n = socklen_t(*len);
    int r = ::getsockopt(s, level, name, value, &n);
    *len = int(n);
    return r;
}
inline ssize_t recvfrom(SOCKET s, char* data, int size, int flags, sockaddr* a, int* len) {
    socklen_t n = len ? socklen_t(*len) : 0;
    ssize_t r = ::recvfrom(s, data, size_t(size), flags, a, len ? &n : nullptr);
    if (len) *len = int(n);
    return r;
}
inline SOCKET accept(SOCKET s, sockaddr* a, int* len) {
    socklen_t n = len ? socklen_t(*len) : 0;
    SOCKET r = ::accept(s, a, len ? &n : nullptr);
    if (len) *len = int(n);
    return r;
}
