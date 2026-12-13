# Physics, C++ modules and networking

## Physics (`engine/physics`)
A self-contained 3D rigid-body engine (no graphics): sphere, box and plane shapes; sequential-impulse solver with
warm starting, friction and restitution; box-box SAT with face clipping (stable stacking); sleeping; trigger volumes
with enter/exit events; layers/masks; raycasts and overlap queries; impulses and forces; kinematic bodies.

    foundry::physics::World w;  w.add(floorDesc);  int id = w.add(boxDesc);
    w.update(frameDt);          // fixed 1/60 s steps inside
    w.get(id)->position; w.raycast(origin, dir, 100, hit);

In scene files, any brush can be simulated: `cube crate pos=0,5,0 body=dynamic mass=2 bounce=0.3 friction=0.6`
(`body=` static | dynamic | kinematic; solid brushes without `body=` are static colliders; triggers are overlap volumes).
`ScenePhysics` (engine/scene) builds a world from a scene and writes positions/rotations back into it. In the
editor's play-test (P) dynamic bodies are simulated and pushed around by the player.
Limits: no joints/constraints yet, no capsules or convex meshes (meshes collide as their bounding box), the player is
a kinematic box that cannot stand on moving bodies.

## C++ modules (`engine/module`)
A module is a shared library with one exported function, built with any C++ compiler against two headers
(`ModuleApi.h`, `foundry_module.hpp`). See `examples/modules/spinner_module.cpp`.

    #include "foundry_module.hpp"
    struct MyMod : foundry::Module {
        void update(float dt) override { /* every frame while playing */ }
        void onEvent(const char* type, const char* a, const char* b) override { /* trigger_enter, collision, ... */ }
    };
    FOUNDRY_MODULE("mymod", MyMod)

Build it as a shared library (`add_library(mymod MODULE mymod.cpp)`, no `lib` prefix) and put the .dll in a `modules/`
folder next to `foundry_editor.exe` or next to the scene file. Modules load on start and **reload automatically when
the file changes**, so rebuild while the editor is open. Console command `modules` lists them; modules can register
their own console commands. The API (C ABI, versioned) gives: entity list/get/set/props, any scene command, impulses
and velocities, raycasts, player position, logging, time. Events: `play_start`, `play_stop`, `trigger_enter`,
`trigger_exit`, `collision`. Because the ABI is plain C, a module can also be written in anything that can export a C
function.

## Networking (`engine/net`)
UDP client/server with a handshake, reliable-ordered and unreliable channels, acks/RTT, timeouts and clean
disconnects, no threads (call `update(now)` each frame). Messages up to 1000 bytes. `Writer`/`Reader` encode payloads.

    NetHost server(udp, NetHost::Server); server.listen();
    NetHost client(udp, NetHost::Client); client.connect(addr);
    host.update(now); NetEvent e; while (host.poll(e)) {...}   // Connected, Disconnected, Message
    host.send(peer, Channel::Reliable, bytes); host.broadcast(Channel::Unreliable, bytes);

`Replication.hpp` replicates simulated bodies: the server sends transforms (unreliable, with a rolling repair of
resting bodies); the client interpolates ~100 ms in the past. `SimNetwork` is an in-memory network with latency,
jitter, loss and duplication for deterministic tests (the tests run 30% loss with reordering). Try it with two
terminals: `net_demo server 7777` and `net_demo client 127.0.0.1:7777 Name`.
Not yet: NAT traversal/relay, encryption, authority/prediction (client-side prediction and lag compensation), large
message fragmentation, hooking networking into the editor and modules.
