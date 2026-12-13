#pragma once
// Islands and what is on them. An island is a heightfield with a surface type per cell (reef, beach, kunai grass,
// jungle, the coral runway, roads, rock, camp), an airfield with its revetments, and the ground units: Marine and
// Japanese Army infantry, trucks, tanks, AA emplacements and buildings.
#include "Aircraft.hpp"

namespace pac {

enum class Surface : uint8_t { Water, Reef, Sand, Grass, Jungle, Runway, Road, Rock, Camp };

// A runway: from `a` (the take-off end, into the wind) to `b`. Coral, rolled hard, at elevation `elev`.
struct Runway { V3 a{}, b{}; float halfWidth = 30; float heading = 0; float elev = 4; };
// A parking spot in a revetment (the earth or coconut-log U that keeps blast and fragments off a parked aircraft).
struct Revetment { V3 pos{}; float heading = 0; };

struct Island {
    int id = 0; std::string name; Nation owner = Nation::IJN;
    V3 center{}; float half = 4000; int n = 0; float cell = 25;
    int style = 0;                           // 0 volcanic (a ridge, jungle), 1 low coral island (flat, palms)
    std::vector<float> h;                    // n*n, metres above sea level (negative: the reef flat and lagoon)
    std::vector<uint8_t> surf;               // Surface
    std::vector<uint8_t> canopy;             // tree height, metres (0: open)
    std::vector<Runway> runways;
    std::vector<Revetment> revetments;
    std::vector<std::vector<V3>> roads;      // polylines, world x/z (y: ground)
    V3 beach{}; float beachHeading = 0;      // the invasion beach and the direction inland from it
    V3 camp{};                               // the garrison area

    bool inside(float x, float z) const { return std::fabs(x - center.x) < half && std::fabs(z - center.z) < half; }
    float heightAt(float x, float z) const;  // bilinear; -50 outside the grid
    Surface surfaceAt(float x, float z) const;
    float canopyAt(float x, float z) const;
    V3 normalAt(float x, float z) const;
    int index(float x, float z) const;       // the nearest cell, -1 outside
};
void generateIsland(Island& isl, uint64_t seed, bool airfield);

// ---------------- ground units ----------------
enum class UnitType : uint8_t {
    Marine, IJASoldier,                               // infantry: USMC (M1 Garand, BAR), IJA (Type 99 Arisaka, Type 96 LMG)
    TruckCCKW, TruckType94,                           // GMC CCKW-353 2½-ton 6x6; Isuzu Type 94 6x4
    TankM4A2, TankHaGo,                               // M4A2 Sherman (the Marine Corps' diesel Sherman); Type 95 Ha-Go light tank
    AABofors, AAM45, AA90mm, AAType96, AAType89,      // 40 mm M1 Bofors, M45 quad .50, 90 mm M1; 25 mm Type 96 triple, 12.7 cm Type 89 twin
    Quonset, Tent, TowerUS, HangarIJN, BarracksIJN, BunkerIJN, FuelDump,
    COUNT
};
struct UnitDef {
    UnitType type; Nation side; const char* key; const char* name;
    float halfL, halfW, height;     // hit box
    float armorMm;                  // what a bullet must penetrate to hurt it (0: soft)
    float hp;                       // 1 = an ordinary truck
    float speed;                    // road speed, m/s
    int weapon; float weaponRange, rof;   // ground weapon (ammo kind, -1 none), rounds per second
    int aaKind, aaBarrels;          // AA mount (-1 none), see AAMount::kind
    bool infantry, vehicle, structure;
};
const UnitDef& unitDef(UnitType t);

enum class UnitState : uint8_t { Idle, Move, Prone, Fire, Dead };
struct GroundUnit {
    int id = 0; UnitType type{}; Nation side{}; int island = -1;
    V3 pos{}; float heading = 0, speed = 0, turret = 0;
    float health = 1; bool dead = false; float burn = 0, deadTime = 0;
    UnitState state = UnitState::Idle; float stateTimer = 0, cooldown = 0, suppressed = 0, anim = 0;
    std::vector<V3> path; int pathIdx = 0; bool loop = false;
    int leader = -1; V3 formation{};     // infantry: follow the squad leader at this offset (leader frame: x fwd, z right)
    int target = -1; float retarget = 0; // ground target of its weapon, looked for once a second
    bool hasAA = false; int aaIndex = -1; // index into World::unitAA
    int lastAttacker = -1;
    const UnitDef& def() const { return unitDef(type); }
    bool alive() const { return !dead; }
};

} // namespace pac
