#include "Mission.hpp"
#include <cstdio>

namespace pac {

const MissionInfo& missionInfo(MissionType t) {
    static const MissionInfo info[] = {
        {MissionType::Scramble, "scramble", "Scramble",
         "Radar has a raid inbound: Vals with a Zero escort. You are spotted aft on the flight deck. Full throttle, half flaps, "
         "and get off the bow; climb to meet them before they reach the push-over point. Stay out of our own flak umbrella. "
         "When the raid is broken up, come back aboard."},
        {MissionType::Intercept, "intercept", "Intercept",
         "You are already up with your wingman at 14,000 ft, vectored onto the raid. Go for the dive bombers first; the Zekes "
         "will try to stop you. Don't turn with a Zeke below 200 knots: dive, extend, come back with speed."},
        {MissionType::Dogfight, "dogfight", "Two Zekes",
         "Two A6M5s are head-on at 10 miles, same altitude. They out-turn you at low speed but their ailerons lock up at "
         "high speed and they burn easily. Your Hellcat is armoured and self-sealing: use it."},
        {MissionType::Recovery, "recovery", "Carrier landing",
         "You are on a long final behind the ship with 40% fuel. Gear down, hook down, flaps down. Fly a flat, slow approach "
         "(82 knots) and follow the LSO's paddles: take the CUT over the ramp and chop the throttle."},
        {MissionType::DamagedRecovery, "damaged", "Shot-up recovery",
         "You took flak over the target. Oil is streaming from the oil cooler, the hydraulics are gone (the emergency bottle "
         "will blow the gear down once) and the right wing is holed. Keep the power low to save the engine and get aboard "
         "before it seizes. No flaps: approach faster."},
        {MissionType::Gunnery, "gunnery", "Damage range",
         "A captured Zeke flies straight and level ahead of you. Watch what each hit does: wing tanks with no self-sealing, "
         "no armour, oil and engine. A new target arrives after each one goes down."},
    };
    return info[int(t) < int(MissionType::COUNT) ? int(t) : 0];
}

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

static void spawnRaid(World& w, Mission& m, V3 center, float heading, int vals, int zeros, float valSkill, float zeroSkill) {
    const V3 fwd{std::cos(heading), 0, std::sin(heading)}, right{-std::sin(heading), 0, std::cos(heading)};
    static const char* valNames[] = {"Val 1", "Val 2", "Val 3", "Val 4", "Val 5", "Val 6", "Val 7", "Val 8", "Val 9"};
    static const char* zeroNames[] = {"Zeke 1", "Zeke 2", "Zeke 3", "Zeke 4", "Zeke 5", "Zeke 6"};
    int lead = -1;
    for (int i = 0; i < vals; ++i) {
        const int id = w.spawn(Type::D3A, Nation::IJN, valNames[i % 9]);
        const int v = i % 3, row = i / 3;
        const V3 off = fwd * (-60.0f * float(v != 0) - 160.0f * float(row)) + right * (v == 1 ? -45.0f : v == 2 ? 45.0f : 0.0f) + V3{0, -15.0f * float(row), 0};
        w.ac(id).placeFlying(center + off, heading, 150 * kKnot, 0.8f);
        auto p = pilotFor(id, Role::DiveBomber, valSkill);
        p->cruiseAlt = center.y; p->home = center - fwd * 20000.0f; p->home.y = 300;
        p->aimJitter = V3{w.rng.normal(), 0, w.rng.normal()} * (1.0f - valSkill) * 0.05f;
        if (i == 0) lead = id; else { p->leader = lead; p->slot = w.ac(lead).rot.unrotate(off); }
        w.ai[size_t(id)] = std::move(p);
        m.raid.push_back(id);
    }
    for (int i = 0; i < zeros; ++i) {
        const int id = w.spawn(Type::A6M, Nation::IJN, zeroNames[i % 6]);
        const V3 off = fwd * (120.0f - 70.0f * float(i)) + right * (i % 2 ? 300.0f : -300.0f) + V3{650, 650, 0} * 0 + V3{0, 600.0f + 40.0f * float(i), 0};
        w.ac(id).placeFlying(center + off, heading, 160 * kKnot, 0.75f);
        auto p = pilotFor(id, Role::Escort, zeroSkill);
        p->cruiseAlt = center.y + 600; p->cruiseIas = 160 * kKnot; p->maxG = 6.5f;
        p->home = center - fwd * 20000.0f;
        if (lead >= 0) { p->leader = lead; p->slot = w.ac(lead).rot.unrotate(off); }
        w.ai[size_t(id)] = std::move(p);
        m.raid.push_back(id);
    }
    m.raidHome = center - fwd * 20000.0f;
}

static int spawnHellcat(World& w, const char* name, V3 pos, float heading, float speedKts, float alt, Role role) {
    const int id = w.spawn(Type::F6F, Nation::USN, name);
    pos.y = alt;
    w.ac(id).placeFlying(pos, heading, speedKts * kKnot, 0.75f);
    auto p = pilotFor(id, role, 0.65f);
    p->cruiseAlt = alt; p->cruiseIas = 170 * kKnot; p->patrolCenter = w.carrierShip().pos; p->maxG = 6.5f;
    p->home = w.carrierShip().pos;
    w.ai[size_t(id)] = std::move(p);
    return id;
}

void setupMission(World& w, Mission& m, MissionType t, uint64_t seed) {
    w = World{};
    w.rng = Rng(seed);
    m = Mission{};
    m.type = t; m.title = missionInfo(t).title;
    const float hdg = 0;   // the ship steams north, into the wind
    w.wind = {-7.0f, 0, 0.8f};
    w.addCarrierGroup({0, 0, 0}, hdg, 28);
    Ship& cv = w.carrierShip();
    const float raidBearing = 285 * kDeg;
    const V3 raidDir{std::cos(raidBearing), 0, std::sin(raidBearing)};
    // the player always gets an AI brain too, so the autopilot / demo mode can fly the aircraft
    auto playerBrain = [&](int id) { auto p = pilotFor(id, Role::Fighter, 0.8f); p->patrolCenter = cv.pos; p->cruiseAlt = 3800; p->cruiseIas = 180 * kKnot; p->maxG = 6.0f; p->home = cv.pos; w.ai[size_t(id)] = std::move(p); };
    switch (t) {
    case MissionType::Scramble: {
        w.player = w.spawn(Type::F6F, Nation::USN, "You");
        w.ac(w.player).placeOnDeck(cv.toWorld({-72, cv.deckY, 0}), cv.heading, cv.velocity());
        w.ac(w.player).ctl.flaps = 0.5f; w.ac(w.player).flapPos = 0.5f;
        playerBrain(w.player);
        m.friends.push_back(spawnHellcat(w, "Red 2", cv.pos + V3{4000, 0, -3000}, 300 * kDeg, 180, 3200, Role::Patrol));
        m.friends.push_back(spawnHellcat(w, "Red 3", cv.pos + V3{-3000, 0, -4000}, 30 * kDeg, 180, 3300, Role::Patrol));
        m.friends.push_back(spawnHellcat(w, "Red 4", cv.pos + V3{2000, 0, 3500}, 200 * kDeg, 180, 3100, Role::Patrol));
        spawnRaid(w, m, cv.pos + raidDir * 30000.0f + V3{0, 3800, 0}, raidBearing + kPi, 6, 4, 0.55f, 0.6f);
        w.say("Fighter Direction: Raid bearing 285, 16 miles, angels 12, Vals and Zekes. Scramble the ready fighter!", Msg::Radio);
        break;
    }
    case MissionType::Intercept: {
        const V3 start = cv.pos + raidDir * 9000.0f;
        w.player = w.spawn(Type::F6F, Nation::USN, "You");
        w.ac(w.player).placeFlying(start + V3{0, 4300, 0}, raidBearing, 185 * kKnot, 0.8f);
        playerBrain(w.player);
        const int wing = spawnHellcat(w, "Red 2", start + V3{-60, 0, -80}, raidBearing, 185, 4300, Role::Fighter);
        w.ai[size_t(wing)]->leader = w.player; w.ai[size_t(wing)]->slot = {-60, 0, -80};
        m.friends.push_back(wing);
        spawnRaid(w, m, cv.pos + raidDir * 24000.0f + V3{0, 3800, 0}, raidBearing + kPi, 6, 4, 0.55f, 0.6f);
        w.say("Fighter Direction: Red flight, raid bearing 285, 7 miles from you, angels 12. Tally-ho when you see them.", Msg::Radio);
        break;
    }
    case MissionType::Dogfight: {
        const V3 start = cv.pos + raidDir * 12000.0f;
        w.player = w.spawn(Type::F6F, Nation::USN, "You");
        w.ac(w.player).placeFlying(start + V3{0, 3000, 0}, raidBearing, 220 * kKnot, 0.85f);
        playerBrain(w.player);
        for (int i = 0; i < 2; ++i) {
            const int id = w.spawn(Type::A6M, Nation::IJN, i ? "Zeke 2" : "Zeke 1");
            w.ac(id).placeFlying(start + raidDir * 9000.0f + V3{0, 3100.0f + 80 * float(i), i ? 120.0f : -120.0f}, raidBearing + kPi, 200 * kKnot, 0.85f);
            auto p = pilotFor(id, Role::Fighter, 0.7f); p->maxG = 6.5f; p->home = start + raidDir * 30000.0f;
            w.ai[size_t(id)] = std::move(p);
            m.raid.push_back(id);
        }
        break;
    }
    case MissionType::Recovery:
    case MissionType::DamagedRecovery: {
        cv.barrierUp = true;
        w.player = w.spawn(Type::F6F, Nation::USN, "You");
        Aircraft& a = w.ac(w.player);
        const bool dmg = t == MissionType::DamagedRecovery;
        a.placeFlying(cv.toWorld({-2600, 0, dmg ? 0.0f : 0.0f}) + V3{0, 140, 0}, cv.heading, 120 * kKnot, 0.45f);
        for (Tank& tk : a.tanks) tk.fuel *= 0.4f;
        if (dmg) {
            a.eng.oilLeakCm2 = 0.45f; a.eng.coolerDamage = 0.4f; a.hydraulics = false;
            a.parts[P_WING_OUT_R].holes = 0.12f; a.parts[P_WING_OUT_R].spar = 0.55f; a.parts[P_AIL_R].health = 0.6f;
            a.marks.push_back({{-0.5f, -0.2f, 4.2f}, 0.4f, P_WING_OUT_R, true});
            a.marks.push_back({{0.1f, -0.25f, 3.6f}, 0.25f, P_WING_OUT_R, false});
            a.marks.push_back({{2.4f, -0.8f, 0.3f}, 0.3f, P_OILCOOLER, true});
            a.windscreenOil = true; a.eng.oil = a.def->engine.oilL * 0.55f;
        }
        playerBrain(w.player);
        w.say(dmg ? "Coral Strait: Red 1, we have you. Ready deck. Bring it aboard, gear and hook down." : "Coral Strait: Red 1, Charlie. Ready deck, wind 42 knots down the deck.", Msg::Radio);
        break;
    }
    case MissionType::Gunnery: {
        const V3 start = cv.pos + raidDir * 8000.0f;
        w.player = w.spawn(Type::F6F, Nation::USN, "You");
        w.ac(w.player).placeFlying(start + V3{0, 2600, 0}, raidBearing, 190 * kKnot, 0.7f);
        playerBrain(w.player);
        m.respawn = 0.01f;
        break;
    }
    default: break;
    }
}

static void spawnDrone(World& w, Mission& m) {
    Aircraft& pl = w.ac(w.player);
    const int id = w.spawn(Type::A6M, Nation::IJN, "Target");
    const Euler e = toEuler(pl.rot);
    const V3 fwd{std::cos(e.heading), 0, std::sin(e.heading)};
    V3 p = pl.pos + fwd * 650.0f; p.y = std::max(pl.pos.y - 40.0f, 800.0f);
    w.ac(id).placeFlying(p, e.heading, 175 * kKnot, 0.7f);
    auto ap = pilotFor(id, Role::Drone, 0.5f);
    ap->home = {e.heading, 0, 0}; ap->cruiseAlt = p.y; ap->cruiseIas = 175 * kKnot;
    w.ai[size_t(id)] = std::move(ap);
    m.raid.push_back(id);
    w.say("Range: target is ahead of you, 700 yards. Cleared hot.", Msg::Radio);
}

void updateMission(World& w, Mission& m, float dt) {
    m.time += dt;
    if (m.over) return;
    Aircraft& pl = w.ac(w.player);
    Ship& cv = w.carrierShip();
    // fighter direction: vectors to the raid while it is alive
    bool anyRaid = false; V3 raidC{}; int n = 0; bool egressing = true;
    for (int id : m.raid) {
        const Aircraft& a = w.ac(id);
        if (!a.alive() || w.doomed(a)) continue;
        anyRaid = true; raidC += a.pos; ++n;
        if (w.ai[size_t(id)] && w.ai[size_t(id)]->state != AIState::Egress) egressing = false;
    }
    if (n) raidC = raidC / float(n);
    if (anyRaid && m.type != MissionType::Gunnery) {
        m.nextVector -= dt;
        if (m.nextVector <= 0) {
            m.nextVector = 45;
            float b, r; bearingRange(pl.pos, raidC, b, r);
            char buf[160];
            std::snprintf(buf, sizeof buf, "Fighter Direction: Red 1, bandits bearing %03.0f from you, %.0f miles, angels %.0f", b, std::max(r, 1.0f), raidC.y / kFoot / 1000.0f);
            if (r > 2.5f) w.say(buf, Msg::Radio);
        }
    }
    const bool raidOver = !m.raid.empty() && (!anyRaid || (egressing && len(raidC - cv.pos) > 15000));
    if (raidOver && !m.raidDone && m.type != MissionType::Gunnery) {
        m.raidDone = true;
        cv.barrierUp = true;
        w.say("Fighter Direction: Raid has turned back. All Red planes, return to base and land.", Msg::Radio);
    }
    // gunnery range: a new target after each kill
    if (m.type == MissionType::Gunnery) {
        bool live = false; for (int id : m.raid) if (!w.doomed(w.ac(id))) live = true;
        if (!live) {
            if (m.respawn < 0) m.respawn = 6.0f;
            m.respawn -= dt;
            if (m.respawn <= 0) { m.respawn = -1; spawnDrone(w, m); }
        }
    }
    // landing
    if (pl.trappedWire >= 0 && pl.tas - len(cv.velocity()) < 2.0f && pl.status != Status::Crashed && !m.landed) {
        m.landed = true; pl.status = Status::Trapped;
        w.say("Coral Strait: Welcome aboard, Red 1.", Msg::Good);
        m.endTimer = 6;
    }
    // outcome
    if (!pl.alive() || pl.pilot.bailedOut || pl.pilot.dead) {
        if (m.endTimer < 0) m.endTimer = 6;
    }
    if (m.endTimer >= 0) {
        m.endTimer -= dt;
        if (m.endTimer <= 0) {
            m.over = true;
            const bool home = m.landed;
            const bool raidOk = m.raid.empty() || m.raidDone || m.type == MissionType::Gunnery;
            const bool shipOk = !cv.sinking && cv.integrity > 0.5f;
            m.success = home && shipOk && (raidOk || m.type == MissionType::Recovery || m.type == MissionType::DamagedRecovery);
            if (pl.pilot.dead) m.result = "Killed in action.";
            else if (pl.status == Status::Ditched) m.result = "Ditched. Picked up by a destroyer.";
            else if (pl.pilot.bailedOut) m.result = "Bailed out. Picked up by a destroyer.";
            else if (pl.status == Status::Crashed) m.result = "Crashed.";
            else if (home) m.result = shipOk ? "Recovered aboard." : "Recovered aboard a burning ship.";
            else m.result = "Mission over.";
        }
    }
}

std::string debrief(const World& w, const Mission& m) {
    const Aircraft& pl = w.ac(w.player);
    const Ship& cv = w.ships[size_t(w.carrier)];
    char buf[1024];
    int lostUSN = w.stats.losses[0], lostIJN = w.stats.losses[1];
    std::snprintf(buf, sizeof buf,
                  "%s\n\nYour kills: %d\nEnemy aircraft destroyed: %d   Our aircraft lost: %d\nBombs dropped on the task group: %d, hits: %d\n"
                  "%s: %d bomb hits, %s\nLanding: %s\nYour aircraft: %s\nFlight time %d:%02d",
                  m.result.c_str(), pl.kills, lostIJN, lostUSN, w.stats.bombsDropped, w.stats.bombsHit, cv.name.c_str(), cv.bombHits,
                  cv.sinking ? "sinking" : cv.integrity > 0.8f ? "fully operational" : cv.integrity > 0.5f ? "damaged" : "badly damaged",
                  w.lso.lastGrade.empty() ? (m.landed ? "trapped" : "none") : w.lso.lastGrade.c_str(), pl.statusLine().c_str(), int(m.time) / 60, int(m.time) % 60);
    return buf;
}

} // namespace pac
