#include "Mission.hpp"
#include <cstdio>
#include <cstring>

namespace pac {

const MissionInfo& missionInfo(MissionType t) {
    static const MissionInfo info[] = {
        {MissionType::DeckLaunch, "launch", "Deck launch",
         "You are spotted at the after end of the flight deck with a full load, the ship steaming into the wind. "
         "Run the engine up against the brakes, half flaps, then brakes off and full power. Keep her straight with "
         "the rudder as the tail comes up and fly her off the bow. Gear up, flaps up, climb to 3,000 feet."},
        {MissionType::Qualification, "qual", "Carrier qualification",
         "One launch and one arrested landing, graded. Take off, climb to the pattern, then come back aboard: "
         "line up well astern, gear, hook and flaps down, a flat approach at the approach speed. On the US deck, "
         "follow the paddles and chop the throttle on the CUT. On the Japanese deck, keep the red lamp level with "
         "the green one and chop the throttle over the round-down yourself."},
        {MissionType::Recovery, "recovery", "Recovery",
         "You are on a long final behind your carrier with the deck ready. Fly the approach, catch a wire."},
        {MissionType::DamagedRecovery, "damaged", "Shot-up recovery",
         "Flak over the target: oil streaming from the cooler, the hydraulics gone (the emergency system will blow "
         "the gear down once), the right wing holed. Keep the power low to save the engine and get aboard before it "
         "seizes. Without flaps you will come in faster."},
        {MissionType::Sortie, "sortie", "Combat sortie",
         "The sortie depends on the aircraft: fighters defend their carrier from a strike, the Dauntless dive-bombs "
         "the Japanese carrier and the Kate torpedoes the American one. Then fly home and land."},
        {MissionType::AirfieldStrike, "airfield", "Airfield strike",
         "Fighters strafe the enemy island airfield, the Dauntless dive-bombs it, the Kate bombs it level from 10,000 "
         "feet with an 800 kg bomb. Parked aircraft, fuel, flak and hangars. Their fighters will scramble."},
        {MissionType::CloseSupport, "cas", "Close air support",
         "Marines are ashore on Kolasa. US pilots support them against the bunkers, tanks and troops in front of the "
         "beachhead; Japanese pilots attack the beachhead itself. Look before you shoot: the two lines are close."},
        {MissionType::AntiShipping, "shipping", "Anti-shipping strike",
         "A cruiser and destroyer force off the enemy island, PT boats about. Bomb or torpedo the biggest ship you can "
         "reach; fighters strafe the PT boats and the destroyers' AA."},
        {MissionType::FreeFlight, "free", "Free flight",
         "Your carrier, a clear sky, nobody shooting. Take off, fly, land, as often as you like."},
    };
    return info[int(t) < int(MissionType::COUNT) ? int(t) : 0];
}

const char* sortieTitle(Type t) {
    switch (t) {
    case Type::F4U: return "CAP: torpedo planes inbound";
    case Type::A6M: return "CAP: dive bombers inbound";
    case Type::SBD: return "Strike: dive-bomb the carrier";
    default: return "Strike: torpedo attack";
    }
}
const char* sortieBriefing(Type t) {
    switch (t) {
    case Type::F4U:
        return "Radar has Kates coming in low with a Zero escort. Launch, climb and get between them and the ship. "
               "Go for the torpedo planes before they reach their drop point; leave the Zekes to the rest of the CAP. "
               "Don't turn with a Zero: dive, extend, come back with speed. Then land aboard.";
    case Type::A6M:
        return "Dauntlesses are coming in high with Corsairs over them. Launch from Amagumo and climb hard: the dive "
               "bombers push over at 14,000 feet. Catch them before the dive or in it. Don't dive with a Corsair, "
               "turn with it. Then land aboard.";
    case Type::SBD:
        return "You lead six Dauntlesses at 14,000 feet, Corsairs above. The Japanese carrier is ahead. Get directly "
               "over her, open the dive flaps and roll into a 70-degree dive; release at about 2,000 feet and pull out "
               "low. Then fly home to Coral Strait and land.";
    default:
        return "You lead six Kates with Zeros as escort against the American carrier. Let down to wave-top height well "
               "out, slow to 150 knots or less, close to 1,000 yards on a course that meets her and drop (no faster than "
               "about 180 knots, no higher than about 300 feet). She will turn toward you. Then fly home to Amagumo and land.";
    }
}

std::string missionTitle(MissionType m, Type t) {
    const bool us = aircraftDef(t).nation == Nation::USN;
    switch (m) {
    case MissionType::Sortie: return sortieTitle(t);
    case MissionType::AirfieldStrike:
        return t == Type::F4U ? "Fighter sweep: strafe Kolasa airfield" : t == Type::SBD ? "Strike: dive-bomb Kolasa airfield"
             : t == Type::A6M ? "Strafe the American field on Matanga" : "Level-bomb the American field on Matanga";
    case MissionType::CloseSupport: return us ? "Close support: Marines ashore on Kolasa" : "Attack the American beachhead on Kolasa";
    case MissionType::AntiShipping:
        return us ? (t == Type::SBD ? "Strike: Japanese cruiser force off Kolasa" : "Strafe: Japanese destroyers and PT boats off Kolasa")
                  : (t == Type::B5N ? "Torpedo the American cruisers off Matanga" : "Strafe: American PT boats off Matanga");
    default: return missionInfo(m).title;
    }
}
std::string missionBriefing(MissionType m, Type t) {
    const bool us = aircraftDef(t).nation == Nation::USN;
    switch (m) {
    case MissionType::Sortie: return sortieBriefing(t);
    case MissionType::AirfieldStrike:
        switch (t) {
        case Type::F4U: return "Four Corsairs, low and fast across Kolasa field. Take out the 25 mm triples around the runway first, then the Zeros "
                               "in their revetments and the fuel. Short bursts, pull out by 300 feet: the trees are taller than they look. "
                               "Zeros will be scrambling. Then home to Coral Strait.";
        case Type::SBD: return "Six Dauntlesses at 14,000 feet over Kolasa field, Corsairs above. Pick a hangar, the fuel dump or the aircraft in "
                               "the revetments, dive at 70 degrees, release at 2,000 feet. Expect 25 mm and 12.7 cm flak and Zeros off the runway.";
        case Type::A6M: return "Four Zeros against the American field on Matanga. Strafe the parked Corsairs and Dauntlesses and the Bofors and "
                               "quad .50s round the strip. American flak is heavy and accurate; go in fast and low and don't make a second pass "
                               "from the same direction. Corsairs will be scrambling.";
        default:        return "Six Kates, each with an 800 kg bomb, in a tight vee at 10,000 feet over Matanga: the lead aimer drops and the rest "
                               "drop on him, as at Pearl Harbor. Hold the run straight and level whatever the 90 mm flak does. Zeros escort.";
        }
    case MissionType::CloseSupport:
        return us ? "The Marines landed on Kolasa at dawn and are held up a few hundred yards inland by bunkers, Type 95 tanks and "
                    "25 mm guns. Help them through: the Japanese positions are on the inland side. Shermans and Marines on the beach "
                    "side are ours. The destroyers offshore are ours too."
                  : "The Americans have landed on Kolasa: Marines, Shermans and trucks on the beach and pushing inland. Attack the "
                    "beachhead, the tanks and the trucks bringing up supplies. Our troops hold the inland side, with the bunkers. "
                    "Corsairs patrol over the beach and the destroyers offshore have good AA.";
    case MissionType::AntiShipping:
        return us ? "A Japanese force (an Agano-class cruiser and Kagero-class destroyers, perhaps more) is off Kolasa, and their "
                    "gyoraitei are out. Our PT boats are going in too. Dauntlesses: the biggest ship. Corsairs: the destroyers' AA "
                    "and the torpedo boats."
                  : "An American cruiser force (a Cleveland, Fletcher-class destroyers, perhaps a heavy cruiser) is off Matanga with "
                    "PT boats about. Kates: torpedo the cruiser, low and slow. Zeros: strafe the PT boats, they are plywood and petrol.";
    default: return missionInfo(m).briefing;
    }
}

Type typeFromKey(const char* key, bool* ok) {
    static const char* keys[] = {"f4u", "sbd", "a6m", "b5n"};
    for (int i = 0; i < int(Type::COUNT); ++i) if (key && !std::strcmp(key, keys[i])) { if (ok) *ok = true; return Type(i); }
    if (ok) *ok = false;
    return Type::F4U;
}
const char* typeKey(Type t) { static const char* keys[] = {"f4u", "sbd", "a6m", "b5n"}; return keys[int(t) % int(Type::COUNT)]; }

void bearingRange(V3 from, V3 to, float& b, float& r) {
    const V3 d = to - from;
    b = std::atan2(d.z, d.x) / kDeg; if (b < 0) b += 360;
    r = std::sqrt(d.x * d.x + d.z * d.z) / 1852.0f;
}

static std::unique_ptr<AIPilot> pilotFor(int id, Role role, float skill) {
    auto p = std::make_unique<AIPilot>();
    p->id = id; p->role = role; p->skill = skill;
    return p;
}

static Nation enemyOf(Nation n) { return n == Nation::USN ? Nation::IJN : Nation::USN; }

// A strike: bombers in vics of three with an escort above and behind, all heading for `target`.
static void spawnStrike(World& w, Mission& m, Nation side, Type bomber, int bombers, int escorts, V3 center, float heading,
                        int targetShip, float bomberSkill, float escortSkill, int leaderOverride, std::vector<int>& out) {
    (void)m;
    const V3 fwd{std::cos(heading), 0, std::sin(heading)}, right{-std::sin(heading), 0, std::cos(heading)};
    const bool torp = bomber == Type::B5N;
    const Type fighter = side == Nation::USN ? Type::F4U : Type::A6M;
    const char* bname = torp ? "Kate" : "Dauntless";
    const char* fname = side == Nation::USN ? "Corsair" : "Zeke";
    const int home = w.carrierOf(side);
    int lead = leaderOverride;
    for (int i = 0; i < bombers; ++i) {
        char nm[32]; std::snprintf(nm, sizeof nm, "%s %d", bname, i + 1 + (leaderOverride >= 0 ? 1 : 0));
        const int id = w.spawn(bomber, side, nm);
        const int k = i + (leaderOverride >= 0 ? 1 : 0);
        const int v = k % 3, row = k / 3;
        const V3 off = fwd * (-50.0f * float(v != 0) - 150.0f * float(row)) + right * (v == 1 ? -40.0f : v == 2 ? 40.0f : 0.0f) + V3{0, -12.0f * float(row), 0};
        w.ac(id).placeFlying(center + off, heading, (torp ? 140 : 150) * kKnot, 0.8f);
        w.ac(id).homeShip = home;
        auto p = pilotFor(id, torp ? Role::TorpedoBomber : Role::DiveBomber, bomberSkill);
        p->cruiseAlt = center.y; p->targetShip = targetShip; p->home = w.ships[size_t(home)].pos; p->joinSide = (i % 2) ? 1.0f : -1.0f;
        p->aimJitter = V3{w.rng.normal(), 0, w.rng.normal()} * (1.0f - bomberSkill) * 0.05f;
        if (lead < 0) lead = id; else { p->leader = lead; p->slot = w.ac(lead).rot.unrotate(off); }
        w.ai[size_t(id)] = std::move(p);
        out.push_back(id);
    }
    for (int i = 0; i < escorts; ++i) {
        char nm[32]; std::snprintf(nm, sizeof nm, "%s %d", fname, i + 1);
        const int id = w.spawn(fighter, side, nm);
        const V3 off = fwd * (100.0f - 80.0f * float(i)) + right * (i % 2 ? 300.0f : -300.0f) + V3{0, 550.0f + 40.0f * float(i), 0};
        w.ac(id).placeFlying(center + off, heading, 165 * kKnot, 0.75f);
        w.ac(id).homeShip = home;
        auto p = pilotFor(id, Role::Escort, escortSkill);
        p->cruiseAlt = center.y + 550; p->cruiseIas = 165 * kKnot; p->maxG = 6.5f;
        p->home = w.ships[size_t(home)].pos; p->patrolCenter = center; p->joinSide = (i % 2) ? 1.0f : -1.0f;
        if (lead >= 0) { p->leader = lead; p->slot = w.ac(lead).rot.unrotate(off); }
        w.ai[size_t(id)] = std::move(p);
        out.push_back(id);
    }
}

static int spawnCap(World& w, Nation side, const char* name, V3 pos, float heading, float alt, float skill) {
    const Type t = side == Nation::USN ? Type::F4U : Type::A6M;
    const int id = w.spawn(t, side, name);
    pos.y = alt;
    w.ac(id).placeFlying(pos, heading, 180 * kKnot, 0.75f);
    const int home = w.carrierOf(side);
    w.ac(id).homeShip = home;
    auto p = pilotFor(id, Role::Patrol, skill);
    p->cruiseAlt = alt; p->cruiseIas = 175 * kKnot; p->patrolCenter = w.ships[size_t(home)].pos; p->maxG = 6.5f;
    p->home = w.ships[size_t(home)].pos; p->patrolRadius = 4000;
    w.ai[size_t(id)] = std::move(p);
    return id;
}

// Fighters scrambling off an island strip: lined up on the runway behind each other, rolling a few seconds apart.
static void scramble(World& w, int island, Nation side, int n, float delay, std::vector<int>& out) {
    const Island& isl = w.islands[size_t(island)];
    if (isl.runways.empty()) return;
    const Runway& rw = isl.runways[0];
    const V3 f = norm(V3{rw.b.x - rw.a.x, 0, rw.b.z - rw.a.z}), r{-f.z, 0, f.x};
    const Type t = side == Nation::USN ? Type::F4U : Type::A6M;
    for (int i = 0; i < n; ++i) {
        char nm[24]; std::snprintf(nm, sizeof nm, "%s %d", side == Nation::USN ? "Blue" : "Chutai", i + 1);
        const int id = w.spawn(t, side, nm);
        V3 pos = rw.a + f * (40.0f + 45.0f * float(i)) + r * ((i % 2) ? 9.0f : -9.0f);
        pos.y = std::max(0.0f, w.groundHeight(pos.x, pos.z));
        Aircraft& a = w.ac(id);
        a.placeOnDeck(pos, rw.heading, {});
        a.ctl.flaps = 0.5f; a.flapPos = 0.5f;
        auto p = pilotFor(id, Role::Patrol, 0.55f);
        p->launchAt = delay + 14.0f * float(n - 1 - i);   // the one in front goes first
        p->recover = false; p->cruiseAlt = 2400; p->cruiseIas = 175 * kKnot; p->maxG = 6.5f;
        p->patrolCenter = isl.center; p->patrolRadius = 5000; p->home = isl.center;
        w.ai[size_t(id)] = std::move(p);
        out.push_back(id);
    }
}

// The player's flight: wingmen in vics of three behind the player, an escort above. Every one goes for the same
// area (or ship) but picks its own target there.
static void strikeFlight(World& w, Mission& m, Nation side, Type type, V3 center, float heading, int wingmen, int escorts, Role role,
                         bool groundAttack, V3 groundPoint, int targetShip, bool bombLoad) {
    const V3 fwd{std::cos(heading), 0, std::sin(heading)}, right{-std::sin(heading), 0, std::cos(heading)};
    const int home = w.carrierOf(side);
    const bool fighter = type == Type::F4U || type == Type::A6M;
    const char* wname = fighter ? (side == Nation::USN ? "Corsair" : "Zeke") : type == Type::SBD ? "Dauntless" : "Kate";
    const float ias = fighter ? 190 * kKnot : (type == Type::B5N ? 140 : 150) * kKnot;
    for (int i = 0; i < wingmen; ++i) {
        char nm[32]; std::snprintf(nm, sizeof nm, "%s %d", wname, i + 2);
        const int id = w.spawn(type, side, nm);
        const int k = i + 1, v = k % 3, row = k / 3;
        const float spread = bombLoad ? 25.0f : 40.0f;   // level bombers fly a tight vee and drop together
        const V3 off = fwd * (-50.0f * float(v != 0) - 150.0f * float(row)) + right * (v == 1 ? -spread : v == 2 ? spread : 0.0f) + V3{0, -12.0f * float(row), 0};
        Aircraft& a = w.ac(id);
        if (bombLoad) { a.torpedoLoad = false; a.storeKg = 800; }
        a.placeFlying(center + off, heading, ias, 0.8f);
        a.homeShip = home;
        auto p = pilotFor(id, role, 0.6f);
        p->cruiseAlt = center.y; p->cruiseIas = ias; p->targetShip = targetShip; p->home = home >= 0 ? w.ships[size_t(home)].pos : center;
        p->groundAttack = groundAttack; p->groundPoint = groundPoint; p->joinSide = (i % 2) ? 1.0f : -1.0f;
        p->leader = w.player; p->slot = w.ac(w.player).rot.unrotate(off); p->state = AIState::Approach;
        p->aimJitter = V3{w.rng.normal(), 0, w.rng.normal()} * 0.4f * 0.05f;
        w.ai[size_t(id)] = std::move(p);
        m.friends.push_back(id);
    }
    const Type ft = side == Nation::USN ? Type::F4U : Type::A6M;
    for (int i = 0; i < escorts; ++i) {
        char nm[32]; std::snprintf(nm, sizeof nm, "%s %d", side == Nation::USN ? "Corsair" : "Zeke", i + 1);
        const int id = w.spawn(ft, side, nm);
        const V3 off = fwd * (100.0f - 80.0f * float(i)) + right * (i % 2 ? 300.0f : -300.0f) + V3{0, 550.0f + 40.0f * float(i), 0};
        w.ac(id).placeFlying(center + off, heading, 165 * kKnot, 0.75f);
        w.ac(id).homeShip = home;
        auto p = pilotFor(id, Role::Escort, 0.6f);
        p->cruiseAlt = center.y + 550; p->cruiseIas = 165 * kKnot; p->maxG = 6.5f;
        p->home = home >= 0 ? w.ships[size_t(home)].pos : center; p->patrolCenter = groundPoint; p->joinSide = (i % 2) ? 1.0f : -1.0f;
        p->leader = w.player; p->slot = w.ac(w.player).rot.unrotate(off);
        w.ai[size_t(id)] = std::move(p);
        m.friends.push_back(id);
    }
}

void setupMission(World& w, Mission& m, MissionType t, Type playerType, uint64_t seed) {
    w = World{};
    w.rng = Rng(seed);
    m = Mission{};
    m.type = t; m.aircraft = playerType;
    m.title = missionTitle(t, playerType);
    m.briefing = missionBriefing(t, playerType);
    const Nation side = aircraftDef(playerType).nation, enemy = enemyOf(side);
    // both task groups steam north at 22 knots into an 8-knot northerly: 30 knots of wind over the deck
    w.wind = {-4.1f, 0, 0.3f};
    const float ijnBearing = 300 * kDeg;
    const V3 ijnDir{std::cos(ijnBearing), 0, std::sin(ijnBearing)};
    const bool ground = t == MissionType::AirfieldStrike || t == MissionType::CloseSupport || t == MissionType::AntiShipping;
    const float sep = t == MissionType::Sortie ? 52000.0f : ground ? 110000.0f : 140000.0f;
    // composition: now and then a battleship in the screen; a torpedo strike meets a destroyer screen only
    Rng comp(seed * 7 + 3);
    const bool usBB = comp.chance(0.2f), ijnBB = comp.chance(0.2f);
    const bool lightUS = t == MissionType::Sortie && playerType == Type::B5N;
    const int usCv = w.addCarrierGroup(Nation::USN, {0, 0, 0}, 0, 22, usBB && !lightUS, !lightUS);
    const int ijnCv = w.addCarrierGroup(Nation::IJN, ijnDir * sep, 0, 22, ijnBB);
    // the islands: Matanga (American: a low coral island with a strip) and Kolasa (Japanese: volcanic, an airfield on
    // the coastal plain). In the ground-war missions the target island lies half way between the task groups.
    const bool usTarget = ground && (t == MissionType::CloseSupport || side == Nation::USN);
    const V3 mid = ijnDir * (sep * 0.5f) + V3{-9000, 0, 0};
    const V3 kolasaPos = ground && usTarget ? mid : ijnDir * sep + V3{-26000, 0, -12000};
    const V3 matangaPos = ground && !usTarget ? mid : V3{-30000, 0, 11000};
    const int kolasa = w.addIsland("Kolasa", Nation::IJN, kolasaPos, 4000, seed * 31 + 1, true, 0);
    const int matanga = w.addIsland("Matanga", Nation::USN, matangaPos, 4000, seed * 31 + 2, true, 1);
    const bool cas = t == MissionType::CloseSupport;
    w.garrison(kolasa, seed + 11, ground && usTarget ? 64 : 24, 6, 3, 12, true);
    w.garrison(matanga, seed + 12, ground && !usTarget ? 40 : 16, 6, 2, 12, true);
    if (cas) w.landingForce(kolasa, Nation::USN, seed + 13, 64, 4, 4);
    const int homeCv = side == Nation::USN ? usCv : ijnCv, enemyCv = side == Nation::USN ? ijnCv : usCv;
    m.homeShip = homeCv; m.targetShip = enemyCv;
    w.carrier = homeCv;
    Ship& cv = w.ships[size_t(homeCv)];
    Ship& foe = w.ships[size_t(enemyCv)];
    w.player = w.spawn(playerType, side, "You");
    Aircraft& pl = w.ac(w.player);
    pl.homeShip = homeCv;
    const char* cvShort = side == Nation::USN ? "Coral Strait" : "Amagumo";
    // the player always gets an AI brain too, so the autopilot can fly the aircraft
    auto brain = [&](Role role) {
        auto p = pilotFor(w.player, role, 0.8f);
        p->patrolCenter = cv.pos; p->cruiseAlt = 1500; p->cruiseIas = 170 * kKnot; p->maxG = 6.0f; p->home = cv.pos;
        p->targetShip = enemyCv; p->launchAt = 2.0f;
        w.ai[size_t(w.player)] = std::move(p);
        return w.ai[size_t(w.player)].get();
    };
    auto onDeck = [&](float x) {
        pl.placeOnDeck(cv.toWorld({x, cv.deckY, 0}), cv.heading, cv.velocity());
        pl.ctl.flaps = 0.5f; pl.flapPos = 0.5f;
    };
    switch (t) {
    case MissionType::DeckLaunch: {
        onDeck(cv.deckAft + 22);
        AIPilot* b = brain(Role::Patrol); b->recover = false;
        m.objectiveText = "Airborne, gear and flaps up, 3,000 ft";
        w.say(std::string(cvShort) + ": Launch aircraft. Wind is 30 knots down the deck.", Msg::Radio);
        break;
    }
    case MissionType::Qualification: case MissionType::FreeFlight: {
        onDeck(cv.deckAft + 22);
        AIPilot* b = brain(Role::Ferry);
        if (t == MissionType::FreeFlight) { b->role = Role::Patrol; b->recover = false; b->cruiseAlt = 1500; }
        m.objectiveText = t == MissionType::Qualification ? "One launch, one arrested landing" : "";
        w.say(std::string(cvShort) + ": Launch aircraft. Wind is 30 knots down the deck.", Msg::Radio);
        break;
    }
    case MissionType::Recovery: case MissionType::DamagedRecovery: {
        cv.barrierUp = true;
        const bool dmg = t == MissionType::DamagedRecovery;
        const float v = pl.approachSpeed() * (dmg ? 1.45f : 1.35f);
        pl.placeFlying(cv.toWorld({cv.deckAft - 1500, 0, 0}) + V3{0, cv.deckY + 4 + 1500 * std::tan(3 * kDeg) + 2, 0}, cv.heading, v, 0.45f);
        pl.ctl.gearDown = !dmg; pl.gearPos = dmg ? 0.0f : 1.0f; pl.ctl.hookDown = true; pl.hookPos = 1;
        pl.ctl.flaps = dmg ? 0.0f : 0.5f; pl.flapPos = pl.ctl.flaps;
        pl.autoTrim();
        for (Tank& tk : pl.tanks) tk.fuel *= 0.35f;
        pl.bombAboard = false;
        if (dmg) {
            pl.eng.oilLeakCm2 = 0.45f; pl.eng.coolerDamage = 0.4f; pl.hydraulics = false;
            pl.parts[P_WING_OUT_R].holes = 0.12f; pl.parts[P_WING_OUT_R].spar = 0.55f; pl.parts[P_AIL_R].health = 0.6f;
            pl.marks.push_back({{-0.5f, pl.def->shape.wingYAt(4.2f), 4.2f}, 0.4f, P_WING_OUT_R, true});
            pl.marks.push_back({{0.1f, pl.def->shape.wingYAt(3.6f), 3.6f}, 0.25f, P_WING_OUT_R, false});
            pl.windscreenOil = true; pl.eng.oil = pl.def->engine.oilL * 0.55f;
        }
        AIPilot* b = brain(Role::Ferry); b->state = AIState::Join;
        m.airborne = true;
        w.say(dmg ? std::string(cvShort) + ": We have you. Ready deck, bring it aboard. Gear and hook down."
                  : std::string(cvShort) + ": Ready deck. Wind 30 knots down the deck. Gear, hook, flaps.", Msg::Radio);
        break;
    }
    case MissionType::Sortie: {
        if (playerType == Type::F4U || playerType == Type::A6M) {
            // defend the carrier: scramble from the deck, the CAP is already up, the strike is inbound
            onDeck(cv.deckAft + 22);
            AIPilot* b = brain(Role::Fighter); b->cruiseAlt = 3500;
            for (int i = 0; i < 3; ++i) {
                char nm[24]; std::snprintf(nm, sizeof nm, "%s %d", side == Nation::USN ? "Red" : "Shotai", i + 2);
                const float ang = float(i) * 2.1f;
                m.friends.push_back(spawnCap(w, side, nm, cv.pos + V3{std::cos(ang) * 3500, 0, std::sin(ang) * 3500}, ang + kPi / 2, side == Nation::USN ? 1800.0f : 3600.0f, 0.6f));
            }
            const V3 from = norm(foe.pos - cv.pos);
            const float hdg = std::atan2(-from.z, -from.x);
            if (side == Nation::USN) {
                spawnStrike(w, m, Nation::IJN, Type::B5N, 6, 4, cv.pos + from * 30000.0f + V3{0, 2800, 0}, hdg, homeCv, 0.55f, 0.6f, -1, m.raid);
                w.say("Fighter Direction: Raid bearing 300, 16 miles, angels 9: Japanese torpedo planes and Zekes. Scramble the ready fighter!", Msg::Radio);
            } else {
                spawnStrike(w, m, Nation::USN, Type::SBD, 6, 4, cv.pos - ijnDir * 26000.0f + V3{0, 4300, 0}, hdg, homeCv, 0.6f, 0.6f, -1, m.raid);
                w.say("Amagumo: American carrier bombers, bearing 120, 14 miles, high. All fighters launch!", Msg::Radio);
            }
            m.objectiveText = "Protect the carrier, then land aboard";
        } else {
            // strike: the player leads the bombers in, the escort above, the enemy CAP waiting
            const V3 toFoe = norm(foe.pos - cv.pos);
            const float hdg = std::atan2(toFoe.z, toFoe.x);
            const bool torp = playerType == Type::B5N;
            const V3 start = foe.pos - toFoe * (torp ? 22000.0f : 19000.0f) + V3{0, torp ? 2800.0f : 4300.0f, 0};
            pl.placeFlying(start, hdg, (torp ? 140 : 150) * kKnot, 0.8f);
            AIPilot* b = brain(torp ? Role::TorpedoBomber : Role::DiveBomber); b->cruiseAlt = start.y; b->state = AIState::Approach;
            spawnStrike(w, m, side, playerType, 5, 4, start, hdg, enemyCv, 0.6f, 0.6f, w.player, m.friends);
            for (int i = 0; i < 4; ++i) {
                char nm[24]; std::snprintf(nm, sizeof nm, "%s %d", enemy == Nation::USN ? "Red" : "Shotai", i + 1);
                const float ang = float(i) * 1.6f;
                m.raid.push_back(spawnCap(w, enemy, nm, foe.pos + V3{std::cos(ang) * 4000, 0, std::sin(ang) * 4000}, ang + kPi / 2, torp ? 2000.0f + 500 * float(i) : 3200.0f + 300 * float(i), 0.6f));
            }
            m.objectiveText = torp ? "Torpedo the American carrier, then land aboard Amagumo" : "Hit the Japanese carrier, then land aboard Coral Strait";
            w.say(torp ? "Amagumo strike leader: American carrier ahead, 12 miles. Attack in sequence. Let down now." : "Strike leader: Japanese carrier 10 miles ahead. Bombers, stand by to push over.", Msg::Radio);
        }
        break;
    }
    case MissionType::AirfieldStrike: case MissionType::CloseSupport: case MissionType::AntiShipping: {
        const bool shipping = t == MissionType::AntiShipping;
        const int tIsl = usTarget ? kolasa : matanga, ownIsl = side == Nation::USN ? matanga : kolasa;
        m.targetIsland = tIsl; m.homeIsland = ownIsl;
        const Island& isl = w.islands[size_t(tIsl)];
        const V3 toHome = norm(V3{cv.pos.x - isl.center.x, 0, cv.pos.z - isl.center.z});
        const V3 perp{-toHome.z, 0, toHome.x};
        const V3 inland{std::cos(isl.beachHeading), 0, std::sin(isl.beachHeading)};
        V3 point = isl.center;
        int tgtShip = -1;
        if (t == MissionType::AirfieldStrike && !isl.runways.empty()) point = (isl.runways[0].a + isl.runways[0].b) * 0.5f;
        if (cas) {
            point = side == Nation::USN ? isl.beach + inland * 260.0f : isl.beach + inland * 60.0f;
            // two Fletchers off the beach, on call
            for (int i = 0; i < 2; ++i) {
                const V3 at = isl.beach - inland * (5200.0f + 900.0f * float(i)) + perp * (i ? 1500.0f : -1500.0f);
                const int d = w.addShip(ShipClass::Fletcher, i ? "USS Parrish (DD)" : "USS Kearsley (DD)", at, isl.beachHeading + kPi / 2, 12);
                Ship& s = w.ships[size_t(d)]; s.order = ShipOrder::Patrol; s.patrolCenter = at; s.patrolRadius = 1200;
            }
        }
        if (shipping) {
            // the force steams up and down 11 km off the island, clear of the reef; its torpedo boats work inshore
            const V3 gpos = isl.center + perp * 11000.0f;
            const int guide = w.addSurfaceGroup(enemy, gpos, std::atan2(toHome.z, toHome.x), 16, comp.chance(0.6f), comp.chance(0.12f));
            int best = guide;
            for (const Ship& s : w.ships) if (s.id >= guide && s.side == enemy && int(s.hull) > int(w.ships[size_t(best)].hull)) best = s.id;
            tgtShip = best; m.targetShip = best;
            w.addPtBoats(enemy, 3, isl.center + perp * 5600.0f, 1200);
            w.addPtBoats(side, 3, gpos + toHome * 6000.0f, 2000);
            point = gpos;
        }
        const bool fighter = playerType == Type::F4U || playerType == Type::A6M;
        const bool level = playerType == Type::B5N && !shipping;
        const float alt = playerType == Type::SBD ? 4300.0f : playerType == Type::B5N ? (level ? 3000.0f : 2800.0f) : 3000.0f;
        const V3 toT = norm(V3{point.x - cv.pos.x, 0, point.z - cv.pos.z});
        const float hdg = std::atan2(toT.z, toT.x);
        const V3 start = V3{point.x, alt, point.z} - toT * 15000.0f;
        const Role role = fighter ? Role::Strafer : playerType == Type::SBD ? Role::DiveBomber : level ? Role::LevelBomber : Role::TorpedoBomber;
        if (level) { pl.torpedoLoad = false; pl.storeKg = 800; }
        pl.placeFlying(start, hdg, (fighter ? 190 : playerType == Type::B5N ? 140 : 150) * kKnot, 0.8f);
        AIPilot* b = brain(role);
        b->cruiseAlt = alt; b->state = AIState::Approach; b->targetShip = tgtShip;
        b->groundAttack = !shipping; b->groundPoint = point; b->cruiseIas = (fighter ? 190 : 150) * kKnot;
        strikeFlight(w, m, side, playerType, start, hdg, fighter ? 3 : 5, fighter ? 2 : 4, role, !shipping, point, tgtShip, level);
        // the defence: a standing patrol over the target and fighters scrambling off the enemy's strip
        for (int i = 0; i < 2; ++i) {
            char nm[24]; std::snprintf(nm, sizeof nm, "%s %d", enemy == Nation::USN ? "Red" : "Shotai", i + 1);
            const float ang = float(i) * 1.7f;
            const int id = spawnCap(w, enemy, nm, point + V3{std::cos(ang) * 3000, 0, std::sin(ang) * 3000}, ang + kPi / 2, 2200.0f + 500.0f * float(i), 0.55f);
            if (AIPilot* p = w.ai[size_t(id)].get()) { p->patrolCenter = point; p->patrolRadius = 3500; p->recover = false; }
            m.raid.push_back(id);
        }
        const int enemyIsl = enemy == Nation::USN ? matanga : kolasa;
        scramble(w, enemyIsl, enemy, 4, 150.0f, m.raid);
        m.needKills = t == MissionType::AirfieldStrike ? 6 : cas ? 5 : 3;
        m.objectiveText = shipping ? (fighter ? "Strafe the destroyers and torpedo boats, then land" : "Hit the biggest ship you can reach, then land")
                        : cas ? (side == Nation::USN ? "Break the Japanese line in front of the Marines, then land" : "Hit the American beachhead, then land")
                              : "Destroy aircraft, fuel and guns on the airfield, then land";
        char buf[200];
        float br, rg; bearingRange(pl.pos, point, br, rg);
        std::snprintf(buf, sizeof buf, "%s: target bearing %03.0f, %.0f miles. %s", side == Nation::USN ? "Strike leader" : "Chutai leader", br, rg,
                      shipping ? "Look for the cruiser." : cas ? "Watch the smoke for the front line." : "Flak will be heavy over the strip.");
        w.say(buf, Msg::Radio);
        break;
    }
    default: break;
    }
}

void updateMission(World& w, Mission& m, float dt) {
    m.time += dt;
    if (m.over) return;
    Aircraft& pl = w.ac(w.player);
    Ship& cv = w.ships[size_t(m.homeShip)];
    const Nation side = pl.side;
    // fighter direction: vectors to the raid while it is alive
    bool anyRaid = false; V3 raidC{}; int n = 0;
    for (int id : m.raid) {
        const Aircraft& a = w.ac(id);
        if (!a.alive() || w.doomed(a) || a.status != Status::Flying) continue;
        anyRaid = true; raidC += a.pos; ++n;
    }
    if (n) raidC = raidC / float(n);
    const bool defending = m.type == MissionType::Sortie && (m.aircraft == Type::F4U || m.aircraft == Type::A6M);
    if (anyRaid && defending) {
        m.nextVector -= dt;
        if (m.nextVector <= 0) {
            m.nextVector = 45;
            float b, r; bearingRange(pl.pos, raidC, b, r);
            char buf[160];
            std::snprintf(buf, sizeof buf, "%s: bandits bearing %03.0f from you, %.0f miles, angels %.0f", side == Nation::USN ? "Fighter Direction" : "Amagumo",
                          b, std::max(r, 1.0f), raidC.y / kFoot / 1000.0f);
            if (r > 2.5f) w.say(buf, Msg::Radio);
        }
    }
    // raid broken up: no enemy bomber still carrying its store
    bool storesLeft = false;
    for (int id : m.raid) { const Aircraft& a = w.ac(id); if (a.alive() && !w.doomed(a) && a.bombAboard && a.status == Status::Flying) storesLeft = true; }
    if (defending && !m.raidDone && !storesLeft && m.time > 30) {
        m.raidDone = true; cv.barrierUp = true;
        w.say(side == Nation::USN ? "Fighter Direction: Raid is retiring. All Red planes, return to base and land." : "Amagumo: The American planes are retiring. All aircraft, return and land.", Msg::Radio);
    }
    // strike: our stores delivered
    if (m.type == MissionType::Sortie && !defending && !m.raidDone && !pl.bombAboard) {
        m.raidDone = true;
        w.say(m.aircraft == Type::B5N ? "Strike leader: all aircraft, rendezvous and return to Amagumo." : "Strike leader: rendezvous east of the target, return to base.", Msg::Radio);
    }
    // milestones
    if (!m.airborne && pl.status == Status::Flying && pl.altitude > 20) { m.airborne = true; w.say("Airborne.", Msg::Info); }
    if (m.type == MissionType::DeckLaunch && !m.objective && pl.status == Status::Flying && pl.altitude > 3000 * kFoot && pl.gearPos < 0.05f && pl.flapPos < 0.05f) {
        m.objective = true; m.success = true; m.endTimer = 8;
        w.say("Launch complete. Nicely done.", Msg::Good);
    }
    if (pl.trappedWire >= 0 && pl.status == Status::Trapped && len(pl.vel - cv.velocity()) < 2.0f && !m.landed && pl.homeShip == cv.id) {
        m.landed = true;
        w.say(side == Nation::USN ? "Coral Strait: Welcome aboard." : "Amagumo: Landing confirmed. Well done.", Msg::Good);
        if (m.type != MissionType::FreeFlight) m.endTimer = 6;
    }
    const bool groundMission = m.type == MissionType::AirfieldStrike || m.type == MissionType::CloseSupport || m.type == MissionType::AntiShipping;
    if (groundMission) {
        if (!m.objective) {
            const int enemy = 1 - int(side);
            int score = w.stats.airGround[int(side)];
            if (m.type == MissionType::CloseSupport) score += w.stats.airTroops[int(side)] / 3;
            (void)enemy;
            bool done = score >= m.needKills;
            if (m.type == MissionType::AntiShipping) {
                const Ship& ts = w.ships[size_t(m.targetShip)];
                int hits = 0;
                for (const Ship& s : w.ships) if (s.side != side && !s.carrier) hits += s.bombHits + s.torpedoHits + (s.sinking ? 2 : 0);
                done = ts.bombHits + ts.torpedoHits > 0 || ts.sinking || hits >= 3;
            }
            if (done) {
                m.objective = true;
                w.say(side == Nation::USN ? "Strike leader: Good work, target's hit. Rendezvous and head for home." : "Chutai leader: Target hit. Re-form and return.", Msg::Good);
            }
        }
        // home to the carrier, or down on one of our own strips
        int isl = -1;
        if (!m.landed && pl.status == Status::OnDeck && pl.carrierId < 0 && m.airborne && w.isRunway(pl.pos.x, pl.pos.z, &isl) &&
            w.islands[size_t(isl)].owner == side && len(pl.vel) < 3.0f) {
            m.landed = true; m.endTimer = 6;
            w.say(std::string(w.islands[size_t(isl)].name) + " tower: Down and safe. Taxi clear.", Msg::Good);
        }
    }
    if (m.type == MissionType::FreeFlight && m.landed && pl.status == Status::Trapped && m.endTimer < 0) m.landed = false;   // land as often as you like
    // outcome
    if (!pl.alive() || pl.pilot.bailedOut || pl.pilot.dead) { if (m.endTimer < 0) m.endTimer = 6; }
    if (m.endTimer >= 0) {
        m.endTimer -= dt;
        if (m.endTimer <= 0) {
            m.over = true;
            const bool shipOk = !cv.sinking && cv.integrity > 0.5f;
            switch (m.type) {
            case MissionType::DeckLaunch: m.success = m.objective; break;
            case MissionType::Sortie: m.success = m.landed && (defending ? shipOk : w.ships[size_t(m.targetShip)].bombHits + w.ships[size_t(m.targetShip)].torpedoHits > 0); break;
            case MissionType::AirfieldStrike: case MissionType::CloseSupport: case MissionType::AntiShipping: m.success = m.landed && m.objective; break;
            default: m.success = m.landed; break;
            }
            if (pl.pilot.dead) m.result = "Killed in action.";
            else if (pl.status == Status::Ditched) m.result = "Ditched. Picked up by a destroyer.";
            else if (pl.pilot.bailedOut) m.result = "Bailed out.";
            else if (pl.status == Status::Crashed) m.result = "Crashed.";
            else if (m.landed && pl.carrierId < 0 && pl.trappedWire < 0) m.result = "Landed ashore.";
            else if (m.landed) m.result = shipOk ? "Recovered aboard." : "Recovered aboard a burning ship.";
            else if (m.objective) m.result = "Launch complete.";
            else m.result = "Mission over.";
        }
    }
}

std::string debrief(const World& w, const Mission& m) {
    const Aircraft& pl = w.ac(w.player);
    const Ship& home = w.ships[size_t(m.homeShip)];
    const Ship& foe = w.ships[size_t(m.targetShip)];
    auto shipState = [](const Ship& s) {
        return s.sinking ? "sinking" : s.integrity > 0.85f ? "fully operational" : s.integrity > 0.5f ? "damaged" : "badly damaged";
    };
    const int us = int(pl.side), them = 1 - us;
    char buf[1800];
    std::snprintf(buf, sizeof buf,
                  "%s\n\nAircraft: %s\nYour kills: %d\n%s aircraft destroyed: %d   %s aircraft lost: %d\n"
                  "Bombs dropped: %d (hits on ships %d)   Torpedoes dropped: %d (hits %d)\n"
                  "%s: %d bomb hits, %d torpedo hits, %s\n%s: %d bomb hits, %d torpedo hits, %s\n"
                  "Ground targets destroyed: %d by us (%d from the air, %d yours), %d of ours lost\nTroops lost: %d American, %d Japanese (%d to our aircraft)\n"
                  "Landing: %s\nYour aircraft: %s\nFlight time %d:%02d",
                  m.result.c_str(), pl.def->name, pl.kills, them == int(Nation::USN) ? "American" : "Japanese", w.stats.losses[them],
                  us == int(Nation::USN) ? "American" : "Japanese", w.stats.losses[us],
                  w.stats.bombsDropped, w.stats.bombsHit, w.stats.torpedoesDropped, w.stats.torpedoHits,
                  home.name.c_str(), home.bombHits, home.torpedoHits, shipState(home), foe.name.c_str(), foe.bombHits, foe.torpedoHits, shipState(foe),
                  w.stats.groundKills[us], w.stats.airGround[us], w.stats.playerGround, w.stats.groundKills[them], w.stats.troopLosses[int(Nation::USN)], w.stats.troopLosses[int(Nation::IJN)], w.stats.airTroops[us],
                  w.lso.lastGrade.empty() ? (m.landed ? "trapped" : "none") : w.lso.lastGrade.c_str(), pl.statusLine().c_str(), int(m.time) / 60, int(m.time) % 60);
    return buf;
}

} // namespace pac
