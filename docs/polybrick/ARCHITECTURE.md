# PolyBrick architecture

How PolyBrick is built on Foundry so that Creative, Career, Free Roam, Survival and Multiplayer share one construction engine.
This document answers [SURVIVAL_SPEC.md](SURVIVAL_SPEC.md). The original PolyBrick specification (construction, mechanical,
electrical, career, multiplayer and creative systems) is not in the repo yet, so this document covers it only where the
survival spec depends on it.

## The decisions that shape everything

1. **One lattice for everything.** Positions are integers on the brick grid: X and Z in studs, Y in plates. Terrain cells, placed
   parts, blueprints and navigation all use it. World scale is 37.5 : 1, so **1 stud = 0.30 m and 1 plate = 0.12 m**, and a
   15-plate figure stands about 1.8 m tall.
2. **The ground is brick-built.** Terrain is a voxel field on the same lattice, one cell per stud × plate, with studs on every
   exposed top. You can build straight onto the landscape, and the world never looks like 1 m cubes.
3. **Construction is the core and knows nothing about survival.** The construction core takes parts from a `PartSource`.
   Creative gives unlimited parts, Survival draws from inventory and storage, and Career charges a budget. Building, the
   editor, blueprints, mechanisms and vehicles are written once.
4. **The server is authoritative, even in single player.** Single player runs the same server in-process. Every change is
   a validated command, the way Foundry's scene editor already works. Multiplayer is then a transport added later, not
   a rewrite.
5. **Simulation has levels.** Full physics and AI run only near players. Farther away things run cheaper (slower ticks, then
   rates and population counts), and unloaded areas catch up from timestamps when they load again.

## Layers

```mermaid
flowchart TB
  subgraph Modes["Game modes (rules + module sets)"]
    Creative; Survival; Career; FreeRoam["Free Roam"]
  end
  subgraph Gameplay["Gameplay modules"]
    Surv["survival: needs, difficulty"]
    Econ["economy: items, inventory, manufacturing, energy, logistics, agriculture, trade"]
    Life["life: wildlife, ecosystems, NPCs, factions, navigation"]
  end
  World["world: lattice terrain, generation, chunks, streaming, climate, persistence, simulation levels"]
  Core["construction core: parts, materials, connections, assemblies, structure, mechanisms, electrical, blueprints, editor"]
  Net["net: commands, replication, server / client"]
  Foundry["Foundry engine: platform, render, physics (Jolt), audio, jobs, ECS, assets"]
  Modes --> Gameplay --> World --> Core --> Foundry
  Gameplay --> Core
  Net --- Core
  Net --- World
  Net --- Gameplay
```

| Module | Owns | May use |
|---|---|---|
| `foundry` | Window, input, Vulkan renderer, Jolt physics wrapper, audio, job system, ECS, glTF assets | nothing PolyBrick-specific |
| `pb_core` | Part and material catalog, lattice maths, connectors, assemblies, structural analysis, mechanisms, electrical networks, blueprints, construction commands | `foundry` |
| `pb_world` | Terrain voxels, generator (a pure function of seed and coordinates), chunks, streaming, save files, climate and weather, simulation-level scheduler | `pb_core`, `foundry` |
| `pb_life` | Species behaviour, population model, NPCs, factions, settlements, navigation | `pb_world`, `pb_core` |
| `pb_economy` | Items, inventory, processes, machines, logistics graph, energy networks, agriculture, markets | `pb_world`, `pb_core` |
| `pb_survival` | Player needs, injury, durability rules, difficulty presets | everything above |
| `pb_net` | Command and state serialization, replication, interest management | every module's commands and state |
| `polybrick` (the app) | Modes, game UI, input mapping, menus | everything |

The rule that keeps modes separate: **nothing points upward.** `pb_core` never includes a world or survival header. Creative
mode can run with no `pb_world` generator at all (a flat baseplate world), and the construction editor is the same in every mode.

## 1. The lattice and world coordinates

| Unit | Lattice | World |
|---|---|---|
| Stud (X, Z) | 1 | 0.30 m |
| Plate (Y) | 1 | 0.12 m |
| Brick | 3 plates | 0.36 m |
| Chunk | 64 × 64 studs, in sections 64 plates tall | 19.2 m × 19.2 m, sections 7.68 m |
| Region (save file) | 16 × 16 chunks | 307 m × 307 m |

