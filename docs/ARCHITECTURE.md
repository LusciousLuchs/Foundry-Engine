# Architecture

## Platform and graphics policy
Windows x64 only, cross-compiled with MinGW (`cmake/mingw-toolchain.cmake`, `cmake/mingw-gcc-toolchain.cmake`). Linux users run
the .exe under Wine/Proton, which forwards Vulkan to the native driver. **Vulkan 1.3 is the only graphics API**: there is no
OpenGL backend and no abstraction layer over graphics APIs. A machine without a Vulkan 1.3 driver gets a clear error at
`InitWindow` (the renderer loads `vulkan-1.dll` at runtime). Requirements: dynamic rendering and synchronization2 (core in 1.3).

## Goals
Lightweight, fast, good lighting, Vulkan only.

## Layers (as built)
    platform/   Win32 window, input, monitors, clipboard
    rhi/vulkan/ Vulkan 1.3 context: instance, device, swapchain, MSAA, frame sync, buffers/images
    render/     Renderer: ordered command list, pipeline cache, shaders, textures, render targets, GPU meshes,
                instancing, PBR lighting, sky/fog/water, cascaded shadows, clustered point lights
    core/       jobs (enkiTS), large-world render origin, profiling zones (built-in + optional Tracy)
    ecs/        EnTT registry + Transform/Body/Renderable/StaticRenderable, physics sync, instance gathering
    physics/    Jolt backend (double precision; shapes, compounds, constraints, characters, vehicles, buoyancy, aero)
                and the small built-in solver used by the scene editor
    voxel/      palette-compressed sections, greedy mesher, job-streamed voxel world
    net/        UDP host (reliable/unreliable, fragmentation), command channel, interest grid, body replication
    audio/      3D spatialisation maths (header-only)
    compat/     raylib-compatible API (math, window, input, 3D/2D drawing, shaders, textures, fonts, audio, models
                and animation, 3D sound) plus Foundry extensions (lighting, materials, sky, fog)
    game2d/     2D game kit: sprite sheets, animation, TileMap + collision, camera follow, Map2D levels (.fmap), Mover2D (header-only)
    ui/         Dear ImGui backend (rlImGui-compatible entry points)
    scene/      text scene format, command interpreter, OBJ import, scene renderer
    editor/     live scene editor; tools/fscene.cpp is its command-line twin

## Rendering
- Vulkan 1.3: dynamic rendering, synchronization2, push constants, dynamic uniform buffers, storage buffers; no render
  passes or framebuffers.
- GLSL -> SPIR-V ahead of time (`tools/compile_shaders.sh` regenerates the committed `engine/rhi/vulkan/shaders/*.spv.h`;
  `tools/shaders.py` ports raylib GLSL 330 shaders).
- Forward lighting, one shader for immediate triangles and instanced meshes (`engine/shaders/lit.frag`, `frame.glsl`):
  - GGX / Smith / Schlick PBR. Roughness, metallic and emissive per draw (compat `Material` fields, `SetDrawMaterial`)
    or per instance (4 bytes beside the colour; `ecs::Renderable::material`, `ecs::pbr()`). Draws without a material
    use `SetDefaultMaterialPBR` (roughness 0.6, dielectric).
  - Sun + hemisphere ambient + a sky reflection term, ACES tone mapping, sRGB output.
  - Sun shadows: a fixed sphere (`SetShadowBounds`, 2048² map) by default, or 2-4 cascades fitted to the camera
    (`SetShadowCascades(4, 150)`; practical split scheme, bounding spheres, texel snapping, 4096² atlas), 3x3 PCF,
    normal-offset bias. Opaque lit geometry and instances cast; water does not.
  - Point lights: up to 1024 per frame in a storage buffer. With more than 16, the CPU bins them into a 16x9x24
    froxel grid (exponential depth slices) for the main camera and each pixel loops only over its cluster.
  - Procedural sky (`SetSky`) drawn as a fullscreen pass behind the window pass, with a sun disc and glow.
  - Exponential distance fog with optional height falloff, blending to the sky colour along the view ray (`SetFog`).
  - Water material (`SetMaterialWater` / `SetDrawMaterial(..., true)`): analytic wave normals, Fresnel sky reflection,
    alpha rising toward grazing angles.
