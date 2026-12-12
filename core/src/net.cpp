#include "ids/net.h"
#include <chrono>
#include <cstring>
#include <algorithm>
#include <cerrno>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <chrono>
using socklen_t = int;
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#define IDS_CLOSE closesocket
#define IDS_SOCK(fd) static_cast<SOCKET>(fd)
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define IDS_CLOSE ::close
#define IDS_SOCK(fd) static_cast<int>(fd)
#ifndef MSG_NOSIGNAL   // macOS: no MSG_NOSIGNAL; SO_NOSIGPIPE is set on every socket instead (setNonBlocking)
#define MSG_NOSIGNAL 0
#endif
#endif

namespace ids {

UdpSocket::UdpSocket() {
#ifdef _WIN32
    static bool init = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }();
    (void)init;
#endif
}
UdpSocket::~UdpSocket() { close(); }

void UdpSocket::close() { if (fd_ >= 0) { IDS_CLOSE(IDS_SOCK(fd_)); fd_ = -1; } }

static void setNonBlocking(long long fd) {
#ifdef _WIN32
    u_long m = 1; ioctlsocket(static_cast<SOCKET>(fd), FIONBIO, &m);
#else
    fcntl(static_cast<int>(fd), F_SETFL, fcntl(static_cast<int>(fd), F_GETFL, 0) | O_NONBLOCK);
#ifdef SO_NOSIGPIPE   // a peer that went away must not kill the program with SIGPIPE
    int one = 1;
    setsockopt(static_cast<int>(fd), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
#endif
}

bool UdpSocket::open() {
    close();
    fd_ = static_cast<long long>(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (fd_ < 0) return false;
    int yes = 1;
    setsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof yes);
    // JSON replies (join/info) can exceed 9 KB. macOS limits a UDP datagram to the socket's send
    // buffer, which defaults to 9216 bytes there, so a larger reply was silently never sent.
    // 64 KB covers the largest UDP datagram on every platform.
    int buf = 65536;
    setsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buf), sizeof buf);
    setsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buf), sizeof buf);
    setNonBlocking(fd_);
#ifdef _WIN32
    // Windows reports an ICMP "port unreachable" from an earlier send as WSAECONNRESET on the next
    // recvfrom; turn that off so polling an offline station does not disturb the socket.
    BOOL off = FALSE; DWORD ret = 0;
    WSAIoctl(IDS_SOCK(fd_), SIO_UDP_CONNRESET, &off, sizeof off, nullptr, 0, &ret, nullptr, nullptr);
#endif
    return true;
}

bool UdpSocket::bind(int port) {
    if (!open()) return false;
    int yes = 1;
    setsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof yes);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(static_cast<unsigned short>(port)); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(IDS_SOCK(fd_), reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) { close(); return false; }
    return true;
}

bool UdpSocket::sendTo(const std::string& host, int port, const void* data, std::size_t len) {
    if (fd_ < 0) return false;
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(static_cast<unsigned short>(port));
    if (inet_pton(AF_INET, host.c_str(), &a.sin_addr) != 1) return false;
    return ::sendto(IDS_SOCK(fd_), static_cast<const char*>(data), static_cast<int>(len), 0, reinterpret_cast<sockaddr*>(&a), sizeof a) == static_cast<int>(len);
}

int UdpSocket::receive(void* buf, std::size_t cap, std::string* fromHost, int* fromPort) {
    if (fd_ < 0) return 0;
    sockaddr_in a{}; socklen_t al = sizeof a;
    int n = static_cast<int>(::recvfrom(IDS_SOCK(fd_), static_cast<char*>(buf), static_cast<int>(cap), 0, reinterpret_cast<sockaddr*>(&a), &al));
    if (n <= 0) return 0;
    if (fromHost) { char h[64]; inet_ntop(AF_INET, &a.sin_addr, h, sizeof h); *fromHost = h; }
    if (fromPort) *fromPort = ntohs(a.sin_port);
    return n;
}

// ------------------------------------------------------------------ TCP

static void netInit() {
#ifdef _WIN32
    static bool init = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }();
    (void)init;
#endif
}

static bool wouldBlock() {
#ifdef _WIN32
    int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS || errno == EINTR;
#endif
}

// wait for one socket: 1 ready, 0 timeout, -1 error
static int waitFd(long long fd, bool write, int timeoutMs) {
    fd_set s; FD_ZERO(&s); FD_SET(IDS_SOCK(fd), &s);
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    int n = ::select(static_cast<int>(fd) + 1, write ? nullptr : &s, write ? &s : nullptr, nullptr, &tv);
    return n < 0 ? -1 : n;
}

TcpConnection::TcpConnection() { netInit(); }
TcpConnection::TcpConnection(long long acceptedFd) : fd_(acceptedFd) {
    netInit();
    if (fd_ >= 0) {
        setNonBlocking(fd_);
        int yes = 1;
        setsockopt(IDS_SOCK(fd_), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof yes);
    }
}
TcpConnection::~TcpConnection() { close(); }
void TcpConnection::close() { if (fd_ >= 0) { IDS_CLOSE(IDS_SOCK(fd_)); fd_ = -1; } in_.clear(); bad_ = false; }

