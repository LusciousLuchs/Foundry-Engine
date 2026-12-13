# Flight Deck

A WW2 Pacific carrier flight sim built on **Godot 4.8**. The whole game is a **C++ GDExtension** and the project
has **no GDScript**: `project.godot` and `main.tscn` are plain data, and `main.tscn` holds a single `FlightDeck`
node implemented in C++. The models are built by a **Blender** script.

The focus is carrier flying: taking off from a pitching deck, flying the pattern, and getting back aboard on the
LSO's paddles or by lining up the IJN deck lights. You can fly four aircraft, each from its own navy's carrier:

| Navy | Aircraft | Role |
|------|----------|------|
| USN | Vought F4U-1D Corsair | carrier fighter |
| USN | Douglas SBD-5 Dauntless | dive bomber |
| IJN | Mitsubishi A6M5 Zero | carrier fighter |
| IJN | Nakajima B5N2 Type 97 ("Kate") | torpedo bomber |

Both task groups are at sea in every mission. Each has a carrier, heavy and light cruisers and a destroyer screen,
and now and then a battleship. Island missions add two islands with airfields, a ground war, surface forces and PT
boats. The ships and vehicles that you do not fly follow historical classes. Their names are fictional.

| | United States | Japan |
|---|---|---|
| Carrier | *Essex* class (CV) | *Shōkaku* class |
| Battleship (rare) | *Iowa* class | *Yamato* class |
| Heavy cruiser | *Baltimore* class | *Takao* class |
| Light cruiser | *Cleveland* class | *Agano* class |
| Destroyer | *Fletcher* class | *Kagerō* class |
| Motor torpedo boat | Elco 80-ft PT | T-14 gyoraitei |
| Infantry | US Marines (M1 Garand, BAR) | Imperial Japanese Army (Type 99, Type 96 LMG) |
| Trucks | GMC CCKW-353 2½-ton 6x6 | Isuzu Type 94 6x4 |
| Tanks | M4A2 Sherman (USMC) | Type 95 Ha-Go |
| AA | 40 mm Bofors, M45 quad .50, 90 mm M1 | 25 mm Type 96 triple, 12.7 cm Type 89 twin |
| Aircraft ashore | Corsairs and Dauntlesses in revetments | Zeros and Kates in revetments, scrambled to defend |

Each class carries its own speed, turning circle, armour, main and secondary batteries, AA fit and, where it had
them, torpedoes: the Type 93 on the Japanese cruisers and destroyers, the Mk 15 on the Fletchers and the Mk 13 on
the PT boats. The Yamato fires Type 3 incendiary shells at aircraft formations.

## Rendering: Vulkan and Direct3D 12 (no DX11)

The project uses the Forward+ renderer with **Vulkan** by default and **Direct3D 12** on Windows
(`rendering_device/driver.windows="d3d12"`, each falling back to the other). To choose one when launching:

```
godot --path project --rendering-driver vulkan
godot --path project --rendering-driver d3d12
```

Under **Wine/Proton** the extension switches the default to Vulkan before the renderer starts (it checks
ntdll for `wine_get_version`). VKD3D's translation of Godot's D3D12 path is the less reliable one under Proton,
and Godot does not fall back once a D3D12 device has been created. A `--rendering-driver` argument on the
command line always wins.

Godot 4 has **no Direct3D 11 backend**. On hardware without Vulkan or D3D12, the closest fallback is Godot's
OpenGL 3 "Compatibility" renderer (`--rendering-method gl_compatibility`). The game does not depend on any
Forward+-only feature, but it is tuned for Forward+.

## Layout

```
godot/
  CMakeLists.txt            builds godot-cpp, the simulation library, the extension, tests and tools
  src/sim/                  the simulation: plain C++20 with no Godot dependency (namespace pac)
    Aircraft.*  AircraftData.cpp   6-DOF flight model, engine and systems, component damage model, the 4 types
    World.*                        ships, AA, bullets, bombs, torpedoes, arresting gear, LSO, debris, radio
    AI.*                           AI pilots (and the player's autopilot): CAP, dive and torpedo attacks, deck ops
    Ships.cpp                      the ship classes: layouts, turrets, gunnery, torpedoes, ship handling and orders
    Ground.*                       islands (heightfields, reefs, jungle, airfields), troops, vehicles, guns, buildings
    Mission.*                      carrier missions, island strikes (airfield, close support, shipping), free flight
  src/game/                 the Godot front end (namespace fd), all C++
    FlightDeck.*            root node: input (keyboard, mouse, gamepad), menu, missions, debrief, command line
    Scene.*                 sky, sun, ocean, clouds, models, animation, debris, particles, wakes, LSO, wires
    Land.cpp                island terrain, jungle canopy, trees, revetments, ground units, infantry
    Camera.*                cockpit, chase, orbit, padlock, tower/LSO, fly-by, other-aircraft views
    Hud.*                   instrument panel, gunsight, LSO / deck lights, damage panel, labels, menu, debrief
    Audio.*                 procedural engine / wind / guns / explosions into an AudioStreamGenerator
  blender/build_models.py   builds every aircraft, ship class, vehicle, soldier, building and tree
                            -> blender/models/*.blend + project/assets/models/*.glb
  tools/fd_dump.cpp         writes blender/specs.json (geometry straight from the simulation's airframe data)
  tests/sim_tests.cpp       native tests of the flight and damage model, deck ops, AI and missions
  project/                  the Godot project (no scripts)
  packaging/                Windows release: build_windows.sh, installer.nsi (NSIS), PLAYING.txt, icon
  thirdparty/godot-cpp      git submodule
```

