# Empire at War on Foundry

Goal: a replacement engine for *Star Wars: Empire at War* / *Forces of Corruption* that runs the game's own data
(the player's installed copy plus mods such as Thrawn's Revenge) with modern rendering, multithreading and
memory headroom. Nothing from the game is included in this repository; every tool reads an existing install.

## What exists today (milestone 1: data layer + model viewer)

| Piece | Where | Status |
|---|---|---|
| MEG archives (v1 as shipped by EaW/FoC; v2/v3 unencrypted), reader + packer | `engine/eaw/Meg` | tested on synthesised archives |
| Layered VFS: base game, FoC, mods; `MegaFiles.xml`; loose files override MEGs | `engine/eaw/FileSystem` | tested |
| Lenient XML DOM (mismatched case, stray/unclosed tags, bare `&`, UTF-16) | `engine/eaw/Xml` | tested |
| Game object types from `GameObjectFiles.xml`, `Variant_Of_Existing_Type` inheritance, parallel parse | `engine/eaw/GameObjects` | tested |
| String tables (`MasterTextFile_*.dat`) | `engine/eaw/TextDb` | tested |
| DDS (DXT1/3/5 + uncompressed) | `engine/eaw/Dds` | tested |
| ALO models: skeleton, meshes, materials/shader params, vertex/index buffers, lights, proxies, connections | `engine/eaw/Alo` | tested on synthesised models |
| `eawinspect` CLI: mounts, ls, which, cat, extract, objects, object, text, model, **verify**, meg list/extract/pack | `tools/eawinspect.cpp` | |
| `eawviewer`: browse object types / model files, render with textures, faction colour, hardpoints, proxies | `eawviewer/main.cpp` | runs under Wine + lavapipe |
| `eaw_fixture`: writes a small synthetic data tree (and `--bulk N` for load benchmarks) | `tools/eaw_fixture.cpp` | |
| GPU instancing in Foundry (`DrawMeshInstanced`, per-instance faction colour) + viewer fleet test | `engine/render`, `engine/compat` | runs under Wine + lavapipe |

Every parser was also run against 40,000 randomly corrupted inputs under AddressSanitizer/UBSan without a crash;
corrupt files produce an error or warning, not a crash.

**Not yet verified against the real game files.** The formats were implemented from the community's documentation of
the Alamo engine, and the round trips use files written by our own writers. Assumptions that need checking on a
real install:
- ALO bone matrices: 3x4 row-major with translation in the last column, parent-relative.
- ALO vertex buffers: 144-byte layout for chunk `0x10007` (position, normal, 4 UV sets, tangent, binormal, colour,
  4 unused floats, 4 bone indices, 4 bone weights); other strides are read for position/normal/UV only.
- Handedness: the viewer maps game (x, y, z) to (x, z, y) and draws both faces. If models look mirrored, the
  "Mirror X" toggle shows the other choice; please report which is right.
- VFS priority between roots: later roots win (mod > FoC > EaW), and within a root loose files beat MEGs.

### Help wanted: run `verify` on your install
```
eawinspect --steam "C:\Program Files (x86)\Steam\steamapps" --workshop <ThrawnsRevengeWorkshopId> mounts
eawinspect --steam "C:\Program Files (x86)\Steam\steamapps" --workshop <id> verify  > verify.txt
eawinspect --steam ... --workshop <id> objects  > objects.txt
eawinspect --steam ... --workshop <id> model <some ship>.alo
```
The workshop ID is the number at the end of the mod's Steam Workshop page URL. `--steam` mounts `GameData` (EaW), then
`corruption` (FoC), then the workshop folder. For a mod in `corruption\Mods\<name>` use `--steam ... --root "<that folder>"`
instead. `verify` parses every XML, ALO, DDS and DAT the game would see and lists failures and warnings. Its output is
what moves this from "tested on synthetic files" to "tested on the game".

### Viewer
```
eawviewer.exe --steam "C:\Program Files (x86)\Steam\steamapps" --workshop <id>
eawviewer.exe --root <dir> [--object <TypeName> | --model <file.alo>] [--lang English]
```
`--fleet N` (or the "Fleet test" slider) draws N copies of the model as two opposing fleets; "GPU instancing"
switches between one draw per ship and one draw per mesh part, and the panel shows the CPU cost of each.
Left-drag orbits, mouse wheel zooms. The left panel filters object types (or raw model files); the right panel shows the
type's display name, variant chain, a few stats, the model's source (which MEG or loose file), meshes and any missing
textures. Models are scaled to fit the view; their real size is shown in the panel.
Headless check (what CI-like runs here use):
```
build/eaw_fixture fixture
VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json xvfb-run -a wine build-win/eawviewer.exe \
    --root 'Z:<abs path>/fixture' --object Fixture_Frigate --frames 30 --screenshot 'Z:<abs path>/shot.png'
```