- **Positions:** world positions are 64-bit (`int64` chunk coordinates plus a lattice offset for parts, `double` for free
  entities). Rendering is camera-relative and Jolt is built with double precision, so a 16 km world has no jitter at its edges.
- **Orientations:** placed parts use one of the 24 axis-aligned orientations. Anything that turns freely (wheels, hinged
  doors, crane arms) belongs to a sub-assembly with its own lattice frame, joined by a mechanical connection.
- **Today's brick kit already fits:** `art/bricks` parts are modelled at real toy size (8 mm studs). The game scales them by 37.5.

## 2. Construction core (shared by every mode)

### Parts and materials are data

```
PartDef     id, name, shape (mesh + LODs from Blender), lattice footprint, connectors[], mass per material,
            allowed materials[], manufacturing class (cast, carved, molded, machined, forged...)
Connector   type (stud, anti-stud, pin hole, axle hole, axle, pin, hinge, ball, rail, belt, pipe, wire),
            lattice position, axis, strength class
Material    density, hardness, toughness, brittleness, tensile and compressive strength, friction, wear rate,
            corrosion resistance, electrical and thermal conductivity, melt or burn temperature, workability
PartInstance  def, material, colour, lattice position, orientation, wear, owner
```

Every part can, in principle, come in several materials. A wooden gear, a bronze bearing, a steel axle and a plastic beam share
geometry rules but differ in mass, strength, friction and wear. Mechanical parts follow the same lattice: 8 mm hole pitch for
perforated beams (one stud), so beams, bricks and axles line up. Names, shapes and details are our own, following the spec.

### Assemblies

An **assembly** is a set of part instances plus the connection graph between them. Connections are found automatically by
matching connector types at coincident lattice positions, exactly like the `place` command now in Foundry's scene model.

- **Rigid connections** (stud in anti-stud, pin in a fixed hole, axle in a cross hole) merge parts into one **rigid group**.
  Each rigid group is one physics body with a compound collider built from part boxes.
- **Joint connections** (axle in a round hole, hinge, ball, slider, gear mesh, rack, pulley, belt, chain) become physics
  constraints between rigid groups.
- **Static constructions** attach to the terrain's studs and sleep. A house costs nothing to simulate until something hits it.
- **Dismantling** removes parts back to a `PartSource` with their wear. Recovering parts is part of the design.

### Structural physics without simulating every brick

Each connection has a capacity from its type, count and materials (plastic stud grip is weaker than a steel pin). When an
assembly changes, or a large load or impact arrives, a load-path solver runs over the connection graph: it routes weight
to supports and compares forces with capacities. Connections over their limit break, the graph splits, and the pieces
become separate bodies. This runs on edits and impacts only, on a worker thread, never every frame for every brick.

### Mechanisms and vehicles

Jolt's constraints cover what the spec lists: hinge and slider with motors and limits, gear, rack-and-pinion, pulley, and
the six-degrees-of-freedom constraint for universal joints. Wheels and tyres use Jolt's wheel constraints, with friction
from the tyre material. Differentials, gearboxes and drivetrains are solved as a **mechanical network**: connected shafts and
gears with ratios, fed by motors, engines and animals, so torque and speed are computed before they reach the physics bodies.
Springs and shock absorbers are spring constraints. Buoyancy and aerodynamics are forces per rigid group, computed from
part volumes and exposed surfaces. Boats, aircraft and submarines need no special vehicle types.

### Electrical and control

- **Power networks:** connected wires, batteries, generators and machines form one network, solved each tick as supply against
  demand with priorities and storage. That's enough for gameplay. Full circuit simulation is not planned.
- **Signals:** a separate low-rate logic network carries sensor and switch values.
- **Programmable controllers** run a visual node program on a small sandboxed VM with an instruction budget per tick. Lua
  stays available for modders.

### Blueprints and the editor

- A **blueprint** is an assembly saved to a file. Its bill of materials is the count of parts by (part, material).
- **Two ways to build:**
  - Direct placement: the player puts one part into the world from their hands.
  - Editor: the player designs a blueprint and drops it as a **construction site**. The site shows ghost parts, which fill
    in as parts arrive from inventory, storage, hired workers or the player's own machines. A big build can therefore be
    assembled a bit at a time.
- **One validation path:** every edit, from a person, a worker or a machine, is a construction command (`place`, `remove`,
  `connect`, `paint`...) validated against the mode's rules and its `PartSource`. The same commands are what get saved,
  replicated and undone.

