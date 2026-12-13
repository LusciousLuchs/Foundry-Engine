#include "net/Net.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#define NOUSER
#include <winsock2.h>
#include <ws2tcpip.h>
using SockLen = int;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SockLen = socklen_t;
#endif

namespace foundry::net {
namespace {
constexpr uint32_t kMagic = 0x464E4452;   // "FNDR"
enum : uint8_t { kConnect = 0, kAccept = 1, kReject = 2, kData = 3, kDisconnect = 4 };
constexpr size_t kBodyBudget = 1100;
int16_t sdiff(uint16_t a, uint16_t b) { return int16_t(uint16_t(a - b)); }
}

// ------------------------------------------------------------------ Address
std::string Address::str() const {
    char b[32]; std::snprintf(b, sizeof b, "%u.%u.%u.%u:%u", (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, port);
    return b;
}
bool Address::parse(const std::string& s, Address& out) {
    size_t c = s.rfind(':');
    if (c == std::string::npos) return false;
    std::string host = s.substr(0, c); long port = std::strtol(s.c_str() + c + 1, nullptr, 10);
    if (port < 1 || port > 65535) return false;
    uint32_t ip = 0;
    if (host == "localhost") ip = 0x7F000001;
    else {
        unsigned a, b2, c2, d; char extra;
        if (std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b2, &c2, &d, &extra) != 4 || a > 255 || b2 > 255 || c2 > 255 || d > 255) return false;
        ip = (a << 24) | (b2 << 16) | (c2 << 8) | d;
    }
    out = {ip, uint16_t(port)};
    return true;
}

// ------------------------------------------------------------------ UDP
UdpTransport::UdpTransport() {
#ifdef _WIN32
    static bool started = false;
    if (!started) { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); started = true; }
#endif
}
UdpTransport::~UdpTransport() { close(); }
void UdpTransport::close() {
    if (sock_ < 0) return;
#ifdef _WIN32
    closesocket(SOCKET(sock_));
#else
    ::close(int(sock_));
#endif
    sock_ = -1;
}
bool UdpTransport::open(uint16_t port, std::string& error, bool loopbackOnly) {
    close();
    auto s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    if (s == INVALID_SOCKET) { error = "socket() failed"; return false; }
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
#else
    if (s < 0) { error = "socket() failed"; return false; }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(loopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
    if (::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        error = "bind to port " + std::to_string(port) + " failed (in use?)";
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
        return false;
    }
    SockLen l = sizeof a; getsockname(s, reinterpret_cast<sockaddr*>(&a), &l);
    local_ = {loopbackOnly ? 0x7F000001u : ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
    sock_ = intptr_t(s);
    return true;
}
void UdpTransport::send(const Address& to, const uint8_t* data, size_t n) {
    if (sock_ < 0) return;
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(to.port); a.sin_addr.s_addr = htonl(to.ip);
    ::sendto(decltype(::socket(0, 0, 0))(sock_), reinterpret_cast<const char*>(data), int(n), 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
}
bool UdpTransport::recv(Address& from, Bytes& out) {
    if (sock_ < 0) return false;
    uint8_t buf[2048]; sockaddr_in a{}; SockLen l = sizeof a;
    int n = int(::recvfrom(decltype(::socket(0, 0, 0))(sock_), reinterpret_cast<char*>(buf), sizeof buf, 0, reinterpret_cast<sockaddr*>(&a), &l));
    if (n < 0) return false;   // would block (or a transient error such as ICMP port unreachable on Windows)
    from = {ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
    out.assign(buf, buf + n);
    return true;
}

// ------------------------------------------------------------------ simulated network
class SimEndpoint : public Transport {
public:
    SimEndpoint(SimNetwork& n, Address a) : net_(n), addr_(a) {}
    void send(const Address& to, const uint8_t* d, size_t n) override { net_.deliver(addr_, to, d, n); }
    bool recv(Address& from, Bytes& out) override {
        auto& q = net_.queues_[addr_];
        if (q.empty() || q.front().at > net_.now) return false;
        from = q.front().from; out = std::move(q.front().data); q.pop_front();
        return true;
    }
    Address local() const override { return addr_; }
private:
    SimNetwork& net_; Address addr_;
};
std::unique_ptr<Transport> SimNetwork::endpoint(Address a) { return std::make_unique<SimEndpoint>(*this, a); }
void SimNetwork::deliver(const Address& from, const Address& to, const uint8_t* d, size_t n) {
    std::uniform_real_distribution<float> U(0.0f, 1.0f);
    ++sent;
    if (U(rng_) < loss) { ++dropped; return; }
    int copies = U(rng_) < duplicate ? 2 : 1;
    for (int c = 0; c < copies; ++c) {
        double at = now + latency + (jitter > 0 ? double(U(rng_)) * jitter : 0.0);
        auto& q = queues_[to];
        Item it{at, from, Bytes(d, d + n)};
        auto pos = std::upper_bound(q.begin(), q.end(), at, [](double t, const Item& x) { return t < x.at; });
        q.insert(pos, std::move(it));
    }
}

// ------------------------------------------------------------------ Connection
void Connection::queue(Channel c, const Bytes& msg) {
    if (msg.size() > kMaxMessage + 1) return;
    if (c == Channel::Reliable) reliableOut_.push_back({nextRelId_++, msg, -1});
    else { unreliableOut_.push_back(msg); while (unreliableOut_.size() > 64) unreliableOut_.pop_front(); }
}

Bytes Connection::buildPacket(double now) {
    Writer w;
    uint16_t seq = ++sendSeq_; if (seq == 0) seq = ++sendSeq_;
    uint32_t bits = 0;
    if (anyReceived_) for (int i = 0; i < 32; ++i) { uint16_t s = uint16_t(recvLatest_ - 1 - i); if (s != 0 && received_[s % 256]) bits |= 1u << i; }
    w.u16(seq); w.u16(anyReceived_ ? recvLatest_ : 0); w.u32(bits);
    size_t countAt = w.data.size(); w.u8(0);
    int count = 0; size_t used = 0;
    SentInfo& si = sent_[seq % 256]; si = {}; si.seq = seq; si.used = true; si.time = now;
    const double resend = std::max(rtt_ * 1.5, 0.08);
    const uint16_t oldest = reliableOut_.empty() ? 0 : reliableOut_.front().id;
    for (OutMsg& m : reliableOut_) {
        if (uint16_t(m.id - oldest) >= kReliableWindow) break;
        if (m.lastSent >= 0 && now - m.lastSent < resend) continue;
        size_t need = 5 + m.data.size();
        if (used + need > kBodyBudget || count >= 255) break;
        w.u8(1); w.u16(m.id); w.u16(uint16_t(m.data.size())); w.data.insert(w.data.end(), m.data.begin(), m.data.end());
        m.lastSent = now; si.reliable.push_back(m.id); used += need; ++count;
    }
    while (!unreliableOut_.empty()) {
        const Bytes& m = unreliableOut_.front();
        size_t need = 3 + m.size();
        if (used + need > kBodyBudget || count >= 255) break;
        w.u8(0); w.u16(uint16_t(m.size())); w.data.insert(w.data.end(), m.begin(), m.end());
        used += need; ++count; unreliableOut_.pop_front();
    }
    w.data[countAt] = uint8_t(count);
    ++packetsSent;
    return w.data;
}

size_t Connection::pendingReliableBytes() const {
    size_t n = 0;
    for (const OutMsg& m : reliableOut_) n += m.data.size();
    return n;
}

bool Connection::hasDataToSend(double now) const {
    if (!unreliableOut_.empty()) return true;
    const double resend = std::max(rtt_ * 1.5, 0.08);
    const uint16_t oldest = reliableOut_.empty() ? 0 : reliableOut_.front().id;
    for (const OutMsg& m : reliableOut_) {
        if (uint16_t(m.id - oldest) >= kReliableWindow) break;
        if (m.lastSent < 0 || now - m.lastSent >= resend) return true;
    }
    return false;
}

bool Connection::onPacket(const uint8_t* d, size_t n, double now, std::vector<Bytes>& delivered, std::vector<Channel>* channels) {
    Reader r(d, n);
    uint16_t seq = r.u16(), ack = r.u16(); uint32_t bits = r.u32(); int count = r.u8();
    if (!r.ok() || seq == 0) return false;
    if (!anyReceived_) { anyReceived_ = true; recvLatest_ = seq; std::fill(std::begin(received_), std::end(received_), false); }
    else {
        int16_t df = sdiff(seq, recvLatest_);
        if (df > 0) {
            if (df >= 256) std::fill(std::begin(received_), std::end(received_), false);
            else for (int i = 1; i <= df; ++i) received_[uint16_t(recvLatest_ + i) % 256] = false;
            recvLatest_ = seq;
        } else if (df <= -256 || received_[seq % 256]) return false;   // too old, or a duplicate datagram
    }
    received_[seq % 256] = true;
    ++packetsReceived;
    // acks for our packets
    auto acked = [&](uint16_t s) {
        SentInfo& si = sent_[s % 256];
        if (!si.used || si.seq != s) return;
        double sample = now - si.time; if (sample >= 0 && sample < 5) rtt_ = rtt_ * 0.9 + sample * 0.1;
        for (uint16_t id : si.reliable) reliableOut_.erase(std::remove_if(reliableOut_.begin(), reliableOut_.end(), [&](const OutMsg& m) { return m.id == id; }), reliableOut_.end());
        si.used = false;
    };
    if (ack != 0) { acked(ack); for (int i = 0; i < 32; ++i) if (bits & (1u << i)) { uint16_t s = uint16_t(ack - 1 - i); if (s != 0) acked(s); } }
    for (int i = 0; i < count; ++i) {
        uint8_t flags = r.u8(); uint16_t id = (flags & 1) ? r.u16() : 0; uint16_t len = r.u16();
        if (!r.ok() || len > r.left()) return true;
        Bytes m(len); for (uint16_t k = 0; k < len; ++k) m[k] = r.u8();
        if (!(flags & 1)) { delivered.push_back(std::move(m)); if (channels) channels->push_back(Channel::Unreliable); continue; }
        int16_t dd = sdiff(id, nextDeliver_);
        if (dd == 0) {
            delivered.push_back(std::move(m)); ++nextDeliver_;
            if (channels) channels->push_back(Channel::Reliable);
            for (auto it = relIn_.find(nextDeliver_); it != relIn_.end(); it = relIn_.find(nextDeliver_)) {
                delivered.push_back(std::move(it->second)); relIn_.erase(it); ++nextDeliver_;
                if (channels) channels->push_back(Channel::Reliable);
            }
        } else if (dd > 0 && dd < 2048) relIn_[id] = std::move(m);
    }
    return true;
}

// ------------------------------------------------------------------ NetHost
void NetHost::connect(const Address& server) {
    role_ = Client; serverAddr_ = server; state_ = State::Connecting; clientSalt_ = uint32_t(rng_()); lastConnectSend_ = -1; connectStart_ = -1;
}

// Every message carries a 1-byte frame header: 0 = whole message, 1 = fragment (more follow), 2 = last fragment.
// Reliable delivery is ordered, so a message's fragments arrive back to back.
namespace { enum : uint8_t { kWhole = 0, kFragment = 1, kLastFragment = 2 }; }

bool NetHost::send(int peer, Channel c, const Bytes& data) {
    auto it = peers_.find(peer);
    if (it == peers_.end() || !it->second.connected) return false;
    if (data.size() <= kMaxMessage) {
        Bytes m; m.reserve(data.size() + 1); m.push_back(kWhole); m.insert(m.end(), data.begin(), data.end());
        it->second.conn.queue(c, m);
        return true;
    }
    if (c != Channel::Reliable || data.size() > maxMessageSize) return false;
    for (size_t at = 0; at < data.size(); at += kMaxMessage) {
        size_t n = std::min(kMaxMessage, data.size() - at);
        Bytes m; m.reserve(n + 1);
        m.push_back(at + n == data.size() ? kLastFragment : kFragment);
        m.insert(m.end(), data.begin() + ptrdiff_t(at), data.begin() + ptrdiff_t(at + n));
        it->second.conn.queue(c, m);
    }
    return true;
}
size_t NetHost::pendingBytes(int peer) const {
    auto it = peers_.find(peer);
    return it == peers_.end() ? 0 : it->second.conn.pendingReliableBytes();
}
void NetHost::broadcast(Channel c, const Bytes& data) { for (auto& kv : peers_) if (kv.second.connected) send(kv.first, c, data); }

void NetHost::drop(int id, const std::string& reason, bool notify) {
    auto it = peers_.find(id);
    if (it == peers_.end()) return;
    if (notify) { Writer w; w.u8(kDisconnect); w.u32(it->second.token); for (int i = 0; i < 3; ++i) tr_.send(it->second.addr, w.data.data(), w.data.size()); }
    events_.push_back({NetEventType::Disconnected, id, Channel::Reliable, {}, reason});
    peers_.erase(it);
    if (role_ == Client) state_ = State::Idle;
}
void NetHost::disconnect(int peer) {
    if (role_ == Client) {
        if (state_ == State::Connecting) { state_ = State::Idle; return; }
        drop(0, "disconnected", true);
    } else if (peer < 0) { std::vector<int> ids; for (auto& kv : peers_) ids.push_back(kv.first); for (int id : ids) drop(id, "server closed", true); }
    else drop(peer, "kicked", true);
}

void NetHost::handle(const Address& from, const Bytes& pkt, double now) {
    if (pkt.empty()) return;
    Reader r(pkt); uint8_t type = r.u8();
    if (type == kConnect && role_ == Server && listening_) {
        if (r.u32() != kMagic) return;
        uint32_t salt = r.u32(); if (!r.ok()) return;
        int id = -1;
        for (auto& kv : peers_) if (kv.second.addr == from) id = kv.first;
        if (id >= 0 && peers_[id].salt != salt) { drop(id, "reconnected", false); id = -1; }
        if (id < 0) {
            if (int(peers_.size()) >= maxPeers) { Writer w; w.u8(kReject); w.u32(kMagic); w.u32(salt); tr_.send(from, w.data.data(), w.data.size()); return; }
            id = nextPeer_++;
            Peer p; p.addr = from; p.salt = salt; p.token = uint32_t(rng_()) | 1u; p.connected = true; p.lastRecv = p.lastSend = now;
            peers_[id] = std::move(p);
            events_.push_back({NetEventType::Connected, id, Channel::Reliable, {}, {}});
        }
        Writer w; w.u8(kAccept); w.u32(kMagic); w.u32(salt); w.u32(peers_[id].token); w.u16(uint16_t(id));
        tr_.send(from, w.data.data(), w.data.size());
    } else if (type == kAccept && role_ == Client && state_ == State::Connecting && from == serverAddr_) {
        if (r.u32() != kMagic || r.u32() != clientSalt_) return;
        uint32_t token = r.u32(); if (!r.ok()) return;
        Peer p; p.addr = from; p.token = token; p.connected = true; p.lastRecv = p.lastSend = now;
        peers_[0] = std::move(p); state_ = State::Connected;
        events_.push_back({NetEventType::Connected, 0, Channel::Reliable, {}, {}});
    } else if (type == kReject && role_ == Client && state_ == State::Connecting && from == serverAddr_) {
        if (r.u32() != kMagic || r.u32() != clientSalt_) return;
        state_ = State::Idle; events_.push_back({NetEventType::Disconnected, 0, Channel::Reliable, {}, "server full"});
    } else if (type == kData || type == kDisconnect) {
        uint32_t token = r.u32(); if (!r.ok()) return;
        int id = -1;
        for (auto& kv : peers_) if (kv.second.addr == from && kv.second.token == token) id = kv.first;
        if (id < 0) return;
        Peer& p = peers_[id];
        if (type == kDisconnect) { drop(id, "disconnected by remote", false); return; }
        std::vector<Bytes> msgs;
        std::vector<Channel> chans;
        p.lastRecv = now;
        if (!p.conn.onPacket(pkt.data() + 5, pkt.size() - 5, now, msgs, &chans)) return;
        ++p.recvSinceSend;
        for (size_t i = 0; i < msgs.size(); ++i) {
            Bytes& m = msgs[i];
            if (m.empty()) continue;
            const uint8_t frame = m[0];
            if (frame == kWhole) {
                m.erase(m.begin());
                events_.push_back({NetEventType::Message, id, chans[i], std::move(m), {}});
            } else if (chans[i] == Channel::Reliable && (frame == kFragment || frame == kLastFragment)) {
                if (!p.assemblingBad) {
                    if (p.assembling.size() + m.size() - 1 > maxMessageSize) { p.assemblingBad = true; p.assembling.clear(); p.assembling.shrink_to_fit(); }
                    else p.assembling.insert(p.assembling.end(), m.begin() + 1, m.end());
                }
                if (frame == kLastFragment) {
                    if (!p.assemblingBad) events_.push_back({NetEventType::Message, id, Channel::Reliable, std::move(p.assembling), {}});
                    p.assembling = Bytes{};
                    p.assemblingBad = false;
                }
            }
        }
    }
}

void NetHost::update(double now) {
    Address from; Bytes pkt;
    while (tr_.recv(from, pkt)) { bytesReceived += pkt.size(); handle(from, pkt, now); }
    if (role_ == Client && state_ == State::Connecting) {
        if (connectStart_ < 0) connectStart_ = now;
        if (now - connectStart_ > timeout) { state_ = State::Idle; events_.push_back({NetEventType::Disconnected, 0, Channel::Reliable, {}, "connect timeout"}); }
        else if (lastConnectSend_ < 0 || now - lastConnectSend_ >= 0.25) { Writer w; w.u8(kConnect); w.u32(kMagic); w.u32(clientSalt_); tr_.send(serverAddr_, w.data.data(), w.data.size()); lastConnectSend_ = now; }
    }
    std::vector<int> timedOut;
    for (auto& kv : peers_) {
        Peer& p = kv.second;
        if (now - p.lastRecv > timeout) { timedOut.push_back(kv.first); continue; }
        // token bucket for bursts beyond the regular tick packet
        if (p.lastTokenTime < 0) p.lastTokenTime = now;
        p.tokens = std::min(p.tokens + (now - p.lastTokenTime) * maxSendRate, maxSendRate * 0.1 + double(kMaxPacket));
        p.lastTokenTime = now;
        auto sendOne = [&] {
            Writer w; w.u8(kData); w.u32(p.token);
            Bytes body = p.conn.buildPacket(now);
            w.data.insert(w.data.end(), body.begin(), body.end());
            tr_.send(p.addr, w.data.data(), w.data.size());
            bytesSent += w.data.size();
            p.tokens -= double(w.data.size());
            p.lastSend = now;
            p.recvSinceSend = 0;
        };
        // the regular packet (keep-alive + acks), or an early one when lots arrived (keeps the sender's acks fresh)
        if (now - p.lastSend >= sendInterval || p.recvSinceSend >= 16) sendOne();
        for (int burst = 0; burst < 4096 && p.tokens >= double(kMaxPacket) && p.conn.hasDataToSend(now); ++burst) sendOne();
    }
    for (int id : timedOut) drop(id, "timed out", false);
}

} // namespace foundry::net
