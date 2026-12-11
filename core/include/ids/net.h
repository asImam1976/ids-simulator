// IDS Engine - minimal non-blocking UDP sockets (Windows + POSIX) for telemetry and instructor control.
#pragma once
#include <string>
#include <cstdint>
#include <vector>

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

// TCP stream carrying length-prefixed frames (4-byte big-endian length, then the payload). Used by the
// shared records server, where messages (trainee records, replay recordings) are too large for UDP.
class TcpConnection {
public:
    static constexpr std::size_t kMaxFrame = 64u << 20;
    TcpConnection();
    explicit TcpConnection(long long acceptedFd);
    ~TcpConnection();
    TcpConnection(const TcpConnection&) = delete;
    TcpConnection& operator=(const TcpConnection&) = delete;
    // HOST may be a name or an IPv4 address.
    bool connect(const std::string& host, int port, int timeoutMs, std::string* error = nullptr);
    bool sendFrame(const std::string& payload, int timeoutMs = 15000);
    // 1: a frame was read; 0: timed out; -1: connection closed or broken.
    int recvFrame(std::string& out, int timeoutMs);
    // Non-blocking: read whatever has arrived. Returns false if the peer closed or the stream is bad.
    bool pump();
    bool popFrame(std::string& out);   // a complete frame already received by pump()
    bool valid() const { return fd_ >= 0; }
    long long fd() const { return fd_; }
    void close();
    std::string peer;

private:
    long long fd_ = -1;
    std::string in_;
    bool bad_ = false;
};

class TcpListener {
public:
    TcpListener();
    ~TcpListener();
    bool listen(int port, const std::string& bindAddress = "0.0.0.0");
    long long accept(std::string* peer = nullptr);   // -1 if none waiting
    long long fd() const { return fd_; }
    void close();

private:
    long long fd_ = -1;
};

// Wait until any of the sockets is readable or the timeout expires; ready[i] tells which.
int waitReadable(const std::vector<long long>& fds, int timeoutMs, std::vector<bool>& ready);

}  // namespace ids