## 3. World

### Generation pipeline (deterministic)

The generator is a pure function: `generate(seed, settings, generatorVersion, chunkCoord) -> chunk`. Every random choice
uses `hash(seed, feature, coordinates)`, never a shared random stream. Chunks therefore come out identical in any order,
on any thread, on server or client.

1. **Continents and ocean depth:** low-frequency noise, shaped by the land fraction setting, gives continents, archipelagos
   and island chains.
2. **Relief:** ridged noise for mountain ranges along continent plates, plus erosion-shaped detail for valleys.
3. **Climate:**
   - Temperature comes from latitude, minus a lapse rate with height.
   - Moisture comes from distance to ocean, with rain shadows behind mountains (the side the prevailing wind leaves).
   - Seasons shift both.
4. **Rivers and lakes:** water flow is computed on a coarse per-region height grid (with neighbour margins, so region edges
   agree). Rivers carve their channels and lakes fill the hollows.
5. **Biomes:** temperature, moisture, height and special fields (volcanic hot spots) blend into biome weights per column,
   so forest fades into savannah and taiga climbs into tundra. There are no random patches, because biome follows climate.
6. **Geology and resources:** rock strata by depth and region. Ores sit where geology says they should: copper and tin near
   mountains and volcanic zones, iron in sedimentary bands, coal in old swamps. Abundance comes from settings.
7. **Caves:** 3D noise caverns and tunnels that wind through the rock, kept out of the ocean floor.
8. **Surface:** soil, sand, snow and ice by biome. Vegetation (trees, grass, crops) is placed from deterministic point sets
   and built from parts, so a tree is a small brick assembly you can take apart.
9. **Structures:** settlements, ruins and abandoned machines are placed on a jittered grid per region, using blueprint
   templates. They are real assemblies, which is why players can salvage them.

### Chunks, streaming and persistence

- **Storage:** a chunk section stores cell materials with a per-section palette (bit-packed, then zstd). Sections that are all
  air or all rock take almost nothing.
- **Streaming:** worker threads generate, load and mesh chunks around each player, by priority (distance and view direction).
- **Saving changes:** only what players changed is saved, as modified sections plus assemblies and entity state, in region files.
  Unmodified chunks are regenerated from the seed. A world records its generator version and keeps using that version,
  so a game update never reshapes a saved world.

```
worlds/<name>/
  world.json          seed, settings, generator version, world clock
  regions/r.X.Z.pbr   modified chunk sections, assemblies, entities for 16 × 16 chunks
  players/<id>.json   inventory, needs, position, knowledge
  economy.json        factions, settlements, markets, contracts
```

### Time, weather and seasons

- **Clock:** one world clock drives day and night and the seasons. Both lengths are settings.
- **Weather:** fronts and storms are simulated on a coarse 2D grid (one cell per 16 chunks) at a low rate, moved by
  prevailing winds and shaped by biome. Weather is server state and is saved, not generated from the seed.

## 4. Simulation levels

| Level | Where | What runs |
|---|---|---|
| L0 active | Within about 128 m of any player | Full physics, animal and NPC AI, animation, machine animation |
| L1 near | Out to about 384 m | AI at a few ticks per second, bodies asleep or moving on rails and paths, no animation |
| L2 loaded far | The rest of the loaded area | No individual animals. Factories and farms run as rates, vehicles as trips between stops |
| L3 unloaded | Everywhere else | Frozen with a timestamp. On load, elapsed time is applied: crops grow, stores fill up to capacity, populations update |

- **Players and pets never disappear.** Owned animals, hired workers and named NPCs always stay individual entities.
  Away from players they drop to cheaper levels but are never turned into counts.
- **Factories are graphs.** Machines, belts and storage form a logistics graph. Its steady-state throughput (the bottleneck rate)
  is what runs at L2 and L3. At L0 the same graph is shown with moving items.
- **Wildlife is counted until you're close.** Each region keeps populations per species (counts, simple age groups) and
  updates them slowly: food from the biome, predation, birth, migration. When a chunk becomes active, animals are spawned
  to match the counts. When it goes inactive, they're folded back into the counts.

## 5. Life: wildlife, NPCs and factions

