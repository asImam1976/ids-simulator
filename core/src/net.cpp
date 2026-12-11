#include "ids/net.h"
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using socklen_t = int;
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#define IDS_CLOSE closesocket
#define IDS_SOCK(fd) static_cast<SOCKET>(fd)
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define IDS_CLOSE ::close
#define IDS_SOCK(fd) static_cast<int>(fd)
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
#endif
}

bool UdpSocket::open() {
    close();
    fd_ = static_cast<long long>(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (fd_ < 0) return false;
    int yes = 1;
    setsockopt(IDS_SOCK(fd_), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof yes);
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

}  // namespace ids
