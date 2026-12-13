#pragma once
// Aircraft: 6-DOF rigid body flown by per-surface aerodynamics, a supercharged radial engine with oil / cooling /
// fuel systems, a pilot with G tolerance, and a component damage model. Damage is not hit points: each part has
// a box in the body frame, a projectile walks through the boxes it crosses (losing penetration as it goes, stopped
// by armour plate), and each part reacts in its own way: holed skin adds drag and loses lift, a nicked spar lowers
// the load the panel can carry, a holed tank leaks (or seals), incendiaries start fires that burn through spars,
// a holed oil system starves the bearings until the engine seizes, cut cables free a control surface, and so on.
#include "Math.hpp"
#include <string>
#include <vector>

namespace pac {

enum class Nation : uint8_t { USN, IJN };
// The four carrier types: Vought F4U-1D Corsair, Douglas SBD-5 Dauntless, Mitsubishi A6M5 Zero, Nakajima B5N2 Kate.
enum class Type : uint8_t { F4U, SBD, A6M, B5N, COUNT };

enum Part : int {
    P_ENGINE, P_PROP, P_OILTANK, P_OILCOOLER, P_FUEL_FUS, P_FUEL_L, P_FUEL_R,
    P_PILOT, P_ARMOR_BACK, P_ARMOR_OIL, P_WINDSCREEN,
    P_WING_IN_L, P_WING_OUT_L, P_WING_IN_R, P_WING_OUT_R,
    P_FUS_FWD, P_FUS_AFT, P_STAB_L, P_STAB_R, P_FIN,
    P_AIL_L, P_AIL_R, P_ELEV_L, P_ELEV_R, P_RUDDER,
    P_CABLE_ELEV, P_CABLE_RUD, P_CABLE_AIL_L, P_CABLE_AIL_R,
    P_HYDRAULICS, P_GEAR_L, P_GEAR_R, P_HOOK,
    P_GUNS_L, P_GUNS_R, P_GUNS_COWL, P_BOMB, P_GUNNER,
    P_COUNT
};
const char* partName(int p);

enum class PartKind : uint8_t {
    Engine, Prop, OilTank, OilCooler, FuelTank, Pilot, Armor, Glass, Panel, Fuselage, ControlSurface, Cable,
    Hydraulics, Gear, Hook, Guns, Bomb, Gunner
};

struct PartDef {
    bool present = false;
    PartKind kind = PartKind::Fuselage;
    Box box{};              // body frame, metres from the centre of gravity
    float resist = 0;       // mm of armour-steel equivalent a projectile loses crossing it
    float armorMM = 0;      // > 0: an armour plate (or bullet-resistant glass), normal along armorAxis
    int armorAxis = 0;
    float hitChance = 1;    // chance a ray through the box actually meets something (cables, prop blades)
    float mass = 0;         // kg lost if the part comes off
    float sparX = 0;        // panels: body x of the main spar (hits near it weaken the structure)
    int parent = -1;        // detaches together with this part
};

enum Ctrl : uint8_t { C_NONE, C_AILERON, C_ELEVATOR, C_RUDDER };

struct SurfaceDef {
    int part = -1;          // structural part that carries the surface (holes / spar / detachment)
    V3 pos{};               // aerodynamic centre, body frame
    V3 fwd{1, 0, 0}, up{0, 1, 0};   // chord direction and normal (span = fwd x up)
    float area = 1, aspect = 6, incidence = 0;
    float clAlpha = 4.8f;   // per radian (finite wing)
    float cl0 = 0.0f, clMax = 1.4f, clMin = -1.0f, cd0 = 0.008f, oswald = 0.8f;
    Ctrl ctrl = C_NONE; float ctrlSign = 1; int ctrlPart = -1, cablePart = -1;
    float ctrlTau = 0.45f;  // equivalent angle of attack per radian of deflection
    float maxDefl = 0.35f;
    bool flap = false;      // carries landing flap
};

enum AmmoKind : uint8_t { A_50_AP, A_50_API, A_50_TR, A_77_BALL, A_77_TR, A_77_INC, A_20_HE, A_20_AP,
                         A_OERLIKON, A_BOFORS, A_5IN_VT, A_FRAG, A_30_BALL, A_30_AP, A_30_TR, A_25MM_HE, A_127_TIME,
                         A_132_TR, A_8CM_TIME, A_127_LA, A_90_VT, A_75_HE, A_37_HE, A_COUNT };
struct AmmoDef {
    const char* name; float mass, mv, caliberMM, pen0; float heKg; float incendiary; bool tracer; float dragK;
};
const AmmoDef& ammoDef(int kind);

struct GunDef {
    V3 pos{};               // muzzle, body frame
    float rof = 12;         // rounds per second
    int ammo = 400;
    int part = -1;          // gun bay part
    float convergence = 275;   // metres (wing guns toe in); 0 = parallel
    bool synchronized = false;
    std::vector<uint8_t> belt;
};

struct EngineDef {
    const char* name = "";
    float powerW = 1.0e6f;          // military power
    float wepW = 0;                 // war emergency power (water injection), 0 = none
    float wepSeconds = 300;
    float critAlt = 5000;           // full-throttle height
    float rpmMax = 2700, rpmIdle = 600;
    int cylinders = 14;
    float propRadius = 1.6f, propGear = 0.5f, propEff = 0.82f, staticThrust = 25000;
    float oilL = 60, bsfc = 0.27f;  // kg/kWh
    float coolingK = 1.0f;
};

// Airframe layout in a few numbers (body frame, metres from the centre of gravity). Parts, surfaces, contacts and
// the 3D model are all built from it.
struct Shape {
    float noseX = 3, tailX = -6, fusHalfW = 0.6f, fusTop = 0.9f, fusBot = -0.9f, cockpitX = 0, eyeY = 1;
    float wingLE = 1.2f, rootChord = 2.6f, tipChord = 1.2f, semiSpan = 6, innerSpan = 2.5f, wingY = -0.5f;
    float leSweep = 0.3f;   // share of the outer-panel taper taken from the leading edge (0: straight LE, 1: straight TE)
    float dihedralInner = 0, dihedralOuter = 0.1f, wingIncidence = 0.02f, washout = 0.03f, camberCl = 0.12f, clMax = 1.5f;
    float stabLE = -5, stabSemi = 2.3f, stabRoot = 1.4f, stabTip = 0.8f, stabY = 0.1f, stabArea = 5, stabIncidence = 0;
    float finH = 1.8f, finChord = 1.5f, finArea = 2.4f;
    float engineLen = 1.5f, cowlR = 0.7f, propX = 3, propR = 1.6f; int blades = 3;
    float mainGearX = 0.5f, gearY = -2, gearTrack = 3.3f, tailGearX = -6, tailGearY = -0.45f;
    Box fusTankBox{};
    float backArmorMM = 0, oilArmorMM = 0, glassMM = 0;
    V3 colorTop{0.2f, 0.25f, 0.35f}, colorBottom{0.8f, 0.8f, 0.8f};
    float chordAt(float z) const;
    float leAt(float z) const;
    float wingYAt(float z) const;
};

struct AircraftDef {
    Type type{}; Nation nation{};
    const char* name = ""; const char* nickname = "";
    float emptyMass = 3000, pilotMass = 90;
    V3 inertia{10000, 20000, 15000};   // roll (x), yaw (y), pitch (z) kg m^2 at design mass
    float designMass = 5000, ultimateG = 11.0f, vne = 210, gearLimit = 80, flapLimit = 72;
    float span = 12, wingArea = 30;
    float parasiteCdA = 0.25f;      // fuselage / cowling / canopy drag area not carried by the surfaces
    float gearCdA = 0.25f, flapCdA = 0.3f, diveBrakeCdA = 0;
    bool fixedGear = false, selfSealing = false, co2Purge = false, extinguisher = false, gSuit = false;
    float stiffQ = 15000;           // dynamic pressure above which the pilot can no longer hold full deflection
    bool hasHook = true;
    float bombKg = 0;
    bool torpedo = false;           // the store is an aerial torpedo (dropped low and slow into the water)
    float approachKt = 75;          // carrier approach IAS, knots
    float wingFoldZ = 0;            // spanwise station of the wing fold (model only), 0 = no fold
    int crew = 1;
    std::vector<uint8_t> gunnerBelt; int gunnerRounds = 0;
    EngineDef engine;
    Shape shape;
    PartDef parts[P_COUNT];
    std::vector<SurfaceDef> surfaces;
    std::vector<GunDef> guns;
    V3 mainGear[2]{}; V3 tailGear{}; V3 hookPoint{}; float gearTravel = 0.35f;
    std::vector<V3> hardPoints;     // wingtips, nose, tail, belly: crash contacts
    V3 eye{};                       // pilot eye point
    V3 gunnerPos{};                 // flexible rear gun (SBD, B5N)
    float tankCap[3]{};             // litres: fuselage, left wing, right wing
};
const AircraftDef& aircraftDef(Type t);

// ---------------- state ----------------
struct Controls {
    float pitch = 0, roll = 0, yaw = 0;    // -1..1 (pitch + = nose up, roll + = right, yaw + = nose right)
    float throttle = 0.7f;                 // 0..1
    float flaps = 0;                       // requested 0..1
    float trimPitch = 0, trimYaw = 0;      // -1..1
    bool gearDown = false, hookDown = false, brakes = false, fire = false, wep = false, cowlOpen = false;
    bool diveBrakes = false, release = false;
};

struct PartState {
    float health = 1;      // 0..1 general integrity (control surfaces, engine block ...)
    float holes = 0;       // m^2 of holes in skin
    float spar = 1;        // panels: remaining spar strength 0..1
    bool detached = false, jammed = false, severed = false;
    float jamAngle = 0;
};

struct Tank { int part; float cap = 0, fuel = 0, leakCm2 = 0, sealedCm2 = 0; float fire = 0; };

struct EngineState {
    bool running = true, seized = false, governorBroken = false, fuelStarved = false;
    float rpm = 0, manifold = 0, power = 0, thrust = 0, cht = 150, oilT = 70, oilP = 80, oil = 0;
    float oilLeakCm2 = 0, wear = 0, cylindersOut = 0, propDamage = 0, coolerDamage = 0, pumpDamage = 0;
    float fire = 0, wepLeft = 0, roughness = 0, starveTimer = 0, propAngle = 0, extinguishers = 0;
};

struct PilotState {
    float health = 1;      // 1 fit, 0 dead
    float gStress = 0, blackout = 0, redout = 0;
    bool dead = false, bailedOut = false;
    float bleed = 0;       // health lost per second
};

struct HitMark { V3 pos; float size; int part; bool burn; };

enum class EvKind : uint8_t { Hit, Fire, Explosion, Detached, PilotHit, PilotKilled, EngineSeized, EngineFire, Extinguished,
                              FuelLeak, OilLeak, CableCut, Overstress, Crash, Ditch, Trap, Bolter, HookBroke, GearCollapse,
                              BailOut, Splash, CylinderOut, GunsOut };
struct DamageEvent { EvKind kind; int part; V3 worldPos; V3 worldVel; std::string text; };

enum class Status : uint8_t { Flying, OnDeck, Trapped, Crashed, Ditched, Sunk };

struct Aircraft;
// What the aircraft can touch (implemented by the world: ocean + carrier decks).
struct ContactQuery {
    enum Kind { None, Water, Deck, Obstacle, Ground };
    Kind kind = None; float depth = 0; V3 normal{0, 1, 0}; V3 surfaceVel{}; int carrier = -1;
    float rough = 0;              // Ground: 0 a graded runway .. 1 broken ground (rolling drag, gear loads)
    const char* what = nullptr;   // Obstacle: what was hit ("the ship", "the trees", ...)
};
struct Environment {
    V3 wind{};   // world air velocity
    virtual ContactQuery contact(V3 worldPos) const { ContactQuery q; if (worldPos.y < 0) { q.kind = ContactQuery::Water; q.depth = -worldPos.y; } return q; }
    // Arresting gear: world force on the hook (zero when no wire is engaged).
    virtual V3 hookForce(Aircraft&, V3 /*hookWorld*/, V3 /*hookVel*/, float /*dt*/) { return {}; }
    virtual ~Environment() = default;
};

struct Projectile {
    V3 pos{}, prev{}, vel{};
    uint8_t kind = 0; int owner = -1; Nation side{};
    float age = 0, maxAge = 4.0f;
    float proximity = 0;     // > 0: VT fuze radius (5in AA)
    bool alive = true;
    float pen() const;       // current penetration, mm
    float energyKJ() const;
};

struct Aircraft {
    const AircraftDef* def = nullptr;
    int id = 0; Nation side{}; std::string callsign;
    Status status = Status::Flying;
    // rigid body
    V3 pos{}, vel{}; Quat rot{}; V3 omega{};   // omega in body frame
    float mass = 0; V3 cgOffset{};
    // control
    Controls ctl; float flapPos = 0, gearPos = 0, hookPos = 0, diveBrakePos = 0;
    float defl[4]{};          // actual aileron, elevator, rudder deflection (rad)
    // systems
    EngineState eng; PilotState pilot; Tank tanks[3]; PartState parts[P_COUNT];
    std::vector<int> ammo; std::vector<float> gunCooldown; std::vector<uint8_t> gunBeltPos;
    bool gunsJammed[8]{}, gunFeedJam[8]{}; float chargeTimer = 0; bool bombAboard = false; int gunnerAmmo = 0; float gunnerCooldown = 0;
    bool hydraulics = true; bool emergencyGearUsed = false;
    // derived each step (for instruments, AI and effects)
    float ias = 0, tas = 0, aoa = 0, slip = 0, gLoad = 1, altitude = 0, vs = 0, rho = 1.225f;
    float stallWarning = 0, buffet = 0, vibration = 0;
    float wingLift[2]{};      // N on the left / right wing for overstress
    int trappedWire = -1; float wirePayout = 0; int carrierId = -1; bool wheelsOnDeck = false; float sinkAtTouch = 0;
    float apPitchI = 0;       // autopilot / AI g-loop integrator
    float apGCmd = 1;         // autopilot / AI rate-limited load-factor demand
    float apThrottleI = 0, apLatI = 0;   // autopilot approach speed and lineup loops
    int homeShip = -1;        // the carrier this aircraft flies from and lands on
    bool parked = false;
    bool wreck = false;     // parked and burnt out / blown apart
    bool torpedoLoad = false; float storeKg = 0;   // what it carries: the type's torpedo, or a bomb (a Kate can carry an 800 kg bomb)      // parked in a revetment on an island airfield: no crew aboard, a ground target
    float wreckTime = 0;
    float timeAlive = 0; int lastAttacker = -1; float lastHitTime = -100; int kills = 0;
    std::vector<HitMark> marks;
    std::vector<DamageEvent> events;   // drained by the world each step
    Rng rng;
    bool smokeOil = false, smokeFuel[3]{}, smokeEngine = false;   // effect flags
    bool windscreenOil = false; float windscreenCracks = 0;

