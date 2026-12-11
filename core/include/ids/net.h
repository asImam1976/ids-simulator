// IDS Engine - minimal non-blocking UDP sockets (Windows + POSIX) for telemetry and instructor control.
#pragma once
#include <string>
#include <cstdint>

namespace ids {

class UdpSocket {
public:
    UdpSocket();
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    bool bind(int port);                       // listen on 0.0.0.0:port (non-blocking)
    bool open();                               // unbound sender
    bool sendTo(const std::string& host, int port, const void* data, std::size_t len);
    // Returns bytes received (0 if none). Sender address returned for replies.
    int receive(void* buf, std::size_t cap, std::string* fromHost = nullptr, int* fromPort = nullptr);
    bool valid() const { return fd_ >= 0; }
    void close();

private:
    long long fd_ = -1;
};

}  // namespace ids