## Building

You need CMake 3.17 or later, a C++20 compiler and Godot 4.8. Fetch the submodule first:
`git submodule update --init godot/thirdparty/godot-cpp`.

**Linux**
```
cd godot
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j            # -> project/bin/libflight_deck.linux.template_debug.x86_64.so
./build/fd_sim_tests              # simulation tests
```

**Windows**: open `godot/` in Visual Studio or CLion (CMake project) and build the `flight_deck` target. Or
cross-compile from Linux with mingw-w64:
```
cmake -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win --target flight_deck -j
```
Both ways produce `project/bin/libflight_deck.windows.template_debug.x86_64.dll`.

For an exported release build, configure with `-DGODOTCPP_TARGET=template_release`.

**Models**: the `.glb` files are committed. To rebuild them after changing the airframe data:
```
cmake --build build --target fd_dump && ./build/fd_dump blender/specs.json
blender -b --factory-startup -P blender/build_models.py              # all models
blender -b --factory-startup -P blender/build_models.py -- f4u cv_usn   # some of them
```
The script names every moving part and every part that can be shot away. The game finds them by name:
`Prop`, `PropDisc`, `AileronL/R`, `ElevatorL/R`, `Rudder`, `FlapIn/OutL/R`, `DiveBrakeIn/OutL/R`, `GearL/R`, `Hook`,
`Store`, `WingInL/R`, `WingOutL/R`, `FuselageAft`, `StabL/R`, `Fin`, and on ships `Wire0..n`, `Barrier` and the IJN
`LightRed`/`LightGreen` lamps. Hinged parts rotate about their local X axis.

## Release: Windows only, and Linux through Proton

Only a Windows build is shipped. Linux and Steam Deck players run it through Proton (see
`packaging/PLAYING.txt`, which is installed with the game). To build the release on Linux:

```
GODOT=/path/to/Godot_v4.8-stable_linux.x86_64 packaging/build_windows.sh
```

You need mingw-w64 (posix threads), NSIS 3 (`makensis`) and the Godot 4.8 Windows export templates. The script
builds the release DLL, exports `project/export_presets.cfg` ("Windows Desktop", with the pck embedded in the exe)
and writes:

- `dist/FlightDeck-<version>-Setup.exe`: a 64-bit NSIS installer. It installs to Program Files, adds Start menu
  and optional desktop shortcuts, and registers an uninstaller. Use `/S` for a silent install.
- `dist/FlightDeck-<version>-win64.zip`: the same files as a portable zip.

The version comes from `config/version` in `project.godot`. The icon is rendered from the Corsair model by
`packaging/make_icon.py` (see the comment at the top of that file).

These were tested under GE-Proton 10 with software Vulkan (lavapipe) on Xvfb: the silent install and uninstall,
the installed exe, and the portable exe, each flying the deck launch and combat sortie missions.

## Running

```
godot --path godot/project                       # menu
godot --path godot/project -- --mission recovery --aircraft f4u
```

Command-line options go after `--`:

| Option | Meaning |
|--------|---------|
| `--mission launch\|qual\|recovery\|damaged\|sortie\|airfield\|cas\|shipping\|free` | start straight into a mission |
| `--aircraft f4u\|sbd\|a6m\|b5n` | aircraft (default `f4u`) |
| `--autopilot` | let the autopilot fly; press `T` to take over |
| `--view cockpit\|chase\|orbit\|padlock\|tower\|flyby\|other` | starting view |
| `--warp SECONDS` | fast-forward the mission before the first frame |
| `--damage` | open the damage panel |
| `--seed N`, `--timescale N`, `--other N`, `--help-overlay` | the mission seed, time acceleration, the aircraft followed by `other`, and the controls overlay |
| `--shot PATH --shot-frame N [--quit-after-shot]` | save a PNG of frame N |
| `--camera x,y,z,tx,ty,tz` | a fixed camera at x,y,z looking at tx,ty,tz (simulation metres: x north, y up, z east) |

