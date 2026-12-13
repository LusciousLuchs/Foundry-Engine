#include "net/Net.hpp"
#include "net/Replication.hpp"
#include <cstdio>
#include <thread>
#include <chrono>
using namespace foundry::net;
using namespace foundry::scene;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static Bytes msg(uint32_t n) { Writer w; w.u32(n); return w.data; }
static uint32_t num(const Bytes& b) { Reader r(b); return r.u32(); }

int main() {
    // serialization
    {
        Writer w; w.u8(7); w.u16(65000); w.u32(0xDEADBEEFu); w.f32(-1.5f); w.str("hello");
        Reader r(w.data); CHECK(r.u8() == 7 && r.u16() == 65000 && r.u32() == 0xDEADBEEFu && r.f32() == -1.5f && r.str() == "hello" && r.ok());
        Reader bad(w.data.data(), 3); bad.u8(); bad.u32(); CHECK(!bad.ok());
        Address a; CHECK(Address::parse("127.0.0.1:7777", a) && a.ip == 0x7F000001 && a.port == 7777 && a.str() == "127.0.0.1:7777");
        CHECK(Address::parse("localhost:80", a) && a.ip == 0x7F000001 && !Address::parse("1.2.3:4", a) && !Address::parse("1.2.3.4:0", a) && !Address::parse("nohost", a));
    }
    // Connection over a terrible network: 30% loss, duplicates, jitter reorders; reliable messages must arrive once, in order
    {
        SimNetwork net(7); net.loss = 0.3f; net.duplicate = 0.1f; net.latency = 0.04; net.jitter = 0.06;
        Address A{1, 1}, B{2, 2};
        auto ta = net.endpoint(A), tb = net.endpoint(B);
        Connection ca, cb;
        std::vector<uint32_t> got; int unreliableGot = 0;
        for (uint32_t i = 0; i < 200; ++i) ca.queue(Channel::Reliable, msg(i));
        for (int i = 0; i < 100; ++i) ca.queue(Channel::Unreliable, msg(1000000 + uint32_t(i)));
        for (int step = 0; step < 1200; ++step) {   // 12 simulated seconds at 100 Hz
            net.now = step * 0.01;
            if (step % 3 == 0) { Bytes p = ca.buildPacket(net.now); ta->send(B, p.data(), p.size()); Bytes q = cb.buildPacket(net.now); tb->send(A, q.data(), q.size()); }
            Address f; Bytes d;
            while (tb->recv(f, d)) { std::vector<Bytes> m; cb.onPacket(d.data(), d.size(), net.now, m); for (auto& x : m) { uint32_t v = num(x); if (v >= 1000000) ++unreliableGot; else got.push_back(v); } }
            while (ta->recv(f, d)) { std::vector<Bytes> m; ca.onPacket(d.data(), d.size(), net.now, m); }
        }
        bool inOrder = got.size() == 200; for (size_t i = 0; i < got.size(); ++i) if (got[i] != i) inOrder = false;
        CHECK(inOrder);
        CHECK(ca.pendingReliable() == 0);
        CHECK(unreliableGot > 0 && unreliableGot <= 100);
        CHECK(ca.rtt() > 0.05 && ca.rtt() < 1.0);
    }
    // Session: handshake, messages both ways, full server, timeout and clean disconnect
    {
        SimNetwork net(3); net.latency = 0.02; net.loss = 0.1f;
        Address S{10, 7000}, C1{11, 1}, C2{12, 1}, C3{13, 1};
        auto ts = net.endpoint(S), t1 = net.endpoint(C1), t2 = net.endpoint(C2), t3 = net.endpoint(C3);
        NetHost server(*ts, NetHost::Server, 1); server.listen(); server.maxPeers = 2;
        NetHost c1(*t1, NetHost::Client, 2), c2(*t2, NetHost::Client, 3), c3(*t3, NetHost::Client, 4);
        c1.connect(S); c2.connect(S);
        int serverConnected = 0, serverGot = 0, c1Got = 0; std::vector<int> ids;
        bool c3Rejected = false, c2Dropped = false, serverSawDrop = false;
        auto pump = [&](double t) {
            net.now = t; server.update(t); c1.update(t); c2.update(t); c3.update(t);
            NetEvent e;
            while (server.poll(e)) {
                if (e.type == NetEventType::Connected) { ++serverConnected; ids.push_back(e.peer); server.send(e.peer, Channel::Reliable, msg(99)); }
                else if (e.type == NetEventType::Message) ++serverGot;
                else if (e.type == NetEventType::Disconnected) serverSawDrop = true;
            }
            while (c1.poll(e)) if (e.type == NetEventType::Message && num(e.data) == 99) ++c1Got;
            while (c2.poll(e)) if (e.type == NetEventType::Disconnected) c2Dropped = true;
            while (c3.poll(e)) if (e.type == NetEventType::Disconnected && e.reason == "server full") c3Rejected = true;
        };
        double t = 0;
        for (; t < 3; t += 0.01) pump(t);
        CHECK(serverConnected == 2 && c1.connected() && c2.connected() && c1Got == 1);
        c3.connect(S);
        for (; t < 6; t += 0.01) pump(t);
        CHECK(c3Rejected && !c3.connected() && server.peerCount() == 2);
        for (int i = 0; i < 20; ++i) c1.send(0, Channel::Reliable, msg(uint32_t(i)));
        for (; t < 9; t += 0.01) pump(t);
        CHECK(serverGot == 20);
        // c2 stops talking: the server drops it after the timeout; c1 stays
        server.timeout = 1.0;
        for (; t < 12; t += 0.01) { net.now = t; server.update(t); c1.update(t); NetEvent e; while (server.poll(e)) if (e.type == NetEventType::Disconnected) serverSawDrop = true; while (c1.poll(e)) {} }
        CHECK(serverSawDrop && server.peerCount() == 1 && c1.connected());
        // clean disconnect is noticed at once by the other side
        serverSawDrop = false; c1.disconnect();
        for (int i = 0; i < 50; ++i) { t += 0.01; net.now = t; server.update(t); NetEvent e; while (server.poll(e)) if (e.type == NetEventType::Disconnected) serverSawDrop = true; }
        CHECK(serverSawDrop && server.peerCount() == 0 && !c1.connected());
        (void)c2Dropped;
        // an unknown sender (no token) is ignored
        Bytes junk{3, 1, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; t1->send(S, junk.data(), junk.size());
        server.update(t + 0.1); NetEvent e; CHECK(!server.poll(e));
    }
    // connect timeout when nobody answers
    {
        SimNetwork net(1); Address S{10, 7000}, C{11, 1}; auto tc = net.endpoint(C);
        NetHost c(*tc, NetHost::Client); c.timeout = 1.0; c.connect(S);
        bool timedOut = false; NetEvent e;
        for (double t = 0; t < 2; t += 0.01) { net.now = t; c.update(t); while (c.poll(e)) if (e.type == NetEventType::Disconnected && e.reason == "connect timeout") timedOut = true; }
        CHECK(timedOut);
    }
    // Real UDP over loopback
    {
        UdpTransport us, uc; std::string err;
        bool ok = us.open(0, err, true) && uc.open(0, err, true);
        CHECK(ok);
        if (ok) {
            NetHost server(us, NetHost::Server); server.listen();
            NetHost client(uc, NetHost::Client); client.connect(us.local());
            bool got = false, srvGot = false; NetEvent e;
            auto t0 = std::chrono::steady_clock::now();
            while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 3.0 && !(got && srvGot)) {
                double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                server.update(t); client.update(t);
                while (server.poll(e)) { if (e.type == NetEventType::Connected) server.send(e.peer, Channel::Reliable, msg(4242)); if (e.type == NetEventType::Message && num(e.data) == 77) srvGot = true; }
                while (client.poll(e)) { if (e.type == NetEventType::Connected) client.send(0, Channel::Reliable, msg(77)); if (e.type == NetEventType::Message && num(e.data) == 4242) got = true; }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            CHECK(got && srvGot);
            UdpTransport busy; CHECK(!busy.open(us.local().port, err, true));   // port already taken
        }
    }
    // Replication: a simulated pile on the server appears on the client over a lossy link
    {
        auto fill = [](Scene& sc) {
            sc.exec("plane ground scale=40,1,40");
            for (int i = 0; i < 30; ++i) sc.exec("cube c" + std::to_string(i) + " pos=" + std::to_string(float(i % 5) - 2) + "," + std::to_string(1.0f + float(i / 5) * 1.2f) + ",0 body=dynamic");
        };
        Scene s, clientScene; fill(s); fill(clientScene);   // identical starting content
        ScenePhysics sim; sim.build(s);
        SimNetwork net(11); net.loss = 0.15f; net.latency = 0.05; net.jitter = 0.03;
        Address S{1, 1}, C{2, 2}; auto ts = net.endpoint(S), tc = net.endpoint(C);
        SnapshotSender sender; SnapshotReceiver recv; uint32_t tick = 0;
        double maxErrMid = 0;
        for (int step = 0; step < 60 * 10; ++step) {
            double now = step / 60.0; net.now = now;
            sim.update(1.0f / 60.0f); sim.writeBack(s);
            if (step % 3 == 0) { ++tick; for (auto& m : sender.build(s, sim, tick)) ts->send(C, m.data(), m.size()); }
            Address f; Bytes d;
            while (tc->recv(f, d)) recv.handle(d);
            recv.apply(clientScene);
            if (step == 90) for (int i = 0; i < 30; ++i) maxErrMid = std::max(maxErrMid, double(std::fabs(clientScene.find("c" + std::to_string(i))->pos.y - s.find("c" + std::to_string(i))->pos.y)));
        }
        double maxErr = 0; for (int i = 0; i < 30; ++i) { auto* a = clientScene.find("c" + std::to_string(i)); auto* b = s.find("c" + std::to_string(i)); maxErr = std::max({maxErr, double(std::fabs(a->pos.x - b->pos.x)), double(std::fabs(a->pos.y - b->pos.y)), double(std::fabs(a->pos.z - b->pos.z))}); }
        CHECK(maxErr < 0.02);               // everything comes to rest in the same place
        CHECK(maxErrMid < 2.0);             // and while moving it tracks (a few frames behind)
        CHECK(sender.build(s, sim, 1).size() >= 1);
    }
    std::printf(failures ? "%d failure(s)\n" : "net tests passed\n", failures);
    return failures;
}