    void init(const AircraftDef& d, int id, Nation side, uint64_t seed);
    void placeFlying(V3 p, float headingRad, float speedMS, float throttle);
    void placeOnDeck(V3 p, float headingRad, V3 deckVel);
    // trim the elevator so the current state holds level flight (used at spawn)
    void autoTrim();

    void step(float dt, const Environment& env);

    // damage
    // Returns false when the ray crossed the bounding volume but met nothing solid.
    bool applyHit(const Projectile& pr, V3 worldEntry, V3 worldDir, int shooter, float now);
    void applyBlast(V3 worldPos, float strength, float radius, int shooter, float now);   // flak / HE
    void startFire(int where);
    void detach(int part, const char* why);
    void bailOut();
    bool useExtinguisher();
    void chargeGuns() { if (chargeTimer <= 0) chargeTimer = 2.0f; }   // hydraulic gun chargers clear feed jams
    bool gunUsable(int i) const;
    float approachSpeed() const;   // carrier approach IAS, m/s

    // queries
    bool alive() const { return status == Status::Flying || status == Status::OnDeck || status == Status::Trapped; }
    bool controllable() const { return alive() && !pilot.dead && !pilot.bailedOut; }
    bool hasPart(int p) const { return def->parts[p].present && !parts[p].detached; }
    V3 forward() const { return rot.rotate({1, 0, 0}); }
    V3 up() const { return rot.rotate({0, 1, 0}); }
    V3 right() const { return rot.rotate({0, 0, 1}); }
    V3 toWorld(V3 body) const { return pos + rot.rotate(body - cgOffset); }
    V3 toBody(V3 world) const { return rot.unrotate(world - pos) + cgOffset; }
    float fuelTotal() const { return tanks[0].fuel + tanks[1].fuel + tanks[2].fuel; }
    int ammoTotal() const { int n = 0; for (int a : ammo) n += a; return n; }
    float totalHoles() const;
    float wingIntegrity(int side) const;   // 0..1, for HUD
    bool onFire() const;
    float burnIntensity() const;
    std::string statusLine() const;        // short damage summary

private:
    void stepSystems(float dt);
    void stepEngine(float dt);
    void stepDamage(float dt);
    void computeForces(const Environment& env, V3& forceBody, V3& momentBody, float dt);
    void contacts(float dt, const Environment& env, V3& forceWorld, V3& momentBody);
    void hitPart(int part, const Projectile& pr, V3 bodyPoint, float severity, bool he, float now);
    void event(EvKind k, int part, V3 bodyPoint, const std::string& text);
    void crash(const char* why, bool water);
    float massNow() const;
};

} // namespace pac
