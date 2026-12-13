#pragma once
// Server-authoritative command channel. Clients send intents ("place part P at L", "dig cell C"); the server
// validates each one against its rules, applies it, and broadcasts the accepted command to every client in one global
// order -- so the edit stream is also the replication stream. The sender additionally gets an accept/reject result
// for its own sequence number (so it can confirm or roll back a prediction).
//
//   server: CommandServer cs(host);  per event: cs.handle(e, [&](int peer, uint16_t type, Reader& r, std::string& why) {
//               ... parse, check, apply; return true to accept (false + why to reject) });
//           cs.issue(type, payload);                        // server-originated command (AI, physics, timers)
//   client: CommandClient cc(host);  uint32_t seq = cc.send(type, payload);
//           per event: cc.handle(e, onApplied, onResult);
//
// Messages are reliable (any size; large payloads fragment). Command types are the game's own (uint16).
#include "net/Net.hpp"
#include <functional>
#include <string>

namespace foundry::net {

constexpr uint8_t kMsgCommand = 0x20, kMsgCommandResult = 0x21, kMsgCommandApplied = 0x22;

struct AppliedCommand {
    uint32_t serverSeq = 0;   // global order of applied commands (1, 2, 3, ...)
    int origin = -1;          // peer id that sent it on the server, -1 = the server itself
    uint32_t clientSeq = 0;   // the origin's own sequence number (0 for server commands)
    uint16_t type = 0;
    Bytes payload;
};

class CommandServer {
public:
    using Apply = std::function<bool(int peer, uint16_t type, Reader& payload, std::string& reason)>;
    explicit CommandServer(NetHost& host) : host_(host) {}

    // Consumes command messages (returns true for them). Accepted commands are applied by `apply` and broadcast.
    bool handle(const NetEvent& e, const Apply& apply) {
        if (e.type != NetEventType::Message || e.data.empty() || e.data[0] != kMsgCommand) return false;
        Reader r(e.data);
        r.u8();
        const uint32_t clientSeq = r.u32();
        const uint16_t type = r.u16();
        if (!r.ok()) return true;
        Reader payload(e.data.data() + 7, e.data.size() - 7);
        std::string reason;
        const bool ok = apply(e.peer, type, payload, reason);
        Writer res; res.u8(kMsgCommandResult); res.u32(clientSeq); res.u8(ok ? 1 : 0); res.str(ok ? std::string() : reason);
        host_.send(e.peer, Channel::Reliable, res.data);
        if (ok) broadcastApplied(e.peer, clientSeq, type, e.data.data() + 7, e.data.size() - 7);
        else ++rejected;
        return true;
    }
    // A command the server applied itself (already applied by the caller), sent to all clients.
    void issue(uint16_t type, const Bytes& payload) { broadcastApplied(-1, 0, type, payload.data(), payload.size()); }

    uint32_t serverSeq() const { return seq_; }
    uint64_t rejected = 0;

private:
    void broadcastApplied(int origin, uint32_t clientSeq, uint16_t type, const uint8_t* p, size_t n) {
        Writer w; w.u8(kMsgCommandApplied); w.u32(++seq_); w.u16(uint16_t(origin < 0 ? 0xffff : origin)); w.u32(clientSeq); w.u16(type);
        w.data.insert(w.data.end(), p, p + n);
        host_.broadcast(Channel::Reliable, w.data);
    }
    NetHost& host_;
    uint32_t seq_ = 0;
};

class CommandClient {
public:
    explicit CommandClient(NetHost& host) : host_(host) {}

    // Sends a command to the server (peer 0). Returns its client sequence number (0 if not connected).
    uint32_t send(uint16_t type, const Bytes& payload) {
        Writer w; w.u8(kMsgCommand); w.u32(next_); w.u16(type);
        w.data.insert(w.data.end(), payload.begin(), payload.end());
        if (!host_.send(0, Channel::Reliable, w.data)) return 0;
        ++pending_;
        return next_++;
    }

    // onApplied: every accepted command in server order (including our own, with origin == myPeerId on the server).
    // onResult: our own commands' outcome. Returns true if the event was a command message.
    bool handle(const NetEvent& e, const std::function<void(const AppliedCommand&)>& onApplied,
                const std::function<void(uint32_t clientSeq, bool accepted, const std::string& reason)>& onResult = {}) {
        if (e.type != NetEventType::Message || e.data.empty()) return false;
        Reader r(e.data);
        const uint8_t kind = r.u8();
        if (kind == kMsgCommandResult) {
            uint32_t seq = r.u32(); bool ok = r.u8() != 0; std::string why = r.str();
            if (!r.ok()) return true;
            if (pending_) --pending_;
            if (onResult) onResult(seq, ok, why);
            return true;
        }
        if (kind == kMsgCommandApplied) {
            AppliedCommand c;
            c.serverSeq = r.u32();
            uint16_t origin = r.u16();
            c.origin = origin == 0xffff ? -1 : int(origin);
            c.clientSeq = r.u32();
            c.type = r.u16();
            if (!r.ok()) return true;
            c.payload.assign(e.data.begin() + 13, e.data.end());
            if (c.serverSeq != lastApplied_ + 1) ++gaps;   // cannot happen on the reliable channel; counted for tests
            lastApplied_ = c.serverSeq;
            if (onApplied) onApplied(c);
            return true;
        }
        return false;
    }
    size_t pending() const { return pending_; }        // sent, no result yet
    uint32_t lastApplied() const { return lastApplied_; }
    // A late joiner receives a state snapshot taken at server sequence `seq`; commands up to it are already included.
    void setBaseline(uint32_t seq) { lastApplied_ = seq; }
    uint64_t gaps = 0;

private:
    NetHost& host_;
    uint32_t next_ = 1, lastApplied_ = 0;
    size_t pending_ = 0;
};

} // namespace foundry::net