### Measured
`eaw_fixture --bulk 1000` writes 1,000 XML files (242 MB, 100,003 object types, 4.2 M elements, a third of them
variants). `eawinspect objects`, Release build, 4-core container:

| threads | read + parse | resolve variants |
|---|---|---|
| 1 | 1.11 s | 0.05 s |
| 2 | 0.54 s | 0.04 s |
| 4 | 0.32 s | 0.04 s |

This is synthetic data, far larger than any real mod's object XML; it shows the loader scales with cores, not what
Thrawn's Revenge will measure.

**Fleet rendering** (`eawviewer --fleet N [--no-instancing]`, fixture frigate: 2 drawn mesh parts per ship, two
factions with per-ship faction colour). CPU per frame, Release build under Wine:

| ships | mode | draws/frame | draw submit | Vulkan record | CPU total |
|---|---|---|---|---|---|
| 1,000 | one draw per ship per part | 2,005 | 0.33 ms | 0.52 ms | 0.85 ms |
| 1,000 | GPU instancing | 7 | 0.06 ms | 0.01 ms | 0.07 ms |
| 5,000 | one draw per ship per part | 10,005 | 1.50 ms | 2.47 ms | 3.97 ms |
| 5,000 | GPU instancing | 7 | 0.21 ms | 0.01 ms | 0.22 ms |

Instanced, the draw count no longer grows with the fleet, and the CPU cost is copying one 80-byte record per ship.
The per-ship baseline is Foundry on Vulkan, which is already far cheaper per draw than a DirectX 9 driver, so
this table does not measure the original game. Frame times here (51-200 ms) come from the software rasteriser
(lavapipe) running on the CPU and say nothing about a real GPU.

## Why large mods run slowly, and what this engine changes

The Steam release already ships a 64-bit executable, so address space alone is not what holds big mods back. The
likely costs, to be confirmed by profiling the original with a large mod:
1. **One simulation thread.** Every unit, projectile, hardpoint and script tick runs serially. Plan: fixed-tick
   deterministic simulation on a job system (Foundry's `core/` roadmap), with systems split by data (movement,
   targeting, weapons, damage) so large fleet battles use every core.
2. **Draw-call-bound DirectX 9 rendering.** Each ship and hardpoint is its own set of draws. Foundry now has Vulkan
   GPU instancing (`DrawMeshInstanced`): identical ships, fighters in squadrons and repeated hardpoints become one
   draw per mesh part (table above). Still to do: BC textures uploaded compressed instead of expanded.
3. **Script overhead.** Galactic conquest and AI run in Lua 5.0 on the main thread. Plan: a Lua 5.x VM with the
   game's script API reimplemented, scheduled off the simulation's critical path where the API allows it.
4. **Load times.** Object XML, models and textures load serially. Already done for XML (table above); the same
   worker pool will stream models and textures.

## Roadmap to running Thrawn's Revenge
1. ~~Data layer, CLI, model viewer~~, ~~GPU instancing~~. Next: confirm formats on real files via `verify`.
2. Full Alamo material set (bump/spec/colorize/alpha/additive/scroll shaders, their parameters), BC texture upload,
   ALA animations and skinned meshes, particle systems (`0x900` chunks are detected but not rendered).
3. Maps: space and land tactical maps (`.ted`), terrain, skydomes, props.
4. Simulation core: object behaviours (the `<Behavior>` lists), hardpoints, projectiles, combat, movement and
   formations, fog of war; deterministic fixed tick, multithreaded.
5. Scripting: Lua VM + the game's script API (story/AI/galactic scripts), which large mods depend on heavily.
6. Galactic conquest, GUI, audio (SFX events, music), save games.
7. Profiling against the original on the same mod and save.
Multiplayer compatibility with the original game is not a goal.

## Layout
    engine/eaw/      Common (CRC32, paths, reader), Meg, FileSystem, Xml, GameObjects, TextDb, Dds, Alo
    tools/           eawinspect.cpp, eaw_fixture.cpp
    eawviewer/       the viewer (Windows; Dear ImGui + Foundry compat layer)
    shaders/eaw/     viewer mesh shaders, single and instanced (GLSL 330, ported to SPIR-V by tools/shaders.py)
    tests/           eaw_tests.cpp (+ ctest runs eaw_fixture and eawinspect end to end)
The data layer is plain C++20 with no platform code, so it builds and tests natively as well as for Windows.