bool TcpConnection::connect(const std::string& host, int port, int timeoutMs, std::string* error) {
    close();
    addrinfo hints{}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
        if (error) *error = "cannot resolve " + host;
        return false;
    }
    fd_ = static_cast<long long>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (fd_ < 0) { freeaddrinfo(res); if (error) *error = "cannot create socket"; return false; }
    setNonBlocking(fd_);
    int rc = ::connect(IDS_SOCK(fd_), res->ai_addr, static_cast<socklen_t>(res->ai_addrlen));
    freeaddrinfo(res);
    if (rc != 0 && !wouldBlock()) { close(); if (error) *error = "connection refused by " + host + ":" + std::to_string(port); return false; }
    if (rc != 0) {
        if (waitFd(fd_, true, timeoutMs) != 1) { close(); if (error) *error = "no answer from " + host + ":" + std::to_string(port); return false; }
        int soerr = 0; socklen_t len = sizeof soerr;
        getsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soerr), &len);
        if (soerr != 0) { close(); if (error) *error = "connection refused by " + host + ":" + std::to_string(port); return false; }
    }
    int yes = 1;
    setsockopt(IDS_SOCK(fd_), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof yes);
    peer = host + ":" + std::to_string(port);
    return true;
}

bool TcpConnection::sendFrame(const std::string& payload, int timeoutMs) {
    if (fd_ < 0 || payload.size() > kMaxFrame) return false;
    std::string buf(4, '\0');
    std::uint32_t n = static_cast<std::uint32_t>(payload.size());
    for (int i = 0; i < 4; ++i) buf[i] = static_cast<char>((n >> (24 - 8 * i)) & 0xff);
    buf += payload;
    std::size_t off = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (off < buf.size()) {
#ifdef _WIN32
        int k = ::send(IDS_SOCK(fd_), buf.data() + off, static_cast<int>(std::min<std::size_t>(buf.size() - off, 1 << 20)), 0);
#else
        long k = ::send(IDS_SOCK(fd_), buf.data() + off, std::min<std::size_t>(buf.size() - off, 1 << 20), MSG_NOSIGNAL);
#endif
        if (k > 0) { off += static_cast<std::size_t>(k); continue; }
        if (k < 0 && !wouldBlock()) { bad_ = true; return false; }
        int left = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count());
        if (left <= 0 || waitFd(fd_, true, left) != 1) { bad_ = true; return false; }
    }
    return true;
}

bool TcpConnection::pump() {
    if (fd_ < 0 || bad_) return false;
    char b[65536];
    for (;;) {
        long k = static_cast<long>(::recv(IDS_SOCK(fd_), b, sizeof b, 0));
        if (k > 0) { in_.append(b, static_cast<std::size_t>(k)); if (in_.size() > kMaxFrame + 4) { bad_ = true; return false; } continue; }
        if (k == 0) return false;                 // orderly close
        if (wouldBlock()) return true;
        bad_ = true; return false;
    }
}

bool TcpConnection::popFrame(std::string& out) {
    if (in_.size() < 4) return false;
    std::uint32_t n = 0;
    for (int i = 0; i < 4; ++i) n = (n << 8) | static_cast<unsigned char>(in_[static_cast<std::size_t>(i)]);
    if (n > kMaxFrame) { bad_ = true; return false; }
    if (in_.size() < 4 + static_cast<std::size_t>(n)) return false;
    out = in_.substr(4, n);
    in_.erase(0, 4 + static_cast<std::size_t>(n));
    return true;
}

int TcpConnection::recvFrame(std::string& out, int timeoutMs) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        if (popFrame(out)) return 1;
        if (bad_ || fd_ < 0) return -1;
        int left = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count());
        if (left <= 0) return 0;
        int w = waitFd(fd_, false, left);
        if (w < 0) return -1;
        if (w == 0) return 0;
        if (!pump()) { if (popFrame(out)) return 1; return -1; }
    }
}

TcpListener::TcpListener() { netInit(); }
TcpListener::~TcpListener() { close(); }
void TcpListener::close() { if (fd_ >= 0) { IDS_CLOSE(IDS_SOCK(fd_)); fd_ = -1; } }

bool TcpListener::listen(int port, const std::string& bindAddress) {
    close();
    fd_ = static_cast<long long>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (fd_ < 0) return false;
    int yes = 1;
#ifndef _WIN32
    setsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof yes);
#else
    (void)yes;
#endif
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(static_cast<unsigned short>(port));
    if (inet_pton(AF_INET, bindAddress.c_str(), &a.sin_addr) != 1) { close(); return false; }
    if (::bind(IDS_SOCK(fd_), reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || ::listen(IDS_SOCK(fd_), 16) != 0) { close(); return false; }
    setNonBlocking(fd_);
    return true;
}

long long TcpListener::accept(std::string* peer) {
    if (fd_ < 0) return -1;
    sockaddr_in a{}; socklen_t al = sizeof a;
    auto s = ::accept(IDS_SOCK(fd_), reinterpret_cast<sockaddr*>(&a), &al);
    long long fd = static_cast<long long>(s);
#ifdef _WIN32
    if (s == INVALID_SOCKET) return -1;
#else
    if (fd < 0) return -1;
#endif
    if (peer) { char h[64]; inet_ntop(AF_INET, &a.sin_addr, h, sizeof h); *peer = std::string(h) + ":" + std::to_string(ntohs(a.sin_port)); }
    return fd;
}

int waitReadable(const std::vector<long long>& fds, int timeoutMs, std::vector<bool>& ready) {
    ready.assign(fds.size(), false);
    fd_set s; FD_ZERO(&s);
    long long mx = -1;
    for (auto f : fds) if (f >= 0) { FD_SET(IDS_SOCK(f), &s); mx = std::max(mx, f); }
    if (mx < 0) return 0;
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    int n = ::select(static_cast<int>(mx) + 1, &s, nullptr, nullptr, &tv);
    if (n <= 0) return n;
    for (std::size_t i = 0; i < fds.size(); ++i) if (fds[i] >= 0 && FD_ISSET(IDS_SOCK(fds[i]), &s)) ready[i] = true;
    return n;
}

}  // namespace ids