- Instancing: `Renderer::drawMeshInstanced` (72 bytes per instance, up to ~230k per frame); `DrawMeshInstanced*` in compat.
- 4x MSAA on the window pass; render targets are single-sampled.
- Not yet: point/spot-light shadows, normal maps, image-based lighting, GPU culling, bindless textures.

## Physics
`physics::JoltWorld` (Jolt 5.2, double precision) is the game backend: see [EXTENDING.md](EXTENDING.md). The scene editor's
play mode still uses the small built-in solver (`physics::World`).

## Performance
enkiTS job system (`core/Jobs.hpp`), EnTT ECS, instanced drawing, camera-relative rendering for large worlds.
Profile with `FOUNDRY_ZONE("name")` / `FOUNDRY_FRAME_MARK()` (`core/Profile.hpp`): zones are always timed by a cheap
built-in aggregator (`prof::forEach` for an on-screen overlay), and configuring with `-DFOUNDRY_TRACY_DIR=<tracy>` also
streams them to the Tracy profiler.

Milestone M0 of Polybrick (100k static bricks + 200 moving bodies): `m0_bench` measures the CPU side: 0.40 ms per frame
average, 0.60 ms p95 (physics 0.38, ECS sync 0.02, gather 0.01) with bricks merged into per-chunk compounds; the 100k
static instances are gathered once in 8.8 ms. GPU time still has to be measured on real hardware.

## raylib porting strategy
1. `compat/` mirrors raylib's function names and types so most game code compiles unchanged.
2. Immediate-mode draws are batched into the renderer per frame.
3. Replace compat calls with native ECS/renderer APIs where it pays off (lighting, physics).

## Roadmap
Next: real-GPU testing and profiling (everything so far was verified on a software Vulkan driver under Wine); GPU culling
and indirect draws for very large instance counts; point-light shadows; normal maps and IBL; editor integration of the
Jolt/ECS runtime; the remaining raylib gaps listed below (mostly window niceties).

## Gunsmith3D coverage (measured)
Compile probe against the game's own sources (`-fsyntax-only`, raylib replaced by the compat layer through shim headers): the
~400 initial errors are down to the game's generated-file stubs only. The game is also built end to end out of tree; see
docs/PORTING.md for how to repeat both.

