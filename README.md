# Foundry Engine

A lightweight C++20 game engine for 3D and 2D games. It renders only with Vulkan 1.3 and targets Windows x64; Linux and
Steam Deck run it through Wine/Proton. It has PBR lighting, Jolt physics, an editor for both 3D and 2D, and a
raylib-compatible API so raylib games can be ported over incrementally.

## Build
    cmake -B build && cmake --build build && ctest --test-dir build          # native: engine libraries + tests
    cmake -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-gcc-toolchain.cmake -DCMAKE_BUILD_TYPE=Release
    cmake --build build-win                                                  # Windows .exe (renderer, demos, editor)

Options:
- `-DFOUNDRY_BRICKS_DIR=<polybrick>/art/bricks/export` enables the brick kit tests.
- `-DFOUNDRY_TRACY_DIR=<tracy>` streams profiling zones to Tracy.
- `-DFOUNDRY_RAYLIB_DIR` switches audio to another raylib source tree instead of the vendored raudio.

## What's in it
- **Rendering:**
  - Vulkan 1.3 forward renderer with GGX PBR and per-instance materials.
  - Cascaded sun shadows, up to 1024 clustered point lights, procedural sky, fog and water.
  - GPU instancing and camera-relative rendering for large worlds.
- **Physics:** Jolt (double precision) with compounds, constraints, characters, vehicles, buoyancy and aerodynamics.
- **Runtime:** job system (enkiTS), ECS (EnTT), Tracy-compatible profiling zones, voxel chunk streaming.
- **Content:** Blender `.blend` files load directly (converted through Blender and cached); glTF with skins and
  animation, OBJ, textures, fonts.
- **Audio:** raudio with 3D positional voices.
- **Networking:** UDP with reliable/unreliable channels and fragmentation, a server-authoritative command channel,
  interest management and body replication.
- **Extensibility:** hot-reloaded C++ modules.
- **Editor:** a scene editor (GUI and command line) for 3D maps and 2D levels.

## Docs
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): layers, rendering, performance, roadmap
- [docs/EXTENDING.md](docs/EXTENDING.md): physics, jobs/ECS, voxels, models, audio, modules, networking
- [docs/EDITOR.md](docs/EDITOR.md): the scene editor
- [docs/PORTING.md](docs/PORTING.md): porting raylib games
- [docs/POLYBRICK.md](docs/POLYBRICK.md): status against the flagship game's requirements

## Status
- **Gunsmith3D** (a ~37,000-line raylib + Dear ImGui program) builds **without source changes** against Foundry
  (`port/gunsmith3d/`). It runs on Vulkan 1.3 under Wine.
- **Polybrick**, the flagship test game: every engine feature on its list exists (see docs/POLYBRICK.md), except GPU
  indirect draws.
- **Testing so far:** everything has been verified on a software Vulkan driver (llvmpipe) under Wine. Real-GPU testing
  is the next step.

Demos (Windows build):
- `lighting_demo`: sky, fog, cascades, PBR chart, water, 300 lights.
- `vehicle_demo`: car, floating crates, glider, 3D sound.
- `figure_demo`: glTF figures and skinning.
- `brick_demo`: Polybrick brick kit, instanced.
- `voxel_demo`
- `platformer_demo`: 2D.
- `raylib_demo`
- `rt_demo`: render targets.
- `model_viewer`: opens any `.blend`, `.glb`, `.gltf` or `.obj` file.
