#pragma once
// The battle: the two navies' ships (carrier task groups with their cruiser and destroyer screens, now and then a
// battleship, surface forces, PT boats), islands with airfields, troops, trucks, tanks and AA, the aircraft,
// bullets, flak, shells, bombs, torpedoes, debris, parachutes, effects for the renderer, the radio log, the Landing
// Signal Officer and the IJN deck landing lights.
#include "Ground.hpp"
#include <deque>
#include <memory>

namespace pac {

struct AAMount {
    V3 local{};              // ship frame: x bow, y up (waterline 0), z starboard
    // 0: 5in/38 (VT fuze), 1: 40mm Bofors, 2: 20mm Oerlikon, 3: 12.7cm Type 89 HA (time fuze), 4: 25mm Type 96,
    // 5: .50 M2 (PT boat twin, M45 quad), 6: 13.2mm Type 93, 7: 8cm/60 Type 98 HA, 8: 12.7cm/50 Type 3 (destroyer
    // main battery: low-angle, barrage fire only), 9: 90mm M1 (US Army, VT fuze)
    int kind = 0;
    int barrels = 1;
    float cooldown = 0, health = 1;
    int side = 0;            // -1 port, +1 starboard, 0 both
    int target = -1; float trackTime = 0;
    float suppressed = 0;    // strafed: the crew take cover for a few seconds
};
struct DeckHole { float x, z, r, repair; };
struct ShipFire { V3 local; float intensity; };
// IJN carriers had no paddles man: the pilot flew the glide path by keeping a red lamp lined up with a green one
// further forward (red above green: too low; red below green: too high).
struct LandingLight { V3 local; bool red; };

// Ship classes, with their real dimensions, speeds, armour and armament (1944 fits).
enum class ShipClass : uint8_t { Essex, Shokaku, Iowa, Yamato, Baltimore, Takao, Cleveland, Agano, Fletcher, Kagero, ElcoPT, T14, COUNT };
enum class HullType : uint8_t { PT, DD, CL, CA, BB, CV };
struct ShipClassDef {
    ShipClass cls; Nation side; HullType hull; const char* key; const char* className; const char* code;
    float length, beam, deckY, draft, maxKts, turnDeg, yawLag;
    float bombHits, torpHits;   // 250 kg bombs / aerial torpedoes that put her under (armour and size)
    float beltMm;
    int torpedoes; float torpKts, torpRange; const char* torpName;
};
const ShipClassDef& shipClassDef(ShipClass c);
const char* hullName(HullType h);   // "destroyer", ...

// Surface guns (main and secondary batteries): salvoes at ships within range, the Yamato's 46 cm also fire
// Type 3 "sanshiki" incendiary shrapnel at aircraft formations.
struct Turret {
    V3 local{}; int barrels = 2; float caliber = 127, shellKg = 25, mv = 790, reload = 4, range = 16000;
    float arcCenter = 0, arcHalf = 150 * kDeg;   // training arc about the bow direction (radians)
    float train = 0, cooldown = 0, health = 1, spot = 1;   // spot: the fall-of-shot correction, 1 = first salvo
    int aa = -1;            // the AA mount this gun also is (dual-purpose): they share health
    int target = -1;
    bool sanshiki = false;
};
enum class ShipOrder : uint8_t { Steady, Screen, Patrol, Attack, Retire };

struct Ship {
    int id = 0; std::string name; bool carrier = false; Nation side = Nation::USN;
    ShipClass cls = ShipClass::Essex; HullType hull = HullType::CV;
    V3 pos{}; float heading = 0, speed = 0, targetSpeed = 0;
    float pitch = 0, roll = 0, heave = 0, phase = 0;
    float length = 250, beam = 28, deckY = 17, draft = 9;
    float deckAft = -130, deckFwd = 128, deckHalfW = 16;   // flight deck (carrier)
    Box island{};
    std::vector<float> wires; float wireHalfW = 11; bool barrierUp = false; float barrierX = -38;
    std::vector<AAMount> aa;
    std::vector<LandingLight> landingLights;
    float baseHeading = 0;           // the course into the wind; evasive turns come back to it
    float targetHeading = 0, turnRate = 1.2f * kDeg, yawRate = 0;   // yawRate builds up slowly: a 30,000-ton ship answers her rudder late
    std::vector<DeckHole> holes; std::vector<ShipFire> fires;
    float integrity = 1, flooding = 0; int bombHits = 0, nearMisses = 0, torpedoHits = 0, shellHits = 0; bool sinking = false;
    std::vector<Box> structure;      // superstructure, funnels, turrets: obstacles and bomb targets (ship frame)
    std::vector<Turret> turrets;
    int torpedoesLeft = 0; float torpCooldown = 0;
    // orders: keep station on a guide, patrol, PT-boat torpedo attacks
    ShipOrder order = ShipOrder::Steady; int guide = -1; V3 station{};   // station: x ahead of, z to starboard of the guide
    V3 patrolCenter{}; float patrolRadius = 3000; int targetShip = -1; float orderTimer = 0, weave = 0;
    float maxSpeed = 30 * 0.514444f;

