#pragma once
// Foundry networking: UDP client/server with connection handshake, reliable-ordered and unreliable messages,
// acks/RTT, timeouts, and an in-memory lossy network for deterministic tests. No threads: call NetHost::update()
// every frame. IPv4 only. Windows (winsock) and POSIX.
//
//   NetHost server(transport, NetHost::Server);  server.listen();
//   NetHost client(transport, NetHost::Client);  client.connect({ip, port});
//   each frame: host.update(now);  NetEvent e; while (host.poll(e)) { ... }
//   host.send(peer, Channel::Reliable, bytes);   host.broadcast(Channel::Unreliable, bytes);
//
// Unreliable messages are limited to kMaxMessage bytes (one datagram). Reliable messages may be up to
// NetHost::maxMessageSize (16 MB by default): larger ones are fragmented and reassembled transparently, and a peer
// with queued data sends several packets per update within NetHost::maxSendRate bytes/second.
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace foundry::net {

constexpr size_t kMaxPacket = 1200;
constexpr size_t kMaxMessage = 1000;          // unreliable limit; also the reliable fragment size
using Bytes = std::vector<uint8_t>;

struct Address {
    uint32_t ip = 0;       // host byte order, 127.0.0.1 = 0x7F000001
    uint16_t port = 0;
    bool operator==(const Address& o) const { return ip == o.ip && port == o.port; }
    bool operator<(const Address& o) const { return ip != o.ip ? ip < o.ip : port < o.port; }
    std::string str() const;
    static bool parse(const std::string& s, Address& out);   // "127.0.0.1:7777" or "localhost:7777"
};

// ---- little-endian binary helpers for message payloads
class Writer {
public:
    Bytes data;
    void u8(uint8_t v) { data.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); }
    void f32(float v) { uint32_t b; std::memcpy(&b, &v, 4); u32(b); }
    void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); }
    void i64(int64_t v) { u64(uint64_t(v)); }
    void f64(double v) { uint64_t b; std::memcpy(&b, &v, 8); u64(b); }   // world positions (large worlds)
    void bytes(const uint8_t* p, size_t n) { data.insert(data.end(), p, p + n); }
    void str(const std::string& s) { u16(uint16_t(s.size() > 65535 ? 65535 : s.size())); data.insert(data.end(), s.begin(), s.begin() + long(s.size() > 65535 ? 65535 : s.size())); }
};
class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    explicit Reader(const Bytes& b) : p_(b.data()), n_(b.size()) {}
    bool ok() const { return ok_; }
    size_t left() const { return n_ - i_; }
    uint8_t u8() { if (i_ + 1 > n_) { ok_ = false; return 0; } return p_[i_++]; }
    uint16_t u16() { uint16_t a = u8(); return uint16_t(a | (uint16_t(u8()) << 8)); }
    uint32_t u32() { uint32_t a = u16(); return a | (uint32_t(u16()) << 16); }
    float f32() { uint32_t b = u32(); float v; std::memcpy(&v, &b, 4); return v; }
    uint64_t u64() { uint64_t a = u32(); return a | (uint64_t(u32()) << 32); }
    int64_t i64() { return int64_t(u64()); }
    double f64() { uint64_t b = u64(); double v; std::memcpy(&v, &b, 8); return v; }
    const uint8_t* bytes(size_t n) { if (i_ + n > n_) { ok_ = false; return nullptr; } const uint8_t* p = p_ + i_; i_ += n; return p; }
    std::string str() { uint16_t l = u16(); if (i_ + l > n_) { ok_ = false; return {}; } std::string s(reinterpret_cast<const char*>(p_ + i_), l); i_ += l; return s; }
private:
    const uint8_t* p_; size_t n_; size_t i_ = 0; bool ok_ = true;
};

// ---- transports
class Transport {
public:
    virtual ~Transport() = default;
    virtual void send(const Address& to, const uint8_t* data, size_t n) = 0;
    virtual bool recv(Address& from, Bytes& out) = 0;     // non-blocking
    virtual Address local() const = 0;
};

// Real UDP socket (non-blocking). port 0 = pick any free port.
class UdpTransport : public Transport {
public:
    UdpTransport();
    ~UdpTransport() override;
    bool open(uint16_t port, std::string& error, bool loopbackOnly = false);
    void close();
    void send(const Address& to, const uint8_t* data, size_t n) override;
    bool recv(Address& from, Bytes& out) override;
    Address local() const override { return local_; }
private:
    intptr_t sock_ = -1;
    Address local_;
};

// In-memory network for tests: latency, jitter (causes reordering), loss, duplication; fully deterministic.
class SimNetwork {
public:
    explicit SimNetwork(uint32_t seed = 1) : rng_(seed) {}
    double now = 0;
    double latency = 0.03, jitter = 0.0;
    float loss = 0.0f, duplicate = 0.0f;
    std::unique_ptr<Transport> endpoint(Address a);
    uint64_t sent = 0, dropped = 0;
private:
    friend class SimEndpoint;
    struct Item { double at; Address from; Bytes data; };
    std::map<Address, std::deque<Item>> queues_;
    std::mt19937 rng_;
    void deliver(const Address& from, const Address& to, const uint8_t* d, size_t n);
};

