// Console networking demo (no GPU needed). Two terminals:
//   net_demo server 7777
//   net_demo client 127.0.0.1:7777 Alice
// Type a line and press Enter to chat; the server relays it to everyone. "quit" leaves.
#include "net/Net.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
using namespace foundry::net;

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage: net_demo server <port>\n       net_demo client <ip:port> [name]\n"); return 2; }
    bool server = std::string(argv[1]) == "server";
    UdpTransport tr; std::string err;
    if (!tr.open(server ? uint16_t(std::atoi(argv[2])) : 0, err)) { std::printf("error: %s\n", err.c_str()); return 1; }
    NetHost host(tr, server ? NetHost::Server : NetHost::Client);
    std::string name = argc > 3 ? argv[3] : "player";
    if (server) { host.listen(); std::printf("server listening on port %u\n", unsigned(tr.local().port)); }
    else { Address a; if (!Address::parse(argv[2], a)) { std::printf("bad address\n"); return 2; } host.connect(a); std::printf("connecting to %s ...\n", a.str().c_str()); }
    std::mutex m; std::queue<std::string> lines; std::atomic<bool> quit{false};
    std::thread([&] { std::string l; while (std::getline(std::cin, l)) { std::lock_guard<std::mutex> g(m); lines.push(l); if (l == "quit") break; } quit = true; }).detach();
    auto t0 = std::chrono::steady_clock::now();
    while (!quit) {
        double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        host.update(now);
        NetEvent e;
        while (host.poll(e)) {
            if (e.type == NetEventType::Connected) { std::printf("[net] %s connected (peer %d)\n", server ? "client" : "server", e.peer); if (!server) { Writer w; w.str(name + " joined"); host.send(0, Channel::Reliable, w.data); } }
            else if (e.type == NetEventType::Disconnected) { std::printf("[net] peer %d disconnected: %s\n", e.peer, e.reason.c_str()); if (!server) return 0; }
            else if (e.type == NetEventType::Message) {
                Reader r(e.data); std::string text = r.str();
                std::printf("%s\n", text.c_str());
                if (server) host.broadcast(Channel::Reliable, e.data);   // relay
            }
        }
        std::string l; { std::lock_guard<std::mutex> g(m); if (!lines.empty()) { l = lines.front(); lines.pop(); } }
        if (l == "quit") break;
        if (!l.empty()) { Writer w; w.str((server ? std::string("server") : name) + ": " + l); if (server) host.broadcast(Channel::Reliable, w.data); else host.send(0, Channel::Reliable, w.data); }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    host.disconnect();
    for (int i = 0; i < 5; ++i) { host.update(1e9); }
    return 0;
}