- **Behaviour per species** is data plus code, not one hostile or passive template.
  - Each species defines senses, needs (hunger, rest, safety, social), activities (graze, browse tall plants, hunt, flee,
    sleep, nest, migrate, defend territory), group structure (herd, pack, pride, solitary) and responses to players.
  - A utility AI picks the activity. Small behaviour trees carry it out.
  - The spec's examples are specific configurations: lions hunt and hold territory, elephants defend only when threatened,
    giraffes browse tall vegetation, dogs bond, cats settle in towns.
- **Domestication:** an animal can carry ownership, a tameness value and a home pen. Breeding uses its species' population
  rules but makes individual animals.
- **Navigation:** the lattice makes a walkability grid per chunk, updated incrementally when someone digs or builds.
  - Pathfinding is hierarchical (portals between chunks, A* inside).
  - Herds and crowds follow shared flow fields.
  - Fliers and swimmers use a coarse 3D grid.
  - NPC vehicles follow road, rail and sea-lane graphs.
- **NPCs and factions:**
  - NPCs have needs, a job, a schedule, relationships and a faction.
  - Factions (settlements, merchant guilds, pirates, bandits) hold relations with each other and with each player.
  - Combat is only one outcome. An NPC can also flee, bargain, trade, demand a toll, or go home.
  - Pirates live on coasts and sail ships built from blueprints, using the same vehicle system as the player.
- **Settlements and trade:**
  - A settlement has markets with prices driven by supply and demand, contracts it can offer, and workers for hire.
  - Away from players they run as L2 economic models, producing, consuming and trading along routes.

## 6. Economy, manufacturing and energy

### Items and inventory

An item is (item type, material, quality, condition). Parts are items, so the bricks the editor places are exactly what
factories make and players carry. Inventories have weight and volume limits by difficulty. Storage containers, carts and
vehicles are inventories attached to assemblies.

### Processes, not recipes

```
Process     id, station capability required (e.g. heat >= 1100 C, casting, turning, precision class 2),
            inputs (item, quantity, material constraints), energy, temperature, time, tooling (minimum tool hardness),
            outputs, by-products, skill or knowledge needed
Station     capabilities, throughput, energy input, wear; itself an assembly built from parts
```

- **No universal crafting table.** A station can run a process only if it has the capabilities that process needs.
- **Stations improve by building them better.** Because stations are assemblies, an upgrade is a better build: a bellows
  added to a furnace raises its temperature, and a bronze bearing in a lathe raises its precision class.
- **Realism is compressed, not dropped.** Times and steps are shortened, but the chain is real: ore, then concentrate, then
  smelting with fuel, then alloying, casting or forging, heat treatment, and machining.

### Material progression (relative gameplay values, 1–10)

| Material | Hardness | Toughness | Strength | Corrosion resistance | Conductivity | Workability | Made by |
|---|---|---|---|---|---|---|---|
| Wood | 2 | 6 | 3 | 3 | 0 | 9 | Felling, sawing |
| Stone (flint, granite) | 7 | 1 | 4 | 9 | 0 | 2 | Knapping, grinding |
| Copper | 3 | 8 | 3 | 6 | 10 | 8 | Smelting ore with charcoal |
| Bronze (copper + tin) | 4 | 6 | 5 | 8 | 3 | 6 | Alloying, casting |
| Wrought iron | 4 | 8 | 5 | 3 | 2 | 5 | Bloomery, forging |
| Steel | 5 | 8 | 7 | 3 | 2 | 5 | Carbon control in a furnace |
| High-carbon steel (hardened) | 8 | 3 | 8 | 3 | 2 | 2 | Steel, quench and temper |
| Plastic | 2 | 6 | 2 | 10 | 0 | 9 (molded) | Resin or oil, then molding machine |

This is what makes copper softer than stone, as the spec asks: stone holds a sharper edge and wears more slowly but chips and
breaks, while copper bends and never shatters. Tool performance comes from the material: cutting speed rises with hardness,
wear falls with hardness, and the chance of breaking rises with brittleness under impact. High-carbon steel is best for
cutting edges and springs. Ordinary steel stays better for axles and frames that take shocks.

### Brick manufacturing

- **Early parts come from what is at hand:** carved wooden bricks and beams, fired clay bricks, and dressed stone blocks.
  They use the standard lattice shape, with lower strength and more weight.
- **Metal parts** (pins, axles, gears, bearings) come from casting and then machining.
- **Plastic** needs a polymer source and a molding machine. That makes plastic a mid-game milestone, not a starting resource.
- **Recycling machines** turn worn or broken parts back into material, losing some in the process.

### Energy and logistics

