# Architecture

## Platform and graphics policy
Windows x64 only, cross-compiled with MinGW (`cmake/mingw-toolchain.cmake`, `cmake/mingw-gcc-toolchain.cmake`). Linux users run
the .exe under Wine/Proton, which forwards Vulkan to the native driver. **Vulkan 1.3 is the only graphics API**: there is no
OpenGL backend and no abstraction layer over graphics APIs. A machine without a Vulkan 1.3 driver gets a clear error at
`InitWindow` (the renderer loads `vulkan-1.dll` at runtime). Requirements: dynamic rendering and synchronization2 (core in 1.3).

## Goals
Lightweight, fast, good lighting, Vulkan only.

## Layers (as built)
    platform/   Win32 window, input, gamepads (XInput), monitors, clipboard
    rhi/vulkan/ Vulkan 1.3 context: instance, device, swapchain, MSAA, frame sync, buffers/images
    render/     Renderer: ordered command list, pipeline cache, shaders, textures, render targets, GPU meshes,
                sun shadow map, lights
    compat/     raylib-compatible API (math, window, input, 3D/2D drawing, shaders, textures, fonts, audio)
    ui/         Dear ImGui backend (rlImGui-compatible entry points)
    scene/      text scene format, command interpreter, OBJ and glTF 2.0 import, scene renderer
    editor/     live scene editor; tools/fscene.cpp is its command-line twin

## Rendering
- Vulkan 1.3: dynamic rendering, synchronization2, push constants, dynamic uniform buffers; no render passes or framebuffers.
- GLSL -> SPIR-V at build time (`tools/compile_shaders.sh`, `tools/shaders.py`).
- Forward lighting: sun + hemisphere ambient + 8 point lights, Blinn-Phong, ACES tone mapping, sRGB output, sun shadow map with PCF.
- 4x MSAA on the window pass; render targets are single-sampled.

## Physics
Rigid bodies, sphere/box/capsule/convex/mesh colliders, fixed timestep, sleeping.
Jolt behind `physics::World` so it can be replaced.

## Performance
Archetype ECS, work-stealing jobs, multithreaded command recording,
GPU-driven indirect draws, frame arenas, bindless textures. Profile with Tracy.

## raylib porting strategy
1. `compat/` mirrors raylib's function names and types so most game code compiles unchanged.
2. Immediate-mode draws are batched into the renderer per frame.
3. Replace compat calls with native ECS/renderer APIs where it pays off (lighting, physics).

## Roadmap
Next: real-GPU testing and profiling; cascaded and point-light shadows; PBR materials; the remaining raylib gaps listed below
(mostly window niceties); physics (Gunsmith3D has its own simulation, so the engine only needs collision queries).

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
- Gamepads are XInput (up to four Xbox-layout pads; under Proton, Steam Input/SDL present other controllers this way).
  `SetGamepadMappings` is accepted and ignored, `GetGamepadName` is generic, and a vibration `duration` of 0 lasts
  until the next call. The XInput DLL is loaded at run time, so a machine without it simply has no pads.
- Fullscreen is a borderless window over the monitor, not an exclusive video mode.
- `BeginTextureMode` must be called between `BeginDrawing` and `EndDrawing` (the renderer records per frame).
- `UpdateMeshBuffer` works on dynamic, non-indexed meshes (what the game uses); static meshes are immutable.
- Only `texture0` is bound for custom shaders. `FLAG_MSAA_4X_HINT` gives 4x MSAA on the window pass (render targets are single-sampled).
- Audio: with `-DFOUNDRY_RAYLIB_DIR=<raylib/src>` the engine builds raylib's own `raudio.c` (the whole audio API).
  Without it, a native WinMM backend (`compat/audio_winmm.cpp`, `FOUNDRY_NATIVE_AUDIO`) provides the device and
  `AudioStream` calls (push and callback streams, resampling, volume/pitch/pan, processors) plus the extension
  `GetAudioStreamQueuedFrames`; `Sound`, `Wave` and `Music` still need raudio. Set `FOUNDRY_AUDIO_CAPTURE=<file.wav>`
  to mix into a file in real time instead of a sound card (how `compat_tests` checks the mixer under Wine).

## Measured performance (CPU cost of submitting a draw; GPU time not included)
`examples/bench_drawmesh.cpp`, Release build, per `DrawMesh` call (Wine, lavapipe):

| Mesh | Custom shader, resident | Custom shader, re-sent each draw | Built-in lit, resident | Built-in lit, not resident |
|---|---|---|---|---|
| 256 tris | 0.3 µs | 6.0 µs | 0.1 µs | 14.6 µs |
| 2,048 tris | 0.3 µs | 88 µs | 0.1 µs | 119 µs |
| 20,000 tris | 0.6 µs | 989 µs | 0.2 µs | 1,217 µs |

Resident meshes cost the same regardless of size (one command plus a uniform snapshot or an 80-byte instance record); GPU
time is separate and was only measured on a software rasteriser, so it says nothing about real GPUs.

Built-in lit drawing of a resident mesh (`UploadMesh`, which `GenMesh*` does for you) goes through `Renderer::drawLitMesh`:
the vertex shader (`litmesh.vert`) applies a per-instance model matrix and tint, and the sun shadow pass uses
`shadow_inst.vert`. `DrawMeshInstanced` sends many transforms in one draw. A mesh without normals, or a material with a lit
texture (whose UVs the CPU path box-projects in world space), still takes the CPU-transformed path.
`examples/instancing_demo.cpp` draws the same field both ways side by side; at 1,600 objects submission costs 77 µs a frame
instanced against 33 ms CPU-transformed.

## Models (glTF 2.0)
`engine/scene/Gltf.{hpp,cpp}` loads `.gltf` (external, embedded or data-URI buffers) and `.glb` with cgltf
(`third_party/cgltf`, MIT). It is pure C++ (no renderer), so it is tested natively by `tests/gltf_tests.cpp`, which also
summarises any model files given on its command line. Loaded: the node tree (names, parents, local TRS or matrix), triangle
primitives (triangles, strips and fans; positions, normals, TEXCOORD_0, COLOR_0, any index type), materials (base colour
factor and texture, metallic/roughness factors, emissive, double-sided, alpha mode), images and TRS animations (linear,
step; cubic spline uses the key values). Not loaded: skins, morph targets, cameras, lights, other UV sets, extensions.

The compat layer offers two ways to draw them, both on the GPU-instanced lit path:
- raylib's `LoadModel` / `DrawModel(Ex)` / `UnloadModel` (also OBJ): node transforms are baked into the meshes, one mesh
  per primitive, so the result is a plain raylib `Model`.
- Foundry's `NodeModel` (`LoadNodeModel`): the node tree stays, and nodes can be posed (`SetNodeTransform`,
  `SetNodeVisible`, `ApplyNodeModelAnimation`) between draws; `GetNodeWorldTransform` gives attachment points.
  `DrawNodeModelInstanced` draws many copies in one pose with one instanced draw per primitive. Single-sided materials are
  back-face culled; double-sided ones are not.

Colours: glTF factors and vertex colours are linear, the renderer's are sRGB-encoded, so they are converted on load.
`examples/model_demo.cpp` draws a carrier and posed and parked fighters from glTF files.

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