Headless check, as used during development (software Vulkan under Xvfb):
```
VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json xvfb-run -a godot --path godot/project \
  --rendering-driver vulkan --write-movie out/f.png --fixed-fps 30 --quit-after 60 \
  -- --mission recovery --aircraft f4u --autopilot --view tower --warp 44
```

## Controls

| | |
|---|---|
| Stick | `W`/`S` or Up/Down pitch, `A`/`D` or Left/Right roll, `Q`/`E` rudder, `M` mouse stick (middle button recentres), gamepad left stick + right stick X |
| Engine | `Shift`/`Ctrl` throttle, `1`-`9` and `0` set 10-100 %, `X` water injection (WEP), `C` cowl flaps, `O` fire extinguisher |
| Systems | `G` gear, `F`/`V` flaps down/up, `H` hook, `B` wheel brakes, `Z` dive brakes (SBD), `[` `]` pitch trim, `;` `'` rudder trim |
| Weapons | `Space` or left mouse fire guns, `Enter` drop the bomb or torpedo, `K` charge the guns (clears feed jams) |
| Views | `F1` cockpit, `F2` chase, `F3` orbit, `F4` padlock, `F5` tower / LSO platform, `F6` fly-by, `F7` other aircraft (`N` next); right mouse looks or orbits, wheel zooms |
| Other | `Tab` damage panel, `L` labels, `T` autopilot, `PgUp`/`PgDn` time acceleration, `P` pause, `J` twice to bail out, `F9` help, `F10` hide the HUD, `F12` screenshot, `Esc` menu |
| Gamepad | RT guns, LT brakes, A drop, X gear, B hook, LB/RB flaps, right stick Y throttle, Back changes view, Start pauses |

## Carrier operations

* **Deck launch**: run up on the brakes with half flaps, release, and keep straight with rudder as the tail comes
  up. The deck runs at the ship's speed plus the wind, about 30 knots over the deck.
* **Landing aboard**: gear, flaps and hook down, then fly a flat approach at the type's approach speed: Corsair
  87 kt, Dauntless 75 kt, Zero 68 kt, Kate 63 kt.
  * On the **US** carrier, the LSO on the port quarter signals high, low, fast, slow and come left/right, then
    CUT (chop the throttle) or WAVE OFF. The inset shows his paddles, the radio log gives his grade and the wire
    you caught, and the tower view (`F5`) puts you on his platform.
  * On the **IJN** carrier there is no paddles man. Keep the red lamp level with the green lamp: red above green
    means you are low. Chop the throttle over the round-down yourself.
  * The hook must catch one of the wires. Miss them all and you bolter; go around. A hole in the deck or a
    fouled deck gets you waved off.

## Island missions

* **Airfield strike**: hit the enemy airfield, its parked aircraft, fuel and guns, while its fighters scramble.
* **Close air support**: Marines are ashore on Kolasa, or the Japanese are counter-attacking the US beachhead on
  Matanga if you fly a Japanese type. Break the line of bunkers, guns and tanks in front of your troops.
* **Anti-shipping strike**: a cruiser force with PT boats near the island. Hit the biggest ship you can reach.

After an island strike you can land on your own side's island airfield as well as on the carrier. The jungle canopy
is solid: fly into it and you crash. The troops on the ground fight each other on their own. Only what your side's
aircraft destroy counts toward the objective.

## The damage model

There are no hit points. Each part of the airframe is a box in the body frame. A round walks through the boxes it
crosses, losing penetration as it goes, and armour plate or bullet-resistant glass can stop it. Each part reacts in
its own way:

* Holed skin adds drag and loses lift.
* A nicked spar lowers the load the panel can carry, so a hard pull can fold the wing.
* Holed tanks leak, unless they are self-sealing (US types are, Japanese types are not).
* Incendiaries start fires that burn through spars.
* A holed oil system starves the bearings until the engine seizes.
* Cut cables let a control surface trail free.
* Severed parts come off, show up as tumbling debris, and move the centre of gravity.

The pilot can be wounded and can black out or red out under g. Ships take bomb and torpedo hits, burn, flood and
sink, and bomb holes close their flight deck until the repair parties plank them over. The `Tab` panel shows all
of it for your aircraft, or for the one you are watching with `F7`.
