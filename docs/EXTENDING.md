# Engine systems: physics, jobs/ECS, voxels, models, audio, modules, networking

## Jolt physics (`engine/physics/JoltWorld.hpp`)
The game physics backend: Jolt 5.2 compiled with double-precision positions, behind a header that does not include Jolt.

    physics::JoltWorld w;                                     // Config: maxBodies, threads, ...
    ShapeId brick = w.createBox({0.18f, 0.18f, 0.36f});       // also sphere, capsule, cylinder, convex hull, mesh,
    ShapeId car = w.createCompound(children);                 //   and compounds of children with local transforms
    BodyId b = w.addBody({car, pos, rot, Motion::Dynamic, ...});
    w.step(1 / 60.0f);                                        // multithreaded inside
    w.position(b); w.rotation(b); w.activeBodies(list);

- Constraints: fixed, point, hinge and slider (limits, velocity/position motors), distance (min/max, spring).
- `addCharacter` / `moveCharacter`: capsule CharacterVirtual (slopes, stairs, moving platforms, pushing bodies).
- `addVehicle(body, VehicleDesc)`: wheeled vehicle on any dynamic body (suspension, engine torque curve, gearbox,
  differentials on driven axles, anti-roll bars); `setVehicleInput(forward, right, brake, handBrake)`,
  `wheelTransform` for drawing wheels.
- `applyBuoyancy(body, surfacePoint, normal, buoyancy, linDrag, angDrag, fluidVelocity, dt)` each step for boats and
  floating parts; `applyAero(body, surfaces, n)` for lift/drag plates (wings, rudders, sails).
- Raycasts report the compound child hit; sphere overlaps; contact and sensor events per step; 16 collision layers.
- `saveState` / `restoreState` for rollback, replays and join-in-progress.
- `setShape` swaps a body's shape (a brick assembly gaining or losing a part); `removeBody` also removes its vehicles.

Tests: `tests/jolt_tests.cpp` (stacking, compounds, constraints, characters, a vehicle 200 km from the origin, buoyancy,
aero). Demo: `vehicle_demo` (car lapping a course, crates floating in a pool, a glider).

## Jobs and ECS (`engine/core/Jobs.hpp`, `engine/ecs/Ecs.hpp`)
`jobs::JobSystem` wraps enkiTS: `run`, `parallelFor(n, minRange, fn(begin, end, thread))`, `wait`, `postToMain` +
`runMainQueue` for work that must happen on the main thread (GPU uploads). `ecs::Registry` is an EnTT registry with
components `Transform` (double position), `Body` (Jolt body), `Renderable` (mesh id, colour, PBR bytes) and
`StaticRenderable` (never moves: gathered once with `gatherStatic`, not every frame).

    w.step(dt); ecs::syncFromPhysics(reg, w);                 // only bodies Jolt reports as active
    ecs::gatherInstances(reg, renderOrigin, batches);         // camera-relative matrices grouped by mesh
    for (auto& b : batches) DrawMeshInstancedRaw(mesh[b.mesh], mat, b.matrices.data(), b.colors.data(), b.materials.data(), b.count());

`m0_bench` runs Polybrick's milestone M0 load (100k static bricks, 200 moving bodies) and prints per-stage timings.

## Large worlds (`engine/core/LargeWorld.hpp`)
Simulation positions are doubles. `RenderOrigin` follows the camera; everything sent to the GPU is relative to it, so
geometry stays precise kilometres from (0, 0, 0). Rebase static instance batches when the origin moves far.

## Voxels (`engine/voxel/Voxel.hpp`)
Cells of any box size (e.g. a 0.30 x 0.12 x 0.30 m brick lattice) in palette-compressed sections; a greedy mesher with
per-material colours; `VoxelWorld` generates and meshes sections on the job system around a viewer, supports edits
(`setCell`), raycasts, and enumerates modified sections for saving or networking. Demo: `voxel_demo`.

## Models and animation (`engine/scene/Gltf.hpp`, `Animation.hpp`, compat `model.cpp`)
glTF 2.0 (.glb/.gltf) with node hierarchies, materials (base colour, metallic, roughness, emissive, textures), skins and
animations (linear, step, cubic spline). The compat layer offers raylib's `LoadModel`, `DrawModel(Ex)`,
`LoadModelAnimations`, `UpdateModelAnimation` and Foundry extensions to pose nodes by hand (`FindModelNode`,
`SetModelNodeRotation`, ...) and to blend animations by time (`UpdateModelAnimationTime(model, anim, seconds, weight)`).
Rigid parts are drawn per node; skinned meshes are skinned on the CPU. Demo: `figure_demo`.

### Blender files (`engine/scene/BlendImport.hpp`)
`.blend` files load directly wherever a model can: `LoadModel("art/figures/figures.blend#A_jointed")`, scene files
(`mesh file=bricks.blend#brick_2x4`), the editor's asset list, `loadGltf`. As in Unity, Foundry does not parse .blend
itself: it runs Blender in the background to export glTF, with modifiers applied (Geometry Nodes included) and
armatures, skins and actions kept. It caches the result in `.foundry_import/` next to the .blend and re-exports only when
the .blend changes, so after the first open (about 0.5 s per part) loading costs the same as a .glb.
- `file.blend` exports every visible object. `file.blend#Name` exports one object and its children, or a collection,
  with the object's origin as the model origin.
- Units are Blender's, as with Blender's own glTF export.
- Blender 4.2 LTS or newer is found through `FOUNDRY_BLENDER`, `PATH`, or the standard install folders
  (`C:\Program Files\Blender Foundation\Blender x.y`, Steam). If Blender is missing, an earlier cached import is still used.
- Add `.foundry_import/` to a game repository's `.gitignore`.

`model_viewer <file>[#Part]` opens any .blend/.glb/.gltf/.obj with orbit, animation playback and live reload (R).
`tests/blend_tests.cpp` round-trips a rigged, animated test file (`tests/data/make_skinned_blend.py`) and checks that
parts imported from Polybrick's `bricks.blend` and `figures.blend` match its exported .glb files.

## 3D audio (`engine/compat/audio3d.hpp`, `engine/audio/Spatial.hpp`)
raylib's audio (raudio, vendored in `third_party/raudio`) plus positional voices: `SetAudioListenerCamera(cam)`,
`PlaySound3D(sound, pos)` or `PlaySound3DEx` with `Sound3DSettings`, `SetVoice3DPosition`, `UpdateAudio3D()` once a frame. Distance models
(inverse / linear / exponential), stereo pan, Doppler pitch, occlusion, a voice limit that steals the quietest voice.

## Built-in solver (`engine/physics/Physics.hpp`)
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
Reliable messages may be up to 16 MB: they are fragmented and reassembled, with a send-rate limit per peer.

`Commands.hpp` is a server-authoritative command channel: clients send intents ("place part P at L"), the server
validates and applies them and broadcasts accepted commands in one global order (so the edit stream is also the
replication stream); the sender gets accept/reject for its sequence number to confirm or roll back a prediction.
`Interest.hpp` tracks which grid cells (chunks) enter and leave each client's radius and throttles far entities.

Not yet: NAT traversal/relay, encryption, client-side prediction and lag compensation helpers, hooking networking into
the editor and modules.
