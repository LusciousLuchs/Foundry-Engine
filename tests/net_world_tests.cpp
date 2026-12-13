// Large reliable messages (fragmentation), throughput, the authoritative command channel and interest management.
#include "net/Commands.hpp"
#include "net/Interest.hpp"
#include <cstdio>
#include <set>
using namespace foundry;
using namespace foundry::net;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

struct Rig {   // server + clients on a lossy simulated network
    SimNetwork net;
    Address S{10, 7000};
    std::unique_ptr<Transport> ts;
    std::vector<std::unique_ptr<Transport>> tc;
    std::unique_ptr<NetHost> server;
    std::vector<std::unique_ptr<NetHost>> clients;
    double t = 0;
    Rig(int nClients, float loss, uint32_t seed) : net(seed) {
        net.latency = 0.04; net.jitter = 0.02; net.loss = loss; net.duplicate = 0.02f;
        ts = net.endpoint(S);
        server = std::make_unique<NetHost>(*ts, NetHost::Server, 1);
        server->listen();
        for (int i = 0; i < nClients; ++i) {
            tc.push_back(net.endpoint({uint32_t(20 + i), 1}));
            clients.push_back(std::make_unique<NetHost>(*tc.back(), NetHost::Client, uint32_t(2 + i)));
            clients.back()->connect(S);
        }
    }
    template <class FS, class FC> void step(FS onServer, FC onClient, double dt = 0.01) {
        t += dt; net.now = t;
        server->update(t);
        for (auto& c : clients) c->update(t);
        NetEvent e;
        while (server->poll(e)) onServer(e);
        for (size_t i = 0; i < clients.size(); ++i) while (clients[i]->poll(e)) onClient(int(i), e);
    }
};

