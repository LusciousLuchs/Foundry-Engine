# Coral Strait: a Pacific carrier flight sim

A 1943–44 carrier fighter sim on Foundry: an F6F-5 Hellcat against A6M5 Zeros and D3A Vals, flown off and back onto an
Essex-class-style carrier. The aircraft are period types. The ship, the missions and the name are fictional.

The emphasis is on **damage that behaves like the real thing**. There are no hit points. Every round is traced through
the aircraft's internal layout, and what it hits decides what happens next.

## Building and running

```sh
# Windows build (MinGW cross-compile), as for the rest of the engine
cmake --build build-win --target pacific          # -> build-win/games/pacific/pacific.exe

# Native sim tests (no renderer): flight model, ballistics, damage, carrier ops, AI battles
cmake --build build --target pacific_tests && ./build/games/pacific/pacific_tests
```

Command line, for quick starts and capturing images:

| Option | Meaning |
|---|---|
| `--mission <key>` | Skip the menu. Keys: `scramble`, `intercept`, `dogfight`, `recovery`, `damaged`, `gunnery` |
| `--autopilot` | Let the AI fly your aircraft |
| `--view <name>` | Starting view: `cockpit`, `chase`, `orbit`, `padlock`, `tower`, `flyby`, `other` |
| `--other <index>` | The aircraft to watch in the `other` view |
| `--damage` | Open the damage panel |
| `--warp <seconds>` | Simulate this many seconds before the first frame |
| `--frames <n>`, `--screenshot <file>`, `--shot-every <n>` | Run a fixed number of frames and save screenshots |
| `--seed <n>` | Seed for the random number generator |

## Missions

| Key | Title | What happens |
|---|---|---|
| `scramble` | Scramble | Spotted aft on the deck as a Val raid with a Zero escort comes in. Take off, climb, break up the raid, land back aboard. |
| `intercept` | Intercept | Airborne at 14,000 ft with a wingman, vectored onto the raid. |
| `dogfight` | Two Zekes | Head-on with two A6M5s at the same altitude. |
| `recovery` | Carrier landing | Long final with the LSO talking you down. |
| `damaged` | Shot-up recovery | The oil cooler is holed, the hydraulics are out and a wing is damaged. Get aboard before the engine seizes. |
| `gunnery` | Damage range | Shoot captured Zekes flying ahead of you and watch what each hit does. |

## Controls

| | |
|---|---|
| Pitch / roll / rudder | W S, or Up Down · A D, or Left Right · Q E. M toggles the mouse stick |
| Throttle | Shift / Ctrl, or 1–9 and 0 for fixed settings. X: war emergency power. C: cowl flaps |
| Gear / flaps / hook / brakes | G · F and V (in steps of 25%) · H · B |
| Trim | `[` `]` pitch, `;` `'` rudder |
| Guns | Space or the left mouse button to fire. K: recharge jammed guns |
| Emergency | O: fire extinguisher (one use). Press J twice to bail out |
| Views | F1 cockpit, F2 chase, F3 orbit, F4 padlock, F5 tower/LSO, F6 fly-by, F7 other aircraft (N for the next one). Hold the right mouse button to look around; the wheel zooms |
| Sim | T autopilot, P pause, PgUp/PgDn time scale, Tab damage panel, L labels, F9 help, F12 screenshot, Esc menu |

## The damage model

Each aircraft is a set of **parts** placed in body coordinates: the engine, propeller, oil tank and cooler, three fuel
tanks, the pilot, seat and oil-tank armour, the windscreen, wing panels with a main spar, fuselage sections,
stabilisers, control surfaces and their **cables**, hydraulics, gear, hook, gun bays, bomb and rear gunner. See
`sim/AircraftData.cpp`.

- **Ballistics.** Rounds are real projectiles with drag and gravity. Guns fire belts with their period mix of
  rounds (.50 AP/API/tracer, 7.7 mm ball/tracer/incendiary, 20 mm HE/AP). A round's track is cast through every part
  in turn. Each part it passes takes damage and slows the round. Armour plate stops a round or not depending on the
  angle of impact and the round's penetration.
- **Fuel.** A hole in a tank leaks at a rate that depends on its area. Self-sealing tanks (Hellcat) close most holes.
  Unprotected tanks (Zero, Val) keep leaking. Incendiary rounds can light the fuel vapour, and how likely that is
  depends on how full the tank is. The Hellcat's CO₂ purge makes fires rare. A fire that keeps burning weakens the
  wing structure until the wing fails.
- **Engine.** Oil drains through holes in the tank or cooler. A dry engine overheats, loses cylinders and seizes. How
  long that takes depends on power: a 1.5 cm² leak at full power lasts about 160 s. The propeller can be damaged too.
  Engine fires can be put out with the extinguisher, which works better with the engine stopped.
- **Structure.** Holes add drag and cut lift on the panel they are in. Hits near the spar weaken it, and every panel
  has a load limit. Pull too many g with a damaged spar, or overspeed in a dive, and the wing or tail breaks off. The
  parts that come away become debris with their own physics.
- **Controls.** Cutting a cable leaves its surface free-floating. Losing the hydraulics leaves gear and flaps on
  the emergency system, which works once.
- **Crew.** The pilot and the Val's rear gunner can be wounded or killed. Wounds bleed, and blood loss and g load
  combine into grey-out and blackout (the Hellcat pilot has a G-suit). Oil on the windscreen blocks the forward view.
- **Ships.** Bombs hit the flight deck and hangar, leaving holes and fires. Anti-aircraft guns (5-inch with VT
  proximity fuses, 40 mm, 20 mm) follow their targets and shred what they burst near.

The damage panel (Tab) shows all of this for your aircraft, or for the aircraft in the `other` view.

## The flight model

Forces are computed per surface strip: lift and drag from section polars with stall, flaps, propeller wash, and
ailerons that stiffen at high dynamic pressure (the Zero's weakness). Engine power falls off above a full-throttle
height. The engine also has WEP, fuel burn, oil and cylinder-head temperatures, and cylinder wear. Contact with the ground uses springs for the gear, tail
wheel and hook. The carrier has arresting wires with run-out, a barrier and a moving deck. Missions fly into a wind
over the deck. The AI flies the same aircraft with the same controls as you do.

## Layout

```
sim/     platform-independent simulation (no renderer): aircraft, world, AI, missions
tests/   native test program for the sim
game/    renderer, models, HUD and the Windows entry point (compat raylib API)
```