    const ShipClassDef& def() const { return shipClassDef(cls); }
    Quat rot() const { return fromEuler(heading, pitch, roll); }
    V3 forward() const { return {std::cos(heading), 0, std::sin(heading)}; }
    V3 velocity() const { return forward() * speed; }
    V3 toWorld(V3 l) const { return pos + rot().rotate(l); }
    V3 toLocal(V3 w) const { return rot().unrotate(w - pos); }
    V3 velAt(V3 w) const;
    bool deckUsable() const;        // no unrepaired hole in the landing area
    bool inLandingArea(float x) const { return x < barrierX; }
};

struct Bomb { V3 pos{}, vel{}; float kg = 250; int owner = -1; bool alive = true; float age = 0; };
// A naval shell in flight (ballistic). Owner: the ship that fired it.
struct Shell { V3 pos{}, vel{}; float caliber = 127, kg = 25; int ship = -1; Nation side{}; float age = 0, fuze = -1; bool alive = true; bool sanshiki = false; };
// Type 91 aerial torpedo: falls, enters the water (and survives the entry or not), settles to running depth, runs
// straight at 42 knots, arms after ~200 m, and runs out at ~2,000 m.
struct Torpedo {
    V3 pos{}, vel{}; float heading = 0; int owner = -1; Nation side{};
    enum State : uint8_t { Falling, Running, Failed } state = Falling;
    float run = 0, age = 0, maxRun = 2000, speed = 42 * kKnot, armRun = 200;
    int ship = -1;   // fired by a ship (PT boat, destroyer, cruiser), not dropped
    float warhead = 1;   // relative to the aerial torpedo's (Type 93: 490 kg)
    bool alive = true;
};

enum class FxKind : uint8_t { Explosion, Flak, Splash, BigSplash, HitSpark, Smoke, Fireball, MuzzleFlash, DeckHit, WaterImpact, TorpedoHit,
                              Dust, GroundBlast, ShellSplash, GunFlash, Sanshiki };
struct Effect { FxKind kind; V3 pos, vel; float age, life, size; };

struct Debris { Type type; int part; Nation side; V3 pos, vel; Quat rot; V3 omega; float age; bool burning; bool alive; };
struct Chute { V3 pos, vel; float age; Nation side; bool inWater; int aircraft; };

enum class Msg : uint8_t { Info, Good, Bad, Warn, Radio };
struct RadioMsg { float time; std::string text; Msg kind; };

// LSO: the paddles man on the port quarter of the flight deck
enum class Lso : uint8_t { None, Roger, High, Low, Fast, Slow, ComeLeft, ComeRight, Cut, WaveOff, TooHigh, TooLow };
struct LsoState {
    bool active = false; Lso signal = Lso::None; float signalTime = 0;
    int faults = 0, bigFaults = 0; bool cutGiven = false, waveOffGiven = false, passOver = false;
    std::string grade, lastGrade;
    bool lights = false;   // IJN carrier: no LSO, the pilot flies the deck lights (grading is the flight deck officer's)
    float distance = 0, heightErr = 0, lineup = 0, speedErr = 0;
};
const char* lsoName(Lso s);

// groundKills: by the side that did it, any cause; airGround / airTroops: those done from the air (by aircraft)
struct Stats { int groundKills[2]{}, troopLosses[2]{}, airGround[2]{}, airTroops[2]{}, playerGround = 0, kills[2]{}, losses[2]{}, bombsHit = 0, bombsDropped = 0, torpedoesDropped = 0, torpedoHits = 0, traps = 0, bolters = 0, crashes = 0; };

struct AIPilot;

struct World : Environment {
    float time = 0; Rng rng{12345};
    std::vector<std::unique_ptr<Aircraft>> aircraft;
    std::vector<std::unique_ptr<AIPilot>> ai;   // same index as aircraft; null for the player
    std::vector<Ship> ships;
    std::vector<Island> islands;
    std::vector<GroundUnit> units;
    std::vector<AAMount> unitAA;   // the AA emplacements' guns (GroundUnit::aaIndex)
    std::vector<Shell> shells;
    struct Crater { V3 pos; float r; };
    std::vector<Crater> craters;
    std::vector<int> unitGrid; std::vector<int> unitNext; float unitGridTime = -1;   // spatial hash of the ground units
    std::vector<Projectile> bullets;
    std::vector<Bomb> bombs;
    std::vector<Torpedo> torpedoes;
    std::vector<Effect> effects;
    std::vector<Debris> debris;
    std::vector<Chute> chutes;
    std::deque<RadioMsg> radio;
    std::vector<V3> lastHookLocal;
    std::vector<bool> killCounted;
    int player = -1; int carrier = 0;   // carrier: the player's home carrier (the LSO's deck)
    LsoState lso;
    Stats stats;
    bool playerAutopilot = false;
    float fixedDt = 1.0f / 240.0f; float accumulator = 0;

