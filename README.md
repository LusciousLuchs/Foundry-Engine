# Foundry Engine

A lightweight C++20 3D game engine for Windows with good lighting and solid-enough physics. It draws with
Vulkan 1.3, Direct3D 12, Direct3D 11 or OpenGL 3.3, whichever the PC has, so it runs on most GPUs from the last
ten years. Built so raylib games can be ported over incrementally.

## Build
    cmake -B build && cmake --build build && ctest --test-dir build

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the design and roadmap.

See [docs/EDITOR.md](docs/EDITOR.md) for the scene editor (GUI + command-line, both edit the same text scene files).

## Graphics APIs
`Renderer::init` tries Vulkan 1.3, then Direct3D 12, Direct3D 11 and OpenGL 3.3, and uses the first that starts. A game can
ask for one first with `SetGraphicsApi("d3d11")` (compat layer, before `InitWindow`) or `Renderer::setPreferredApi`; the
`FOUNDRY_GFX` environment variable (`vulkan`, `d3d12`, `d3d11`, `opengl`) overrides both for testing. All four draw the same
image: the demos and PolyBrick screenshots match Vulkan's to within a few edge pixels. See
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md#graphics-apis).

## Status
Gunsmith3D (a ~37,000-line raylib + Dear ImGui program) builds **without source changes** against Foundry (`port/gunsmith3d/`, see
[docs/PORTING.md](docs/PORTING.md)) and runs under Wine on every backend: designer, test bench, first-person range, map editor, pose
editor, career mode, settings, tutorials. Verified on software drivers only (lavapipe, llvmpipe, Wine's wined3d and vkd3d); real-GPU testing is the next step.