Implemented: math, input (incl. keypad, key queue, typed characters), timing and frame limiter, 3D/2D primitives,
`Mesh`/`Material`/`DrawMesh`/GPU-resident meshes/`UpdateMeshBuffer`, custom shaders, textures/images (PNG/JPEG/BMP/TGA via
stb_image, bilinear resize, generated images), fonts (stb_truetype atlas, UTF-8, `DrawTextEx`/`MeasureTextEx`) plus the built-in
bitmap font, render textures (`BeginTextureMode`, GL-style orientation so the game's negative-height flip works), render state
(depth mask/test, culling, blend, scissor, viewport), the rlgl matrix stack (`rlMatrixMode/LoadIdentity/Frustum/Ortho/Push/Pop/
MultMatrixf`, `rlViewport`), picking (`GetRayCollisionTriangle/Mesh`, screen<->world), window state (fullscreen/borderless as a
borderless window, size/position/min size, topmost, resizable, vsync via present mode, monitors, clipboard, file drop),
`DecompressData`, and audio (raylib's own `raudio.c` compiled from the raylib source directory).

Known differences from raylib:
- Fullscreen is a borderless window over the monitor, not an exclusive video mode.
- `BeginTextureMode` must be called between `BeginDrawing` and `EndDrawing` (the renderer records per frame).
- `UpdateMeshBuffer` works on dynamic, non-indexed meshes (what the game uses); static meshes are immutable.
- Only `texture0` is bound for custom shaders. `FLAG_MSAA_4X_HINT` gives 4x MSAA on the window pass (render targets are single-sampled).
- Audio needs `-DFOUNDRY_RAYLIB_DIR=<raylib/src>` (the engine builds `raudio.c` from there); sound output itself is untested here.

## Measured performance (CPU cost of submitting a draw; GPU time not included)
`examples/bench_drawmesh.cpp`, Release build, per `DrawMesh` call:

| Mesh | GPU-resident (custom shader) | Re-sent each draw | Built-in lit (CPU transform) |
|---|---|---|---|
| 256 tris | 0.2 µs | 6.6 µs | 8.8 µs |
| 2,048 tris | 0.3 µs | 99 µs | 69 µs |
| 20,000 tris | 0.4 µs | 1,090 µs | 654 µs |

Resident meshes cost the same regardless of size (one uniform snapshot + one command); GPU time is separate and was
only measured on a software rasteriser, so it says nothing about real GPUs.

## Dear ImGui
`engine/ui/rlImGui.{hpp,cpp}` is a Dear ImGui 1.92 backend on the renderer with the entry points the game uses from rlImGui
(`rlImGuiSetup/Begin/End/Shutdown`, `rlImGuiSetLoadFontsCallback`, `rlImGuiImageSize`, `rlImGuiImageButtonSize`). It feeds ImGui
mouse/keyboard/text from the compat layer (press and release inside one frame are both delivered), implements ImGui's
texture requests (create / partial update / destroy of the font atlas, so fonts can grow at runtime), and turns draw lists into
scissored, textured draws through raylib's default shader. Dear ImGui itself is vendored in `third_party/imgui` (MIT).
Demo: `examples/imgui_demo.cpp` (`--demo` opens ImGui's full demo window).
Not yet: mouse-cursor shape changes, clipboard, gamepad, multi-viewport.

## Shaders
The game's GLSL (`#version 330`, loose uniforms) is translated at **build time** by `tools/shaders.py` to Vulkan GLSL,
compiled to SPIR-V and embedded in `engine/render/PortedShaders.inc`. At runtime the game's own
`LoadShaderFromMemory(vs, fs)` finds the precompiled pair by hashing the two source strings: no game-code change.
`GetShaderLocation` / `SetShaderValue(V)` / `SetShaderValueMatrix` write into a CPU copy of the shader's std140 uniform
block, which is snapshotted per draw (so changing a uniform between two `DrawMesh` calls works like OpenGL).

Adding or changing a shader:
1. Put the GLSL in `shaders/<set>/<name>.vs.glsl` / `.fs.glsl` (no `.vs` = raylib's default vertex shader), byte-identical to the
   string the game passes. `tools/shaders.py extract <game/src>` copies the game's current shaders; run it again when they change.
2. `tools/shaders.py build` regenerates `PortedShaders.inc` (needs `glslangValidator`); commit the result.
Translation rules and limits: uniforms of type float/int/vec2-4/ivec2-4/mat4 and `sampler2D texture0..N` (only `texture0`
is bound so far); array uniforms use std140 16-byte strides; `gl_FragCoord` is flipped to GL's bottom-left origin; standard
uniforms `mvp matModel matNormal matView matProjection colDiffuse` are filled automatically. A shader pair that was not
precompiled fails loudly at `LoadShaderFromMemory` with instructions.

Render-state semantics follow raylib: depth test is on only inside `BeginMode3D`, back-face culling and alpha blending are
on by default, and draws execute in call order (consecutive built-in draws with the same state merge into one command).

## Editor
See [EDITOR.md](EDITOR.md). `engine/scene` (Scene model + command interpreter, pure C++),
`engine/scene/SceneRender` (draws a Scene through the compat API), `editor/` (GUI), `tools/fscene.cpp` (CLI).
