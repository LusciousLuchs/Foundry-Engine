# PolyBrick – Build. Engineer. Explore.

Developed by OAB Foundry

*Requirements as provided by the project owner, formatted as Markdown. The architecture that answers them is in [ARCHITECTURE.md](ARCHITECTURE.md).*

## Expanded Survival Mode

Survival mode is a major component of PolyBrick, combining procedurally generated worlds, resource gathering, realistic material progression, wildlife, hostile encounters, construction, mechanical engineering, and industrial development.

The game takes inspiration from the successful survival sandbox formula established by Minecraft, combined with interlocking plastic construction bricks and advanced mechanical building systems.

However, PolyBrick must establish its own identity rather than directly replicating Minecraft's gameplay, recipes, creatures, world generation, visual style, or progression.

## 1. Procedural World Generation

Every new survival world should be procedurally generated using a configurable world seed.

World generation should support:

* Seamless chunk-based terrain generation
* Large continents
* Islands and archipelagos
* Rivers and lakes
* Mountain ranges
* Caves and underground caverns
* Oceans with varying depths
* Natural resource deposits
* Biome transitions
* Procedurally generated settlements
* Abandoned structures
* Dynamic wildlife populations
* Weather systems
* Seasonal changes
* Day and night cycles

World generation should be deterministic based on the world seed, while player modifications should be saved persistently.

World size, biome distribution, resource abundance, enemy frequency, and environmental difficulty should be configurable.

## 2. Biomes

Each biome should have distinct terrain, vegetation, wildlife, resources, environmental hazards, and weather conditions.

| Biome | Characteristics |
|---|---|
| Grasslands | Open terrain, fertile soil, livestock and easy construction |
| Temperate Forest | Abundant timber, wildlife, rivers and moderate temperatures |
| Desert | Sand dunes, scarce water, extreme temperatures and scorpions |
| Jungle | Dense vegetation, exotic wildlife and difficult terrain |
| Savannah | Tall grass, scattered trees, elephants, giraffes and lions |
| Taiga | Coniferous forests, cold temperatures and wildlife |
| Tundra | Frozen ground, limited vegetation and harsh conditions |
| Arctic | Snow, ice, extreme cold and limited resources |
| Mountains | Elevated terrain, exposed mineral deposits and steep slopes |
| Swamp | Wet terrain, dense vegetation and difficult transportation |
| Ocean | Deep water, marine wildlife, islands and maritime exploration |
| Tropical Coast | Beaches, palm trees and coastal resources |
| Badlands | Dry rocky formations, exposed minerals and sparse vegetation |
| Volcanic | Geothermal activity, unusual minerals and environmental hazards |

Biomes should transition naturally according to elevation, temperature, precipitation, moisture, latitude, and geography.

Avoid generating worlds that feel like randomly scattered patches of unrelated environments.

## 3. Material and Equipment Progression

Survival mode should feature a realistic progression through different materials and manufacturing capabilities.

The primary equipment tiers are:

**Tier 1 – Wood**

* Primitive tools
* Basic construction equipment
* Wooden handles
* Wooden structural components
* Simple mechanical devices
* Early shelters

**Tier 2 – Stone**

* Stone tools
* Improved durability
* Basic mining equipment
* Stone construction materials
* Grinding stones
* Primitive furnaces

**Tier 3 – Copper**

* Early metalworking
* Copper tools and components
* Conductive materials
* Basic metal casting
* Early electrical applications

Copper should be relatively soft and should not automatically outperform stone in every application.

**Tier 4 – Bronze**

* Improved metal tools
* Cast mechanical components
* Bearings and bushings
* More durable equipment
* Expanded metalworking capabilities

Bronze production should require copper and suitable alloying materials such as tin.

**Tier 5 – Iron**

* Stronger general-purpose tools
* Structural components
* Advanced machinery
* Improved mining equipment
* More capable manufacturing systems

Iron production should require appropriate ore processing and metallurgical equipment.

**Tier 6 – Steel**

* Industrial machinery
* High-strength structural components
* Improved gears and axles
* Durable tools
* Heavy construction equipment
* Advanced vehicle components

Steel should require more advanced processing and control over material composition.

**Tier 7 – High-Carbon Steel**

* Specialized cutting tools
* Wear-resistant components
* Advanced tooling
* Springs
* Precision manufacturing equipment
* High-performance mechanical components

High-carbon steel should provide benefits in appropriate applications but should not universally replace ordinary steel. Material hardness, toughness, brittleness, corrosion resistance, weight, and manufacturing difficulty should matter.

## 4. Realistic Crafting and Manufacturing

Crafting should be inspired by real manufacturing processes rather than arbitrary crafting recipes.

Players should progress through increasingly sophisticated production methods.

Examples include:

* Gathering wood and processing it into usable lumber.
* Shaping stone into primitive tools.
* Extracting minerals from ore deposits.
* Processing ores into usable metals.
* Producing alloys from compatible materials.
* Casting metal components.
* Forging and shaping materials.
* Heat-treating suitable metals.
* Machining precision components.
* Manufacturing plastic construction bricks.
* Recycling damaged and unwanted components.

