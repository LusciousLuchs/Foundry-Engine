# Polybrick on Foundry

Polybrick is Foundry's flagship test game. Its `docs/ARCHITECTURE.md` §10 lists what the engine has to provide. Below is
where each item stands in Foundry, with the place to look.

| Polybrick needs | Foundry | Where |
|---|---|---|
| Job system (enkiTS) | done | `engine/core/Jobs.hpp` |
| ECS (EnTT) | done: Transform / Body / Renderable / StaticRenderable, physics sync, instance gathering | `engine/ecs/Ecs.hpp` |
| 64-bit coordinates, camera-relative rendering | done | `engine/core/LargeWorld.hpp`, Jolt double precision |
| Profiler hooks (Tracy) | done: `FOUNDRY_ZONE`, built-in timings, Tracy with `-DFOUNDRY_TRACY_DIR` | `engine/core/Profile.hpp` |
| GPU-resident meshes on the lit path, instancing | done (72-byte instances, per-instance colour and PBR material) | `Renderer::drawMeshInstanced`, `DrawMeshInstanced*` |
| Indirect draws | not yet: instancing covers M0; GPU culling + indirect is next | |
| Chunk mesh streaming | done for voxel chunks (job-built, main-thread upload) | `engine/voxel/Voxel.hpp`, `voxel_demo` |
| Clustered lights | done: up to 1024, 16x9x24 froxels | `engine/render/Renderer.cpp` |
| Cascaded shadows | done: 2-4 cascades, texel-snapped | `SetShadowCascades` |
| PBR materials | done: GGX metallic/roughness/emissive | `SetMaterialPBR`, `ecs::pbr` |
| Water, sky, atmosphere | done: water material, procedural sky, distance + height fog | `SetMaterialWater`, `SetSky`, `SetFog` |
| Skinned meshes | done (CPU skinning) | `engine/scene/Animation.hpp`, `LoadModel` |
| glTF with skins and animation (cgltf) | done | `engine/scene/Gltf.hpp`, `figure_demo` |
| Models made in Blender | `.blend` loads directly (`bricks.blend#brick_2x4`); Blender runs headless and the export is cached | `engine/scene/BlendImport.hpp`, `model_viewer` |
| Jolt, double precision | done | `engine/physics/JoltWorld.hpp` |
| Compound colliders, constraints | done: fixed, point, hinge, slider, distance with limits and motors | `JoltWorld` |
| Wheels | done: wheeled vehicles with engine, gearbox, differentials | `addVehicle`, `vehicle_demo` |
| Character controller | done (CharacterVirtual) | `addCharacter` |
| Buoyancy, aerodynamics | done | `applyBuoyancy`, `applyAero` |
| Networking + serialization | done with Foundry's own UDP layer (see below) | `engine/net/` |
| 3D positional sound on raudio | done | `engine/compat/audio3d.hpp` |
| Windows x64 only, Proton tested | yes: MinGW builds, tested under Wine | `cmake/mingw-gcc-toolchain.cmake` |

## Milestone M0: 100k static bricks + 200 moving bodies at 60 fps
`m0_bench` (native) builds the M0 scene and times the CPU work of each frame:

    m0_bench [--bricks 100000] [--bodies 200] [--frames 600] [--per-brick-bodies]

On the development container: 0.40 ms average, 0.60 ms p95 per frame (physics 0.38 ms) with static bricks merged into
per-chunk compound bodies; setup 37 ms. One body per brick (`--per-brick-bodies`) costs about the same per frame. GPU cost
has not been measured on real hardware yet: under Wine on a software rasteriser, 37k bricks render but at well under
1 fps, which says nothing about a real GPU. `brick_demo --grid N` draws Polybrick's exported brick kit with one instanced
draw per part type.

## Networking: ENet vs Foundry's layer
Polybrick's architecture document names ENet. Foundry ships its own UDP layer instead, covering the same ground plus what
Polybrick's design calls for:
- reliable-ordered and unreliable channels, acks/RTT, timeouts (as ENet);
- fragmentation of large reliable messages (chunk data, join snapshots) up to 16 MB with per-peer rate limiting;
- a server-authoritative command channel (`Commands.hpp`) whose ordered stream is also the replication stream;
- chunk interest management (`Interest.hpp`) and body replication with interpolation (`Replication.hpp`);
- an in-memory lossy network for deterministic tests.
If Polybrick must use ENet, `NetHost` is the only class to swap; nothing above it depends on the transport. The
Polybrick document should be updated to say which one is used.

## Scale
Polybrick units: 1 stud = 0.30 m, brick height 0.36 m, plate 0.12 m. The brick and figure kits are authored in mm at
toy scale; the demos scale them by 0.30 / 8 per mm (0.0375).