// ---- reliable/unreliable message channel over datagrams (one per peer). Exposed for tests and custom protocols.
enum class Channel : uint8_t { Unreliable = 0, Reliable = 1 };
class Connection {
public:
    void queue(Channel c, const Bytes& msg);   // msg up to kMaxMessage + 1 bytes
    // Builds the next datagram body (header + messages). Always returns a packet (it doubles as keep-alive/ack).
    Bytes buildPacket(double now);
    // Processes a datagram body made by buildPacket(); delivered messages are appended in order (reliable ones exactly once).
    // `channels` (optional) receives the channel of each delivered message.
    bool onPacket(const uint8_t* d, size_t n, double now, std::vector<Bytes>& delivered, std::vector<Channel>* channels = nullptr);
    double rtt() const { return rtt_; }
    size_t pendingReliable() const { return reliableOut_.size(); }
    size_t pendingReliableBytes() const;
    // True if buildPacket() would carry messages now (unsent unreliable data, or reliable data due for (re)sending).
    bool hasDataToSend(double now) const;
    static constexpr uint16_t kReliableWindow = 1024;   // max reliable messages in flight (receiver buffers 2048)
    uint64_t packetsSent = 0, packetsReceived = 0;
private:
    struct OutMsg { uint16_t id; Bytes data; double lastSent = -1; };
    struct SentInfo { uint16_t seq = 0; bool used = false; double time = 0; std::vector<uint16_t> reliable; };
    std::deque<Bytes> unreliableOut_;
    std::deque<OutMsg> reliableOut_;
    uint16_t nextRelId_ = 0, nextDeliver_ = 0, sendSeq_ = 0, recvLatest_ = 0;
    bool anyReceived_ = false;
    bool received_[256] = {};
    SentInfo sent_[256];
    std::map<uint16_t, Bytes> relIn_;
    double rtt_ = 0.1;
};

// ---- client/server session
enum class NetEventType { Connected, Disconnected, Message };
struct NetEvent { NetEventType type; int peer; Channel channel = Channel::Reliable; Bytes data; std::string reason; };

class NetHost {
public:
    enum Role { Server, Client };
    NetHost(Transport& t, Role r, uint32_t seed = 12345) : tr_(t), role_(r), rng_(seed) {}
    int maxPeers = 16;
    double timeout = 5.0;          // seconds of silence before a peer is dropped
    double sendInterval = 1.0 / 30.0;
    double maxSendRate = 2.0 * 1024 * 1024;   // bytes/second per peer when there is a backlog
    size_t maxMessageSize = 16u << 20;        // reliable messages above this are refused (send) or dropped (receive)

    void listen() { listening_ = true; }
    void connect(const Address& server);
    void disconnect(int peer = -1);                  // -1 = everyone (client: the server)
    void update(double now);                         // pump the network
    bool poll(NetEvent& out) { if (events_.empty()) return false; out = std::move(events_.front()); events_.pop_front(); return true; }
    // Unreliable: up to kMaxMessage bytes. Reliable: up to maxMessageSize, fragmented as needed, delivered whole.
    bool send(int peer, Channel c, const Bytes& data);
    void broadcast(Channel c, const Bytes& data);
    size_t pendingBytes(int peer) const;   // reliable bytes not yet acknowledged (e.g. join-state progress)
    uint64_t bytesSent = 0, bytesReceived = 0;
    bool connected() const { return state_ == State::Connected; }   // client only
    int peerCount() const { int n = 0; for (auto& kv : peers_) n += kv.second.connected; return n; }
    std::vector<int> peers() const { std::vector<int> v; for (auto& kv : peers_) if (kv.second.connected) v.push_back(kv.first); return v; }
    double rtt(int peer) const { auto it = peers_.find(peer); return it == peers_.end() ? 0 : it->second.conn.rtt(); }
    Address addressOf(int peer) const { auto it = peers_.find(peer); return it == peers_.end() ? Address{} : it->second.addr; }

private:
    enum class State { Idle, Connecting, Connected };
    struct Peer {
        Address addr; uint32_t token = 0, salt = 0; Connection conn; double lastRecv = 0, lastSend = 0; bool connected = false;
        Bytes assembling;          // reliable fragments received so far
        bool assemblingBad = false;
        int recvSinceSend = 0;
        double tokens = 0, lastTokenTime = -1;
    };
    void handle(const Address& from, const Bytes& pkt, double now);
    void drop(int peerId, const std::string& reason, bool notifyRemote);
    Transport& tr_; Role role_; std::mt19937 rng_;
    bool listening_ = false; State state_ = State::Idle;
    Address serverAddr_; uint32_t clientSalt_ = 0; double lastConnectSend_ = -1, connectStart_ = 0;
    std::map<int, Peer> peers_; int nextPeer_ = 1;
    std::deque<NetEvent> events_;
};

} // namespace foundry::net