int main() {
    // ---- a 2 MB reliable message through 10% loss, plus small messages around it, in order ----
    {
        Rig rig(1, 0.10f, 7);
        std::vector<int> serverPeers;
        for (int i = 0; i < 300 && serverPeers.empty(); ++i)
            rig.step([&](NetEvent& e) { if (e.type == NetEventType::Connected) serverPeers.push_back(e.peer); }, [](int, NetEvent&) {});
        CHECK(serverPeers.size() == 1);
        Bytes big(2u << 20);
        for (size_t i = 0; i < big.size(); ++i) big[i] = uint8_t((i * 2654435761u) >> 13);
        Bytes before{1, 2, 3}, after{4, 5, 6};
        CHECK(rig.server->send(serverPeers[0], Channel::Reliable, before));
        CHECK(rig.server->send(serverPeers[0], Channel::Reliable, big));
        CHECK(rig.server->send(serverPeers[0], Channel::Reliable, after));
        CHECK(!rig.server->send(serverPeers[0], Channel::Unreliable, big));   // unreliable stays single-datagram
        CHECK(rig.server->pendingBytes(serverPeers[0]) > big.size());
        std::vector<Bytes> got;
        double start = rig.t;
        while (got.size() < 3 && rig.t - start < 60)
            rig.step([](NetEvent&) {}, [&](int, NetEvent& e) { if (e.type == NetEventType::Message) { CHECK(e.channel == Channel::Reliable); got.push_back(e.data); } });
        const double took = rig.t - start;
        CHECK(got.size() == 3 && got[0] == before && got[1] == big && got[2] == after);
        CHECK(took < 8.0);   // ~2 MB/s budget with 10% loss and 40 ms latency
        std::printf("2 MB through 10%% loss in %.2f s (%.0f KB/s)\n", took, double(big.size()) / 1024.0 / took);
        // unreliable messages are flagged as such
        bool sawUnreliable = false;
        rig.server->send(serverPeers[0], Channel::Unreliable, before);
        for (int i = 0; i < 100; ++i)
            rig.step([](NetEvent&) {}, [&](int, NetEvent& e) { if (e.type == NetEventType::Message && e.channel == Channel::Unreliable) sawUnreliable = true; });
        CHECK(sawUnreliable);
    }
    // ---- command channel: validation, global order, results, server commands ----
    {
        Rig rig(3, 0.05f, 11);
        CommandServer cs(*rig.server);
        std::vector<CommandClient> cc;
        for (auto& c : rig.clients) cc.emplace_back(*c);
        std::set<uint32_t> world;                 // server state: occupied cells
        std::vector<std::set<uint32_t>> mirror(3);   // each client's replicated copy
        std::vector<std::vector<uint32_t>> order(3);
        int accepted = 0, rejected = 0;
        auto serverApply = [&](int, uint16_t type, Reader& r, std::string& why) {
            uint32_t cellId = r.u32();
            if (!r.ok() || type != 1) { why = "malformed"; return false; }
            if (world.count(cellId)) { why = "occupied"; return false; }
            world.insert(cellId);
            return true;
        };
        auto onServer = [&](NetEvent& e) { cs.handle(e, serverApply); };
        auto onClient = [&](int i, NetEvent& e) {
            cc[size_t(i)].handle(e, [&](const AppliedCommand& c) {
                Reader r(c.payload);
                uint32_t cellId = r.u32();
                if (c.type == 1) mirror[size_t(i)].insert(cellId);
                if (c.type == 2) mirror[size_t(i)].erase(cellId);
                order[size_t(i)].push_back(c.serverSeq);
            }, [&](uint32_t, bool ok, const std::string& why) {
                if (ok) ++accepted;
                else { ++rejected; CHECK(why == "occupied"); }
            });
        };
        for (int i = 0; i < 300; ++i) rig.step(onServer, onClient);
        CHECK(rig.server->peerCount() == 3);
        // every client tries to place cells 0..59; overlapping requests conflict and only the first wins
        for (uint32_t k = 0; k < 60; ++k)
            for (size_t c = 0; c < 3; ++c) { Writer w; w.u32(k + uint32_t(c) * 20); CHECK(cc[c].send(1, w.data) != 0); }
        // the server removes one cell itself
        for (int i = 0; i < 300; ++i) rig.step(onServer, onClient);
        world.erase(5);
        { Writer w; w.u32(5); cs.issue(2, w.data); }
        for (int i = 0; i < 300; ++i) rig.step(onServer, onClient);
        CHECK(world.size() == 99);                       // cells 0..99 minus 5
        CHECK(accepted == 100 && rejected == 80 && cs.rejected == 80);
        for (size_t c = 0; c < 3; ++c) {
            CHECK(mirror[c] == world);
            CHECK(order[c].size() == 101 && cc[c].gaps == 0 && cc[c].pending() == 0);
            bool increasing = true;
            for (size_t i = 0; i < order[c].size(); ++i) increasing = increasing && order[c][i] == i + 1;
            CHECK(increasing);
        }
    }
    // ---- interest management ----
    {
        InterestGrid g(10.0);
        std::map<int, std::set<CellKey>> have;
        std::vector<CellKey> enteredOrder;
        auto apply = [&](int client, CellKey k, bool entered) {
            if (entered) { CHECK(!have[client].count(k)); have[client].insert(k); if (client == 1) enteredOrder.push_back(k); }
            else { CHECK(have[client].count(k)); have[client].erase(k); }
        };
        g.setViewer(1, {5, 0, 5}, 25.0);
        g.setViewer(2, {1000.5, 0, 5}, 15.0);
        g.update(apply);
        CHECK(enteredOrder.size() > 10 && enteredOrder.front() == (CellKey{0, 0}));   // nearest first
        CHECK(have[1].size() == g.cellCount(1) && g.interested(1, CellKey{2, 2}) && !g.interested(1, CellKey{4, 0}));
        CHECK(!g.interested(2, CellKey{0, 0}) && g.interested(2, physics::DV3{1001, 0, 0}));
        CHECK(g.clientsInterestedIn(CellKey{0, 0}) == std::vector<int>{1});
        // moving: cells leave behind, enter ahead; no churn when standing still
        size_t before = have[1].size();
        g.setViewer(1, {65, 0, 5}, 25.0);
        g.update(apply);
        CHECK(have[1].size() == before && !g.interested(1, CellKey{-2, 0}) && g.interested(1, CellKey{8, 0}));
        int churn = 0;
        g.update([&](int, CellKey, bool) { ++churn; });
        CHECK(churn == 0);
        // hysteresis: stepping back and forth across a border does not flap
        g.setViewer(1, {65.4, 0, 5}, 25.0); g.update([&](int, CellKey, bool) { ++churn; });
        g.setViewer(1, {64.6, 0, 5}, 25.0); g.update([&](int, CellKey, bool) { ++churn; });
        CHECK(churn <= 4);
        // rate tiers: near every tick, mid every 3rd, far every 10th, outside never
        int near = 0, mid = 0, far = 0, outside = 0;
        g.tiers = {{10.0, 1}, {20.0, 3}, {1e30, 10}};
        for (uint32_t tick = 0; tick < 30; ++tick) {
            near += g.shouldSend(1, {66, 0, 5}, tick);
            mid += g.shouldSend(1, {80, 0, 5}, tick);
            far += g.shouldSend(1, {88, 0, 5}, tick);
            outside += g.shouldSend(1, {300, 0, 5}, tick);
        }
        CHECK(near == 30 && mid == 10 && far == 3 && outside == 0);
        g.removeViewer(2);
        CHECK(g.cellCount(2) == 0 && g.clientsInterestedIn(CellKey{100, 0}).empty());
    }
    // ---- 64-bit serialization ----
    {
        Writer w; w.f64(16000.123456789); w.i64(-1234567890123LL); w.u64(~0ull); uint8_t raw[3] = {7, 8, 9}; w.bytes(raw, 3);
        Reader r(w.data);
        CHECK(r.f64() == 16000.123456789 && r.i64() == -1234567890123LL && r.u64() == ~0ull);
        const uint8_t* p = r.bytes(3);
        CHECK(p && p[2] == 9 && r.ok() && r.left() == 0 && !r.bytes(1) && !r.ok());
    }
    if (failures) { std::printf("%d net world test(s) failed\n", failures); return 1; }
    std::printf("net world tests passed\n");
    return 0;
}
