# Porting a raylib program

1. Replace `#include "raylib.h"` / `"raymath.h"` with `#include "compat/raylib.hpp"` and add `using namespace foundry::compat;`.
2. Build with the Windows toolchain (see ARCHITECTURE.md). Shaders the program loads must be ported once (see "Shaders").
3. Measure what is still missing:

```python
import re, glob, collections
G = "<game repo>/"
hdr = open(G + "third_party/raylib/src/raylib.h").read()
api = set(re.findall(r'RLAPI\s+[\w\s\*]+?\b(\w+)\(', hdr))
use = collections.Counter()
for f in glob.glob(G + "src/**/*.[ch]pp", recursive=True):
    for n in re.findall(r'\b(\w+)\s*\(', open(f, errors="ignore").read()):
        if n in api: use[n] += 1
mine = set(re.findall(r'\b(\w+)\s*\(', open("engine/compat/raylib.hpp").read() + open("engine/compat/raymath.hpp").read()))
print({n: c for n, c in use.items() if n not in mine})
```

Demos that exercise the layer: `examples/raylib_demo.cpp` (built-in lighting), `examples/gunsmith_shader_demo.cpp`
(the game's own four shaders driven exactly as the game does).

## Building Gunsmith3D on Foundry (no game source changes)
```
cmake -S port/gunsmith3d -B build-gunsmith -DGAME_DIR=<Gunsmith3D repo> \
      -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-gcc-toolchain.cmake \
      -DFOUNDRY_RAYLIB_DIR=<Gunsmith3D repo>/third_party/raylib/src
cmake --build build-gunsmith -j
```
`port/gunsmith3d/CMakeLists.txt` mirrors the game's own build (same generated `version.hpp` and `changelog.inc`), links
`foundry_imgui foundry_compat` instead of raylib, and puts `port/gunsmith3d/shim/{raylib,raymath,rlgl,rlImGui}.h` on the
include path. Shaders: run `tools/shaders.py extract <game>/src` then `build` whenever the game's GLSL changes.
Run from a folder containing the game's `assets/` (copy it), e.g. `gunsmith3d.exe --preset blowback --frames 60 --shot out.png`.

## Parity check against the original build
The game can be built twice: against raylib (OpenGL 3.3) and against Foundry (Vulkan). Running both with the game's own
fixed-timestep screenshot mode (`--frames 50 --shot x.png`) gives comparable images. Measured on the software renderers
available in CI (Wine + Mesa llvmpipe for both; 1440x900), identical means every channel within 3/255:

| Screen | identical | notes |
|---|---|---|
| main menu | 94% | |
| test bench (firing) | 95-97% | |
| first-person range | 96-97% | |
| map editor | 96% | |
| settings | 97% | |
| career | 94-95% | customer idle animations use wall-clock time |
| pose editor | 95-96% | |
| tutorial | 94% | |

Remaining differences are antialiasing (Foundry has 4x MSAA; the OpenGL capture under Wine/llvmpipe was not multisampled)
and small rasterisation-rule differences. Bugs this comparison found and fixed: the first-person camera started pitched
because a stale pointer jump was read as a mouse delta when the cursor was captured.

## Testing under Wine on a machine with a huge environment
If `wine64` or `wineserver` dies at startup with `free(): invalid pointer` (seen in CI containers that export ~190 variables),
run it with a minimal environment: `env -i PATH=/usr/bin:/bin HOME=$HOME WINEPREFIX=... DISPLAY=$DISPLAY wine64 prog.exe`.
For headless Vulkan on Linux add `VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json` (software rasteriser) and run under `xvfb-run`.