Manufacturing equipment should have meaningful requirements, including:

* Raw materials
* Energy
* Appropriate operating temperatures
* Processing time
* Tooling
* Machine capability
* Production capacity

Realistic processes may be compressed or abstracted for enjoyable gameplay. The game should not become tedious simply for the sake of realism.

Avoid a universal crafting table capable of manufacturing every item in the game.

Instead, use specialized workstations and machinery that evolve alongside the player's technological capabilities.

Examples include:

* Primitive workbenches
* Stoneworking stations
* Furnaces
* Casting stations
* Forges
* Sawmills
* Lathes
* Milling machines
* Hydraulic presses
* Plastic molding machines
* Automated assembly machines
* Recycling machines

## 5. Construction Brick Manufacturing

Players must be able to manufacture the actual construction components used by the building editor.

This includes both standard interlocking bricks and advanced mechanical construction pieces.

Early-game players should have access to basic construction components made from locally available materials.

As their manufacturing capabilities improve, players should gain access to more sophisticated materials and part types.

Manufacturable components should include:

* Standard bricks
* Plates
* Tiles
* Slopes
* Structural beams
* Perforated mechanical beams
* Connection pins
* Axles
* Gears
* Gear racks
* Bearings
* Hinges
* Wheels
* Tires
* Springs
* Shock absorbers
* Pulleys
* Chains
* Belts
* Universal joints
* Differentials
* Motors
* Linear actuators
* Hydraulic components
* Pneumatic components
* Electrical components
* Programmable controllers

The mechanical building system should take inspiration from advanced mechanical construction toys without using proprietary branding, part names, assets, or designs.

Components should support different materials where appropriate. A wooden gear, bronze bearing, steel axle, and plastic structural beam should have different physical properties and manufacturing requirements.

## 6. Survival Construction

Players should have access to the same fundamental construction editor used in Creative mode.

However, Survival mode requires players to obtain or manufacture the necessary components.

Construction capabilities should include:

* Houses
* Workshops
* Barns
* Bridges
* Roads
* Fortifications
* Warehouses
* Factories
* Power stations
* Harbors
* Railways
* Airports
* Entire settlements

Players should be able to place individual bricks directly into the world or design larger constructions through the dedicated construction editor.

Blueprint construction should check the player's available inventory and provide a bill of materials.

Large constructions should support incremental assembly rather than requiring every component to be available at once.

Players should be able to dismantle existing creations and recover reusable parts.

## 7. Survival Vehicles

Vehicles must be fully constructible in Survival mode.

Players should physically assemble vehicles using manufactured components rather than selecting a predefined vehicle recipe.

Potential vehicles include:

* Handcarts
* Wagons
* Bicycles
* Automobiles
* Trucks
* Tractors
* Excavators
* Bulldozers
* Cranes
* Locomotives
* Boats
* Ships
* Submarines
* Aircraft
* Helicopters
* Robotic walkers

Vehicle construction should utilize the same mechanical, electrical, structural, and physics systems available in Creative mode.

Early transportation may consist of simple wooden carts and sailing vessels, while industrialized players may eventually construct powered vehicles, rail networks, automated machinery, and advanced aircraft.

Vehicles should have practical survival applications, including:

* Transportation
* Resource collection
* Mining
* Agriculture
* Construction
* Exploration
* Cargo hauling
* Infrastructure maintenance
* Maritime transportation

Vehicles should require maintenance and appropriate power sources.

## 8. Wildlife and Ecosystems

The world should contain diverse wildlife appropriate to each biome.

Wildlife should not exist exclusively as enemies or resource drops.

Animals should have behaviors such as grazing, hunting, sleeping, fleeing, territorial defense, migration, reproduction, and social interaction.

Domestic and farm animals:

* Cows
* Sheep
* Pigs
* Chickens
* Dogs
* Cats
* Horses
* Goats
* Donkeys
* Ducks

Wild animals:

* Lions
* Elephants
* Giraffes
* Zebras
* Deer
* Bears
* Wolves
* Foxes
* Rabbits
* Monkeys
* Crocodiles
* Snakes
* Wild boars
* Various birds
* Fish
* Sharks
* Other marine animals

Hostile creatures:

* Giant spiders
* Giant scorpions
* Zombies
* Other fictional creatures appropriate to the environment

Animals should have unique behaviors rather than sharing a generic hostile or passive AI template.

For example:

* Lions hunt prey and defend their territory.
* Elephants generally remain peaceful but may defend themselves when threatened.
* Dogs can become companions.
* Cats can inhabit player settlements.
* Giraffes feed on tall vegetation.
* Cows and sheep can be domesticated and raised.
* Birds can migrate, nest, and fly.
* Giant scorpions primarily inhabit deserts and badlands.
* Giant spiders inhabit caves, forests, and abandoned structures.