- **One energy model:** mechanical power (muscle, animals, wind, water) travels through the mechanical network. Electrical
  power travels through power networks. Steam and combustion engines convert fuel into either.
- **Logistics:** belts, pipes, carts, rail and ships move items between inventories along the logistics graph. At distance,
  this runs as rates (section 4).

### Agriculture

- **Soil:** each soil cell has fertility, moisture and a crop state. Growth follows season, temperature, water and fertility.
- **Farming tools are ordinary builds:** irrigation is pipes and water wheels, and tractors and harvesters are player
  assemblies with tool parts (plough, seeder, cutter) that change the soil cells they pass over.
- **Livestock** feed, breed and produce on the same population rules as wildlife, but as individual owned animals.

## 7. Survival rules and modes

- **Needs** (hunger, thirst, stamina, temperature, rest, injury) are simple meters whose drain rates come from a difficulty
  preset. The relaxed preset makes needs a gentle push toward building infrastructure (wells, farms, heated homes), not a
  constant interruption. The demanding preset tightens every rate.
- **A mode is data plus modules.** It's a `GameRules` file (part source, needs on or off, hostility, resource abundance,
  world size, difficulty) plus the list of gameplay modules it turns on. Creative uses an unlimited part source and no
  needs. Free Roam has the generated world with needs off. Survival turns everything on. Career adds contracts and a budget.
  Multiplayer works with any mode.

## 8. Multiplayer

- **The server owns everything:** world, chunks, entities, physics and economy. Clients render, read input, predict their own
  character, and interpolate everything else.
- **Clients send intents:** movement input and construction commands. The server checks each command against rules,
  inventory and ownership, applies it, and broadcasts it, so the edit stream is also the replication stream.
- **Interest management by chunk:** a client receives the chunk sections, entities and assemblies near it, at rates set by
  each one's simulation level.
- **Physics is snapshotted by the server** at 20–30 Hz, with interpolation on clients. A driver's own vehicle is predicted
  locally and corrected by the server; Jolt's deterministic mode keeps the corrections small.
- **Transport:** ENet (MIT) for reliable and unreliable channels, with our own compact serialization. A Steam transport can
  be added later behind the same interface.

## 9. Rendering at brick scale

A town can hold millions of studs, so parts are never drawn one draw call each.

- **Static builds are baked per chunk.** Static assemblies and terrain are merged into chunk meshes, rebuilt on a worker when an
  edit lands. Hidden faces between touching parts are dropped.
- **Studs are instanced, with distance levels:**
  - With the OAB logo within about 5 m.
  - Plain (`art/bricks/export/obj_lod`) out to about 60 m.
  - Beyond that, a normal map on the merged surface.
- **Dynamic assemblies** render one merged mesh per rigid body, updated when parts are added or removed.
- **Colour is per vertex or per instance,** from one palette, so a whole chunk is one material.
- **Far terrain** uses a coarse heightfield with brick-like texturing out to the horizon.
- **Vegetation** made of parts uses the same instancing.

## 10. What Foundry needs (in this order)

Foundry today has a Vulkan forward renderer, sun shadows, 8 point lights, the raylib-style API, Dear ImGui, audio, OBJ loading
and the scene editor. It has no physics, entity system, job system or networking, and its built-in lit path transforms
vertices on the CPU. Planned additions:

1. **Core:** job system (enkiTS, zlib licence), ECS (EnTT, MIT), 64-bit world coordinates with camera-relative rendering,
   profiler hooks (Tracy, BSD).
2. **Rendering:**
   - GPU-resident meshes on the lit path, instancing and indirect draws, and chunk mesh streaming.
   - Clustered lights, cascaded shadows, PBR materials.
   - Water, sky and atmosphere, and skinned meshes (animals and figures).
3. **Assets:** glTF with skins and animation (cgltf, MIT). The Blender pipeline in `art/` already produces glTF.
4. **Physics:** Jolt (MIT) with double precision. Rigid bodies, compound colliders, all constraint types, wheels, character
   controller, buoyancy and aerodynamic forces.
5. **Networking:** ENet, plus serialization.
6. **Audio:** 3D positional sound on top of the current raudio.
7. **Platform:** PolyBrick inherits Foundry's policy, Windows x64 with Linux through Wine/Proton.

## 11. Content pipeline