    World();
    ~World() override;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;
    int spawn(Type t, Nation side, const std::string& callsign);
    Aircraft& ac(int i) { return *aircraft[size_t(i)]; }
    const Aircraft& ac(int i) const { return *aircraft[size_t(i)]; }
    Aircraft* playerAc() { return player >= 0 ? aircraft[size_t(player)].get() : nullptr; }
    Ship& carrierShip() { return ships[size_t(carrier)]; }
    const Ship& carrierShip() const { return ships[size_t(carrier)]; }
    int carrierOf(Nation side) const;          // that navy's carrier, -1 if none
    int homeCarrier(const Aircraft& a) const;  // where it took off from / lands (falls back to its navy's carrier)
    int addCarrierGroup(Nation side, V3 pos, float heading, float speedKts, bool battleship = false, bool cruisers = true);   // returns the carrier's ship id
    int addShip(ShipClass c, const std::string& name, V3 pos, float heading, float speedKts);
    int addSurfaceGroup(Nation side, V3 pos, float heading, float speedKts, bool cruisers, bool battleship);   // returns the guide
    int addPtBoats(Nation side, int count, V3 center, float radius);
    int addIsland(const std::string& name, Nation owner, V3 center, float half, uint64_t seed, bool airfield, int style);
    int addUnit(UnitType t, V3 pos, float heading, int island);
    void garrison(int island, uint64_t seed, int infantry, int trucks, int tanks, int parked, bool aa);
    void landingForce(int island, Nation side, uint64_t seed, int infantry, int tanks, int trucks);
    float groundHeight(float x, float z) const;   // terrain height, or 0 (sea level) off the islands
    int islandAt(float x, float z) const;
    float heightAbove(V3 p) const { return p.y - std::max(0.0f, groundHeight(p.x, p.z)); }
    float surfaceY(float x, float z) const;        // what an aircraft must clear: sea, ground, or the tree tops
    Nation playerSide() const { return player >= 0 ? aircraft[size_t(player)]->side : Nation::USN; }
    Msg goodFor(Nation side) const { return side == playerSide() ? Msg::Good : Msg::Bad; }   // news about `side` doing well
    void say(const std::string& text, Msg kind = Msg::Info);

    void update(float frameDt);   // runs fixed steps
    void step(float dt);

    ContactQuery contact(V3 worldPos) const override;
    V3 hookForce(Aircraft& a, V3 hookWorld, V3 hookVel, float dt) override;

    // helpers (also used by AI)
    bool doomed(const Aircraft& a) const;
    float waterHeight(V3 p) const;
    V3 predictImpact(V3 pos, V3 vel, float groundY) const;   // a dropped bomb
    void groundBlast(V3 at, float heKg, int owner, bool bomb);   // bombs, shells and HE on the ground (or in shallows)
    bool unitHitByBullet(GroundUnit& u, const Projectile& p, V3 at);
    int unitAlive(UnitType t, Nation side) const;
    bool isRunway(float x, float z, int* island = nullptr, int* runway = nullptr) const;

private:
    void fireGuns(Aircraft& a, float dt);
    void rearGunner(Aircraft& a, float dt);
    void stepBullets(float dt);
    void stepBombs(float dt);
    void stepTorpedoes(float dt);
    void torpedoHit(Ship& s, V3 at, int owner, float warhead = 1);
    void stepShips(float dt);
    void steerShip(Ship& s, float dt);
    void shipGunnery(Ship& s, float dt);
    void stepShells(float dt);
    void shellHit(Ship& s, const Shell& sh, V3 at);
    void stepAA(AAMount* mounts, size_t n, V3 pos, Quat rot, V3 vel, Nation side, int ownerTag, float dt);
    void stepUnits(float dt);
    void unitFire(GroundUnit& u, float dt);
    void buildUnitGrid();
    void unitDestroyed(GroundUnit& u, int by);
    void stepDebris(float dt);
    void stepLso(float dt);
    void handleEvents(Aircraft& a);
    void flakBurst(V3 at, float heKg, int owner);
    void bombHit(Ship& s, V3 at, float kg, int owner);
    void spawnFx(FxKind k, V3 p, V3 v, float life, float size) { effects.push_back({k, p, v, 0, life, size}); }
};

} // namespace pac