## 9. Hostile NPCs and Factions

Survival mode should include intelligent humanoid NPCs as well as wildlife and fictional creatures.

Potential hostile groups include:

* Pirates
* Thieves
* Raiders
* Bandits
* Highwaymen
* Hostile settlements

Not every NPC encounter should result in combat.

NPCs should have different motivations, relationships, and behaviors.

The world should also contain neutral and friendly NPCs, including:

* Merchants
* Farmers
* Travelers
* Engineers
* Settlers
* Sailors
* Workers
* Independent communities

Players should be able to trade with settlements, accept contracts, establish relationships, and hire workers.

Pirates should primarily inhabit coastal regions and oceans, providing a meaningful reason to develop maritime transportation and infrastructure.

Hostile encounter frequency and difficulty should be configurable.

## 10. Agriculture and Animal Husbandry

Players should be able to establish farms and produce renewable food supplies.

Agricultural systems should include:

* Planting crops
* Irrigation
* Soil fertility
* Crop harvesting
* Livestock breeding
* Animal feeding
* Food processing
* Food storage
* Automated farming equipment

Early farming should rely on manual labor.

Advanced farming should allow players to construct their own tractors, harvesting machines, irrigation systems, conveyor networks, and automated processing facilities.

Agriculture should provide another meaningful application for player-built machinery.

## 11. Survival Mechanics

Survival should include configurable player needs and environmental challenges.

Potential mechanics include:

* Health
* Hunger
* Thirst
* Stamina
* Temperature
* Weather exposure
* Rest
* Injury
* Equipment durability

These systems should encourage infrastructure development without forcing players to constantly interrupt construction to maintain basic needs.

Different difficulty presets should allow players to choose between relaxed survival and demanding simulation.

## 12. Energy and Industrialization

Players should be able to progress through increasingly sophisticated energy systems.

Potential energy sources include:

* Manual mechanical power
* Animal power
* Windmills
* Water wheels
* Steam power
* Combustion engines
* Hydroelectric power
* Solar power
* Wind turbines
* Electrical generators
* Batteries

Players should be able to construct power distribution systems and connect machinery to shared energy infrastructure.

Industrialization should gradually reduce the amount of manual labor required to survive.

The late game should emphasize large-scale engineering, automation, logistics, exploration, and settlement development.

## 13. Survival Progression Philosophy

Survival progression should emerge naturally from available resources, manufacturing capabilities, knowledge, and infrastructure.

A typical progression might look like:

1. Establish a primitive shelter.
2. Gather wood, stone, food, and water.
3. Manufacture basic tools.
4. Establish agriculture.
5. Discover and process metal ores.
6. Develop copper and bronze metalworking.
7. Construct simple mechanical devices.
8. Develop iron and steel production.
9. Establish workshops and manufacturing facilities.
10. Manufacture advanced mechanical construction components.
11. Construct powered vehicles.
12. Establish electrical infrastructure.
13. Automate agriculture and resource collection.
14. Develop industrial factories.
15. Establish advanced transportation and logistics networks.
16. Explore distant continents and oceans.
17. Construct entire industrial settlements.

This progression should not be mandatory or strictly linear.

Players should be able to trade for advanced materials, salvage components from abandoned machinery, or discover alternative development paths.

## 14. Distinguishing PolyBrick from Minecraft

PolyBrick should not simply reproduce Minecraft using studded plastic bricks.

Its defining differences should include:

* Individually assembled construction components rather than exclusively full-sized terrain blocks.
* Functional mechanical assemblies.
* Realistic material properties.
* Custom-built vehicles.
* Structural physics.
* Advanced manufacturing.
* Industrial automation.
* Diverse wildlife and ecosystems.
* Intelligent NPC communities.
* Business and economic systems.
* Detailed construction blueprints.
* Shared construction mechanics across all game modes.

Minecraft serves as inspiration for the survival gameplay loop, not as a direct implementation specification.

## 15. Additional Technical Requirements

The project architecture must accommodate:

* Seed-based procedural world generation
* Chunk streaming
* Persistent terrain modifications
* Persistent player constructions
* Biome generation
* Resource distribution
* Wildlife spawning
* Ecosystem simulation
* NPC navigation
* Large-scale vehicle movement
* Persistent manufacturing systems
* Background industrial simulation
* Agricultural simulation
* Inventory-linked construction
* Multiplayer world synchronization

Avoid simulating every animal, machine, and individual construction component at full fidelity across the entire world.

Use appropriate simulation levels, chunk activation, entity sleeping, simplified distant simulation, and aggregate production calculations.

The world generation and survival systems should remain separate from the core construction engine so that Creative, Career, Free Roam, Survival, and Multiplayer modes can utilize the same foundational technology.

Preserve all previously established PolyBrick requirements. These expanded survival requirements supplement the original project specification rather than replacing its construction, mechanical, electrical, career, multiplayer, or creative systems.