- **Models are made in Blender** (see `CLAUDE.md`): parts from the Geometry Nodes brick generator (`art/bricks`), figures and
  animals from build scripts (`art/figures`). Animals and figures are brick-built: one art style, and they're made from the
  same kind of parts players use.
- **Content is data:** parts, materials, processes, stations, species, biomes, factions and game rules are JSON files in `data/`,
  loaded at start, hot-reloaded in development, and open to mods.
- **Tests guard the rules:**
  - Every part matches the lattice (the existing `brick_tests`).
  - The same seed gives the same chunks in any order and on any thread.
  - Processes form a reachable chain from starting resources.
  - Save, load and save again gives identical files.

## 12. Repository layout (for the PolyBrick repo)

```
polybrick/
  external/foundry/        Foundry engine (git submodule)
  src/core/                pb_core: parts, assemblies, structure, mechanisms, electrical, blueprints
  src/world/               pb_world: terrain, generator, chunks, streaming, persistence, climate
  src/life/                pb_life: species, populations, NPCs, factions, navigation
  src/economy/             pb_economy: items, processes, machines, logistics, energy, agriculture, markets
  src/survival/            pb_survival: needs, difficulty
  src/net/                 pb_net
  src/game/                modes, UI, input, main
  data/                    JSON content
  art/                     Blender sources and build scripts (bricks, figures, animals, props)
  tests/                   unit and determinism tests
  tools/                   editor, world viewer, data checkers
```

## 13. Roadmap

Each milestone ends in something playable, with a test that proves it.

| # | Milestone | Done when |
|---|---|---|
| M0 | Engine foundations: jobs, ECS, Jolt, instancing, glTF with skins, 64-bit coordinates | 100,000 static bricks and 200 moving bodies at 60 fps |
| M1 | Construction core in Creative: part data, connectors, snap placement, assemblies, blueprints, save and load | Build a house and a hand cart from parts, save, reload, dismantle |
| M2 | Mechanics: hinges, axles, gears, wheels, motors, structural breakage | A geared cart drives, a crane lifts, an overloaded bridge breaks where it should |
| M3 | World: seeded generator with 4 biomes, chunks, streaming, digging, day and night | Walk 5 km without a seam; edits survive a restart; same seed gives the same world |
| M4 | Survival slice: inventory, gathering, wood and stone tiers, 4 stations, relaxed needs, deer, wolf, cow | Two hours from spawn to a stone-age workshop and a working cart |
| M5 | Metals and manufacturing: copper to high-carbon steel, process system, molding, recycling | Each tier reachable; each material wins somewhere and loses somewhere |
| M6 | Life: population model, more species, settlements, trade, factions, pirates and boats | Trade a cargo by boat; pirates are a real coastal threat |
| M7 | Energy and industry: power and logistics networks, automation, distant simulation, automated farming | An unattended factory and farm keep producing correctly while unloaded |
| M8 | Multiplayer: dedicated server, 8 players, co-op building | Two players build one machine together with no desyncs |
| M9 | The rest: all 14 biomes, aircraft and submarines, Career, polish | |

Multiplayer is scheduled late but designed in from M1: commands, server authority and replicable state come first.

## 14. Keeping PolyBrick its own game

- **The world itself is different:** the lattice is the size of a stud, not 1 m cubes. Terrain has studs, trees and animals are
  brick-built, and a material's properties decide what it's good for.
- **Our own content throughout:** item names, processes, creatures, structures and the progression come from real-world
  manufacturing and our own design. Nothing is taken from another game's recipes, creatures or world generation.
- **The mechanical parts follow the genre's working dimensions** (one-stud hole pitch) because that's what makes them
  combine with bricks. Their names, shapes, details and branding are original, and the studs carry the OAB mark.
- **IP review:** the parts catalog and figure design should be reviewed by an IP lawyer before release.

## Open questions

1. **Original spec:** please add the original PolyBrick specification (construction, mechanical, electrical, career, multiplayer,
   creative) so this document can cover it in full.
2. **Platform:** is Windows-first (Linux through Wine/Proton) right for PolyBrick, or does it need native Linux or consoles?
3. **Multiplayer size:** small co-op (2–8 players) or larger public servers? This decides how hard the server must be.
4. **World size:** what default world size (this document assumes 16 km × 16 km) and how tall should mountains be?
5. **Plastic:** where does plastic come from in survival: crude oil, plant resin, or both?
6. **Scale:** confirm 1 stud = 0.30 m (37.5 : 1). It sets figure height, vehicle sizes and physics feel.
