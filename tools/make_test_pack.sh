#!/bin/sh
# Builds FoundryTest-windows.zip: the Windows .exe tests and demos, their assets, and a RUN_TESTS.bat that writes
# results\report.txt plus screenshots. Needs a configured MinGW build (see README) and, for the Polybrick asset tests
# and demos, a Polybrick checkout.
#   tools/make_test_pack.sh [build-win] [polybrick checkout] [output.zip]
set -e
cd "$(dirname "$0")/.."
BUILD=${1:-build-win}
POLY=${2:-}
OUT=${3:-FoundryTest-windows.zip}
case "$OUT" in /*) ;; *) OUT="$(pwd)/$OUT" ;; esac
TMP=$(mktemp -d)
P="$TMP/FoundryTest"
mkdir -p "$P/build/modules" "$P/results"

cmake --build "$BUILD" -j"$(nproc)"
EXES="foundry_tests game2d_tests scene_tests physics_tests net_tests net_world_tests jolt_tests jobs_ecs_tests voxel_tests
      audio_tests gltf_tests brick_tests anim_tests module_tests m0_bench triangle compat_tests audio3d_tests raylib_demo
      lighting_demo vehicle_demo figure_demo brick_demo brick_physics voxel_demo platformer_demo rt_demo foundry_editor
      bench_drawmesh net_demo"
for e in $EXES; do cp "$BUILD/$e.exe" "$P/build/"; done
cp "$BUILD/spinner_module.dll" "$P/build/"
cp "$BUILD/spinner_module.dll" "$P/build/modules/"
cp -r assets scenes models "$P/"
if [ -n "$POLY" ]; then
  mkdir -p "$P/polybrick/art/bricks" "$P/polybrick/art/figures"
  cp -r "$POLY/art/bricks/export" "$P/polybrick/art/bricks/"
  cp -r "$POLY/art/figures/export" "$P/polybrick/art/figures/"
fi

crlf() { sed 's/$/\r/' > "$1"; }

crlf "$P/RUN_TESTS.bat" <<'EOF'
@echo off
rem Foundry Engine Windows test. Double-click it, wait for "DONE", then send back results\report.txt
rem and the screenshots in the results folder.
cd /d "%~dp0"
if not exist results mkdir results
set R=results\report.txt
set BRICKS=polybrick\art\bricks\export
set FIGURES=polybrick\art\figures\export
echo Foundry test run %DATE% %TIME% > %R%
ver >> %R%
wmic cpu get name >> %R% 2>nul
wmic path win32_VideoController get name,driverversion >> %R% 2>nul
echo. >> %R%

echo [1/7] Unit tests (no GPU)...
for %%T in (foundry_tests game2d_tests scene_tests physics_tests net_tests net_world_tests jolt_tests jobs_ecs_tests voxel_tests audio_tests) do (
  echo --- %%T >> %R%
  build\%%T.exe >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
)
echo --- module_tests >> %R%
build\module_tests.exe build\spinner_module.dll >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
if exist %BRICKS% (
  echo --- gltf_tests >> %R%
  build\gltf_tests.exe %BRICKS% >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
  echo --- brick_tests >> %R%
  build\brick_tests.exe %BRICKS% >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
  echo --- anim_tests >> %R%
  build\anim_tests.exe %FIGURES%\A_jointed.glb >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
)

echo [2/7] Polybrick M0 CPU benchmark (100k bricks + 200 bodies, ~20 seconds)...
echo --- m0_bench >> %R%
build\m0_bench.exe >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
echo --- m0_bench per-brick bodies >> %R%
build\m0_bench.exe --per-brick-bodies >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%

echo [3/7] Window, textures and audio...
echo --- triangle >> %R%
build\triangle.exe --frames 120 --screenshot results\triangle.ppm >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
for %%T in (compat_tests audio3d_tests) do (
  echo --- %%T >> %R%
  build\%%T.exe >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
)

echo [4/7] Lighting (sky, fog, shadow cascades, PBR, water, 300 lights)...
echo --- lighting_demo >> %R%
build\lighting_demo.exe --frames 300 --screenshot results\lighting.png >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
build\lighting_demo.exe --frames 300 --view 1 --screenshot results\lighting_pool.png >> %R% 2>&1
build\lighting_demo.exe --frames 300 --view 2 --night --screenshot results\lighting_night.png >> %R% 2>&1
build\lighting_demo.exe --frames 300 --view 2 --night --lights 1000 --screenshot results\lighting_1000.png >> %R% 2>&1
echo --- raylib_demo >> %R%
build\raylib_demo.exe --frames 180 --screenshot results\raylib_demo.png >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
echo --- rt_demo >> %R%
build\rt_demo.exe --frames 60 --screenshot results\rt_demo.png >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%

echo [5/7] Physics, models and Polybrick bricks...
echo --- vehicle_demo >> %R%
build\vehicle_demo.exe --frames 600 --screenshot results\vehicle.png >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
echo --- voxel_demo >> %R%
build\voxel_demo.exe --frames 300 --screenshot results\voxel.png >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
if exist %BRICKS% (
  echo --- figure_demo >> %R%
  build\figure_demo.exe %FIGURES% --frames 180 --screenshot results\figures.png >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
  echo --- brick_physics >> %R%
  build\brick_physics.exe %BRICKS% --frames 400 --screenshot results\brick_physics.png >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
  echo --- brick_demo M0 100k bricks >> %R%
  build\brick_demo.exe %BRICKS% --grid 300 --frames 300 --screenshot results\bricks_100k.png >> %R% 2>&1
  call echo exit code: %%ERRORLEVEL%% >> %R%
)

echo [6/7] 2D platformer and the editor...
echo --- platformer_demo >> %R%
build\platformer_demo.exe --auto --frames 300 --screenshot results\platformer.png >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
echo --- editor 3D >> %R%
build\foundry_editor.exe scenes\arena.fscene --render results\arena.ppm --size 1600x900 >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
echo --- editor 3D play >> %R%
build\foundry_editor.exe scenes\arena.fscene --play --render results\arena_play.ppm --size 1600x900 >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%
echo --- editor 2D >> %R%
build\foundry_editor.exe scenes\level1.fmap --render results\level1.ppm --size 1600x900 >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%

echo [7/7] Draw-call benchmark...
echo --- bench_drawmesh >> %R%
build\bench_drawmesh.exe >> %R% 2>&1
call echo exit code: %%ERRORLEVEL%% >> %R%

echo.
echo DONE. Send back results\report.txt and the screenshots in the results folder.
echo (Optional: run the INTERACTIVE_*.bat files and say how they feel.)
pause
EOF

crlf "$P/INTERACTIVE_3D_editor.bat" <<'EOF'
@echo off
cd /d "%~dp0"
rem Press H for help. Try: click an entity, W/E/R gizmos, drag handles, P to walk the map (WASD, Space, Esc).
copy /y scenes\arena.fscene scenes\arena_test.fscene >nul
build\foundry_editor.exe scenes\arena_test.fscene
pause
EOF
crlf "$P/INTERACTIVE_2D_editor.bat" <<'EOF'
@echo off
cd /d "%~dp0"
rem Press H for help. Try: pick tiles from the palette and paint, O to place objects, P to play (A/D, Space).
copy /y scenes\level1.fmap scenes\level1_test.fmap >nul
build\foundry_editor.exe scenes\level1_test.fmap
pause
EOF
crlf "$P/INTERACTIVE_platformer.bat" <<'EOF'
@echo off
cd /d "%~dp0"
build\platformer_demo.exe
pause
EOF
crlf "$P/INTERACTIVE_lighting.bat" <<'EOF'
@echo off
cd /d "%~dp0"
rem Daylight: sky, fog, 4 shadow cascades, PBR spheres, water, 300 point lights. Close the window to go to the night view.
build\lighting_demo.exe
build\lighting_demo.exe --night --view 2
pause
EOF
crlf "$P/INTERACTIVE_vehicles.bat" <<'EOF'
@echo off
cd /d "%~dp0"
rem A car on autopilot, crates floating in a pool, a glider; with engine and impact sounds.
build\vehicle_demo.exe
pause
EOF
crlf "$P/INTERACTIVE_bricks_100k.bat" <<'EOF'
@echo off
cd /d "%~dp0"
rem Polybrick milestone M0 scale: ~100k bricks, one instanced draw per part type. Watch the FPS counter.
build\brick_demo.exe polybrick\art\bricks\export --grid 300
pause
EOF

crlf "$P/README.txt" <<'EOF'
Foundry Engine - Windows test pack (no install; needs a GPU with Vulkan 1.3 drivers: any recent NVIDIA/AMD/Intel driver)

1. Unzip anywhere.
2. Double-click RUN_TESTS.bat (a few minutes; windows open and close by themselves).
3. Send back results\report.txt and the images in results\ (or zip the whole results folder).
4. Optional: try the INTERACTIVE_*.bat files and say what felt wrong (frame rate, controls, crashes, anything that
   looked off).
If a window says Vulkan is missing, update the graphics driver.

New in this pack:
- Lighting v2: PBR materials, procedural sky, fog, water, 4 shadow cascades, up to 1024 clustered point lights
  (lighting_demo).
- Jolt physics with vehicles, buoyancy and aerodynamics (jolt_tests, vehicle_demo); jobs and ECS (jobs_ecs_tests).
- Polybrick's milestone M0 benchmark (m0_bench) and the brick kit at 100k bricks (brick_demo --grid 300).
- glTF figures with skinning (figure_demo, anim_tests), voxels (voxel_demo, voxel_tests), 3D sound (audio3d_tests).
- net_tests and net_world_tests use real UDP on localhost; Windows Firewall may ask: allow or cancel, either is fine.
The screenshots of the demos show an FPS counter: that number is the most useful thing to see.
EOF

rm -f "$OUT"
(cd "$TMP" && zip -qr "$OUT" FoundryTest)
rm -rf "$TMP"
ls -la "$OUT"
