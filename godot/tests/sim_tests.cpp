// Simulation tests: flight model numbers against period figures, the damage model's behaviour (armour, tanks,
// fires, oil, structure), carrier operations (deck launches, flown approaches and arrested landings on both navies'
// carriers), torpedoes and dive bombing, and full AI sorties.
#include "Mission.hpp"
#include <cmath>
#include <cstdio>

using namespace pac;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
#define CHECKV(c, v) do { if (!(c)) { std::printf("FAIL line %d: %s (value %g)\n", __LINE__, #c, double(v)); ++failures; } } while (0)

static const float dt = 1.0f / 240.0f;

// Hold wings level and altitude (simple test pilot).
static void holdLevel(Aircraft& a, float alt) {
    const Euler e = toEuler(a.rot);
    a.ctl.roll = clampf(-2.0f * e.bank - 0.5f * a.omega.x, -1, 1);
    a.apPitchI = clampf(a.apPitchI + (alt - a.pos.y) * 0.00002f - a.vel.y * 0.0001f, -1, 1);
    a.ctl.pitch = clampf(a.apPitchI + 0.004f * (alt - a.pos.y) - 0.03f * a.vel.y, -1, 1);
    a.ctl.yaw = clampf(3.0f * a.slip, -1, 1);
}

static float topSpeed(Type t, float alt) {
    Environment env; Aircraft a; a.init(aircraftDef(t), 1, aircraftDef(t).nation, 3);
    a.placeFlying({0, alt, 0}, 0, 120, 1);
    for (int i = 0; i < 240 * 150; ++i) { holdLevel(a, alt); a.step(dt, env); }
    return a.tas / kKnot;
}

// A round fired straight at body point `target` from `dirBody`.
static bool shoot(Aircraft& a, int ammo, V3 target, V3 dirBody, float range = 200) {
    Projectile p; p.kind = uint8_t(ammo); p.owner = 99;
    const AmmoDef& am = ammoDef(ammo);
    const float v = am.mv - range * 0.6f;
    const V3 dw = a.rot.rotate(norm(dirBody));
    p.vel = dw * v;
    return a.applyHit(p, a.toWorld(target) - dw * 11.0f, dw, 99, 0);
}

static const char* nm(Type t) { return aircraftDef(t).nickname; }

static void flightModel() {
    const float f4uSL = topSpeed(Type::F4U, 300), f4uHigh = topSpeed(Type::F4U, 6500);
    const float a6mSL = topSpeed(Type::A6M, 300), a6mHigh = topSpeed(Type::A6M, 5500);
    const float sbd = topSpeed(Type::SBD, 4200), b5n = topSpeed(Type::B5N, 3600);
    std::printf("  top speeds (kt TAS, military power, stores aboard): F4U %.0f SL / %.0f @21kft, A6M %.0f SL / %.0f @18kft, SBD %.0f @14kft, B5N %.0f @12kft\n",
                f4uSL, f4uHigh, a6mSL, a6mHigh, sbd, b5n);
    CHECKV(f4uSL > 275 && f4uSL < 315, f4uSL);
    CHECKV(f4uHigh > 335 && f4uHigh < 375, f4uHigh);
    CHECKV(a6mSL > 240 && a6mSL < 270, a6mSL);
    CHECKV(a6mHigh > 295 && a6mHigh < 320, a6mHigh);
    CHECKV(sbd > 195 && sbd < 235, sbd);
    CHECKV(b5n > 180 && b5n < 215, b5n);
    CHECK(f4uHigh > a6mHigh && f4uSL > a6mSL);   // the Corsair is faster everywhere
    // trimmed at spawn: holds level hands-off for 20 s, every type
    for (int k = 0; k < int(Type::COUNT); ++k) {
        const Type t = Type(k);
        Environment env; Aircraft a; a.init(aircraftDef(t), 1, aircraftDef(t).nation, 3);
        a.placeFlying({0, 2000, 0}, 0, a.approachSpeed() * 2.1f, 0.55f);
        for (int i = 0; i < 240 * 20; ++i) { a.ctl.roll = clampf(-2.0f * toEuler(a.rot).bank, -1, 1); a.step(dt, env); }
        if (std::fabs(a.pos.y - 2000) > 150) std::printf("  %s drifted to %.0f m\n", nm(t), a.pos.y);
        CHECKV(std::fabs(a.pos.y - 2000) < 150, a.pos.y);
    }
    // the roll rate falls off at high speed, and much more for the Zero
    auto rollRate = [](Type t, float kt) {
        Environment env; Aircraft a; a.init(aircraftDef(t), 1, aircraftDef(t).nation, 3);
        a.placeFlying({0, 3000, 0}, 0, kt * kKnot, 0.8f);
        float p = 0; for (int i = 0; i < 240 * 2; ++i) { a.ctl.roll = 1; a.step(dt, env); p = std::max(p, a.omega.x); }
        return p / kDeg;
    };
    const float z200 = rollRate(Type::A6M, 200), z330 = rollRate(Type::A6M, 330), c330 = rollRate(Type::F4U, 330);
    std::printf("  roll rates (deg/s): Zero 200kt %.0f, Zero 330kt %.0f, Corsair 330kt %.0f\n", z200, z330, c330);
    CHECK(z330 < z200 * 0.75f);
    CHECK(c330 > z330);
    // clean, idle, too slow: it stalls and loses height
    {
        Environment env; Aircraft a; a.init(aircraftDef(Type::F4U), 1, Nation::USN, 3);
        a.placeFlying({0, 2000, 0}, 0, 75 * kKnot, 0.0f); a.ctl.throttle = 0;
        float sw = 0; for (int i = 0; i < 240 * 8; ++i) { holdLevel(a, 2000); a.step(dt, env); sw = std::max(sw, a.stallWarning); }
        CHECK(sw > 0.5f);
        CHECKV(a.pos.y < 1960, a.pos.y);
    }
    // the SBD's dive flaps hold a 70-degree dive near 250 kt
    {
        Environment env; Aircraft a; a.init(aircraftDef(Type::SBD), 1, Nation::USN, 3);
        a.placeFlying({0, 4300, 0}, 0, 130 * kKnot, 0.2f);
        a.ctl.diveBrakes = true; a.ctl.throttle = 0.2f;
        a.rot = fromEuler(0, -70 * kDeg, 0); a.vel = a.forward() * (130 * kKnot);
        float vmax = 0;
        for (int i = 0; i < 240 * 25 && a.pos.y > 800; ++i) {
            const Euler e = toEuler(a.rot);
            a.ctl.pitch = clampf(1.5f * (-70 * kDeg - e.pitch) - 0.2f * a.omega.z, -1, 1);
            a.ctl.roll = clampf(-2.0f * e.bank - 0.5f * a.omega.x, -1, 1);
            a.step(dt, env); vmax = std::max(vmax, a.ias);
        }
        std::printf("  SBD 70-degree dive, flaps open: %.0f kt IAS\n", vmax / kKnot);
        CHECKV(vmax > 210 * kKnot && vmax < 290 * kKnot, vmax / kKnot);
    }
}

static void structure() {
    Environment env;
    // a full-stick pull at 400 kt takes the wings off; at 250 kt it does not
    for (float kt : {250.0f, 400.0f}) {
        Aircraft a; a.init(aircraftDef(Type::F4U), 1, Nation::USN, 3);
        a.placeFlying({0, 3000, 0}, 0, kt * kKnot, 0.8f);
        bool broke = false; float g = 0;
        for (int i = 0; i < 240 * 2; ++i) { a.ctl.pitch = 1; a.step(dt, env); g = std::max(g, a.gLoad); for (auto& e : a.events) broke |= e.kind == EvKind::Overstress; a.events.clear(); }
        CHECKV(broke == (kt > 300), g);
    }
    // losing the right outer wing: it rolls hard to the right and loses the panel's mass
    {
        Aircraft a; a.init(aircraftDef(Type::A6M), 1, Nation::IJN, 3);
        a.placeFlying({0, 3000, 0}, 0, 100, 0.8f);
        for (int i = 0; i < 240; ++i) a.step(dt, env);
        const float m0 = a.mass;
        a.detach(P_WING_OUT_R, "test");
        CHECK(a.parts[P_AIL_R].detached);
        for (int i = 0; i < 240 * 2; ++i) { a.ctl.roll = 0; a.step(dt, env); }
        const float bank = toEuler(a.rot).bank / kDeg;
        CHECKV(bank > 45 || bank < -150, bank);
        CHECK(a.mass < m0 - 50);
    }
    // overspeed in a dive: flutter damage
    {
        Aircraft a; a.init(aircraftDef(Type::A6M), 1, Nation::IJN, 3);
        a.placeFlying({0, 5000, 0}, 0, 200, 1);
        a.rot = fromEuler(0, -60 * kDeg, 0); a.vel = a.forward() * 200.0f;
        bool flutter = false;
        for (int i = 0; i < 240 * 10; ++i) { a.ctl.pitch = 0; a.step(dt, env); for (auto& e : a.events) flutter |= e.text.find("flutter") != std::string::npos; a.events.clear(); }
        CHECK(flutter);
    }
}

static void ballistics() {
    // 7.7 mm from dead astern: the Corsair's seat armour stops it, the Zero's pilot has none
    int usHurt = 0, zeroHurt = 0;
    for (int k = 0; k < 20; ++k) {
        Aircraft h; h.init(aircraftDef(Type::F4U), 1, Nation::USN, 100 + k);
        h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        for (int s = 0; s < 5; ++s) shoot(h, A_77_BALL, center(h.def->parts[P_PILOT].box), {1, 0, 0});
        if (h.pilot.health < 1) ++usHurt;
        Aircraft z; z.init(aircraftDef(Type::A6M), 1, Nation::IJN, 100 + k);
        z.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        for (int s = 0; s < 5; ++s) shoot(z, A_77_BALL, center(z.def->parts[P_PILOT].box), {1, 0, 0});
        if (z.pilot.health < 1) ++zeroHurt;
    }
    std::printf("  7.7mm x5 from astern: Corsair pilot hurt %d/20, Zero pilot hurt %d/20\n", usHurt, zeroHurt);
    CHECK(usHurt == 0);
    CHECK(zeroHurt >= 15);
    // .50 AP gets through the seat armour from close astern
    {
        int hurt = 0;
        for (int k = 0; k < 20; ++k) {
            Aircraft h; h.init(aircraftDef(Type::F4U), 1, Nation::USN, 300 + k); h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
            for (int s = 0; s < 4; ++s) shoot(h, A_50_AP, center(h.def->parts[P_PILOT].box), {1, 0, 0}, 50);
            if (h.pilot.health < 1) ++hurt;
        }
        CHECK(hurt >= 10);
    }
    // incendiaries into wing tanks: the unprotected Kate and Zero burn far more readily than the self-sealing SBD
    int zf = 0, kf = 0, sf = 0;
    for (int k = 0; k < 300; ++k) {
        for (Type t : {Type::A6M, Type::B5N, Type::SBD}) {
            Aircraft a; a.init(aircraftDef(t), 1, aircraftDef(t).nation, 1000 + k);
            a.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
            for (Tank& tk : a.tanks) tk.fuel *= 0.6f;
            const V3 c = center(a.def->parts[P_FUEL_L].box);
            shoot(a, A_50_API, c + V3{0, 0.06f, 0}, {0.9f, -0.35f, 0});
            if (a.tanks[1].fire > 0) (t == Type::A6M ? zf : t == Type::B5N ? kf : sf)++;
        }
    }
    std::printf("  one .50 API into a wing tank: Zero fire %d/300, Kate fire %d/300, Dauntless fire %d/300\n", zf, kf, sf);
    CHECK(zf > 1.6f * sf && zf > 45);
    CHECK(kf > 1.6f * sf);
    // self-sealing: the SBD's tank closes the holes, the Zero's keeps pouring fuel
    {
        Environment env;
        Aircraft h; h.init(aircraftDef(Type::SBD), 1, Nation::USN, 5); h.placeFlying({0, 3000, 0}, 0, 85, 0.8f);
        Aircraft z; z.init(aircraftDef(Type::A6M), 1, Nation::IJN, 5); z.placeFlying({0, 3000, 0}, 0, 120, 0.7f);
        for (int s = 0; s < 3; ++s) { shoot(h, A_50_AP, center(h.def->parts[P_FUEL_R].box) - V3{0, 0.1f, 0}, {1, -0.2f, 0}); shoot(z, A_50_AP, center(z.def->parts[P_FUEL_R].box) - V3{0, 0.1f, 0}, {1, -0.2f, 0}); }
        const float h0 = h.tanks[2].fuel, z0 = z.tanks[2].fuel;
        for (int i = 0; i < 240 * 60; ++i) { holdLevel(h, 3000); holdLevel(z, 3000); h.step(dt, env); z.step(dt, env); }
        const float hLoss = h0 - h.tanks[2].fuel, zLoss = z0 - z.tanks[2].fuel;
        std::printf("  60 s after three .50 holes: Dauntless lost %.1f L, Zero lost %.1f L from the tank\n", hLoss, zLoss);
        CHECK(h.tanks[2].sealedCm2 < 0.01f);
        CHECK(zLoss > 3 * hLoss);
    }
    // 20 mm HE in a wing: big holes, a damaged spar
    {
        Aircraft h; h.init(aircraftDef(Type::F4U), 1, Nation::USN, 9); h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        const Box& b = h.def->parts[P_WING_OUT_L].box;
        shoot(h, A_20_HE, {h.def->parts[P_WING_OUT_L].sparX, center(b).y, center(b).z}, {0.3f, -1, 0});
        CHECK(h.parts[P_WING_OUT_L].holes > 0.02f);
        CHECK(h.parts[P_WING_OUT_L].spar < 0.95f);
    }
    // an armour plate turns a glancing round
    {
        Aircraft h; h.init(aircraftDef(Type::F4U), 1, Nation::USN, 9); h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        const V3 c = center(h.def->parts[P_ARMOR_BACK].box);
        Projectile p; p.kind = A_50_AP; p.vel = V3{0.15f, 0, 1} * 800.0f;
        const V3 dw = h.rot.rotate(norm(V3{0.15f, 0, 1}));
        h.applyHit(p, h.toWorld(c) - dw * 11.0f, dw, 3, 0);
        bool rico = false; for (auto& e : h.events) rico |= e.text.find("ricochet") != std::string::npos;
        CHECK(rico);
    }
}

static void systems() {
    Environment env;
    auto seizeTime = [&](float leak, float throttle) {
        Aircraft a; a.init(aircraftDef(Type::F4U), 1, Nation::USN, 3);
        a.placeFlying({0, 2000, 0}, 0, 130, throttle);
        a.eng.oilLeakCm2 = leak;
        for (int i = 0; i < 240 * 900; ++i) { holdLevel(a, 2000); a.step(dt, env); if (a.eng.seized) return float(i) * dt; }
        return 900.0f;
    };
    const float fast = seizeTime(1.5f, 1.0f), slow = seizeTime(0.3f, 0.5f), none = seizeTime(0, 1.0f);
    std::printf("  engine seizure: 1.5cm2 leak at full power %.0f s, 0.3cm2 at half power %.0f s, no leak %.0f s\n", fast, slow, none);
    CHECK(fast < 300);
    CHECK(slow > fast * 1.8f);
    CHECK(none >= 900);
    {
        Aircraft z; z.init(aircraftDef(Type::A6M), 1, Nation::IJN, 3);
        Aircraft h; h.init(aircraftDef(Type::F4U), 1, Nation::USN, 3);
        h.placeFlying({0, 4000, 0}, 0, 150, 1); z.placeFlying({0, 4000, 0}, 0, 150, 1);
        for (int i = 0; i < 240 * 4; ++i) { h.ctl.pitch = 0.75f; z.ctl.pitch = 0.6f; h.step(dt, env); z.step(dt, env); }
        std::printf("  4 s pull: Corsair pilot blackout %.2f at %.1f g, Zero pilot blackout %.2f at %.1f g\n", h.pilot.blackout, h.gLoad, z.pilot.blackout, z.gLoad);
        CHECK(z.pilot.blackout > 0.3f || z.gLoad < 5);
    }
    {
        float pitch[2];
        for (int k = 0; k < 2; ++k) {
            Aircraft a; a.init(aircraftDef(Type::F4U), 1, Nation::USN, 3);
            a.placeFlying({0, 3000, 0}, 0, 120, 0.7f);
            a.parts[P_CABLE_ELEV].severed = true;
            for (int i = 0; i < 240 * 2; ++i) { a.ctl.pitch = k ? 1.0f : -1.0f; a.step(dt, env); }
            pitch[k] = toEuler(a.rot).pitch;
        }
        CHECKV(std::fabs(pitch[0] - pitch[1]) < 0.01f, pitch[0] - pitch[1]);
    }
}

static void groups(World& w) {
    w.wind = {-4.1f, 0, 0.3f};
    w.addCarrierGroup(Nation::USN, {0, 0, 0}, 0, 22);
    w.addCarrierGroup(Nation::IJN, {0, 0, 150000}, 0, 22);
}

static void carrierOps() {
    // deck launch, every type with its war load, off its own navy's carrier, on the autopilot
    for (int k = 0; k < int(Type::COUNT); ++k) {
        const Type t = Type(k);
        World w; groups(w);
        const Nation side = aircraftDef(t).nation;
        Ship& cv = w.ships[size_t(w.carrierOf(side))];
        w.player = w.spawn(t, side, "test");
        Aircraft& a = w.ac(w.player);
        a.homeShip = cv.id;
        a.placeOnDeck(cv.toWorld({cv.deckAft + 22, cv.deckY, 0}), cv.heading, cv.velocity());
        auto p = std::make_unique<AIPilot>(); p->id = w.player; p->role = Role::Patrol; p->recover = false; p->cruiseAlt = 1500; p->patrolCenter = cv.pos; p->launchAt = 2;
        w.ai[size_t(w.player)] = std::move(p); w.playerAutopilot = true;
        float maxY = 0, deckRun = 0; bool airborne = false;
        for (int i = 0; i < 240 * 40; ++i) {
            w.step(dt);
            maxY = std::max(maxY, a.pos.y);
            if (!airborne && a.pos.y > cv.deckY + 10) { airborne = true; deckRun = cv.toLocal(a.pos).x - (cv.deckAft + 22); }
        }
        std::printf("  deck launch %-9s off %-22s: run %.0f m, %.0f m after 40 s, %s\n", nm(t), cv.name.c_str(), deckRun, maxY, a.alive() ? "ok" : a.statusLine().c_str());
        CHECK(airborne && a.alive() && maxY > (aircraftDef(t).bombKg > 0 ? 80 : 150));   // a loaded bomber climbs slowly
    }
    // arrested landing: rolling onto the wires at approach closure speed, hook down / up, both decks
    for (Nation side : {Nation::USN, Nation::IJN})
        for (bool hook : {true, false}) {
            World w; groups(w);
            Ship& cv = w.ships[size_t(w.carrierOf(side))];
            w.player = w.spawn(side == Nation::USN ? Type::F4U : Type::A6M, side, "test");
            Aircraft& a = w.ac(w.player);
            a.placeOnDeck(cv.toWorld({cv.wires.front() - 8, cv.deckY, 0}), cv.heading, cv.velocity());
            a.status = Status::Flying; a.ctl.brakes = false; a.ctl.throttle = 0; a.ctl.flaps = 0; a.flapPos = 0;
            a.ctl.hookDown = hook; a.hookPos = hook ? 1.0f : 0.0f;
            const V3 f = a.forward(); a.vel = cv.velocity() + norm(V3{f.x, 0, f.z}) * 18.0f;
            for (int i = 0; i < 240 * 8; ++i) { w.step(dt); if (a.trappedWire >= 0 && len(a.vel - cv.velocity()) < 2) a.ctl.brakes = true; }
            const float rel = len(a.vel - cv.velocity());
            std::printf("  rolling into the wires on %s, hook %s: wire %d, payout %.1f m, closure now %.1f m/s\n", cv.name.c_str(), hook ? "down" : "up", a.trappedWire + 1, a.wirePayout, rel);
            if (hook) { CHECK(a.trappedWire >= 0); CHECK(a.wirePayout < 44); CHECK(rel < 3); CHECK(a.alive()); }
            else CHECK(a.trappedWire < 0);
        }
    // the whole approach on the autopilot: from 2 miles astern to a wire, every type, onto its own carrier
    for (int k = 0; k < int(Type::COUNT); ++k) {
        const Type t = Type(k);
        World w; Mission m; setupMission(w, m, MissionType::Recovery, t, 11);
        w.playerAutopilot = true;
        Aircraft& a = w.ac(w.player);
        float minIas = 1e9f, maxSink = 0;
        std::string grade;
        for (int i = 0; i < 240 * 150 && !m.over; ++i) {
            w.step(dt); updateMission(w, m, dt);
            if (a.status == Status::Flying && a.gearPos > 0.9f && a.altitude < 60) minIas = std::min(minIas, a.ias);
            if (a.wheelsOnDeck) maxSink = std::max(maxSink, a.sinkAtTouch);
        }
        std::printf("  autopilot approach %-9s onto %-20s: %s, wire %d, %s, min IAS %.0f kt, LSO \"%s\", bolters %d\n", nm(t), w.carrierShip().name.c_str(),
                    m.landed ? "TRAPPED" : "no trap", a.trappedWire + 1, a.alive() ? "intact" : a.statusLine().c_str(), minIas / kKnot, w.lso.lastGrade.c_str(), w.stats.bolters);
        CHECK(m.landed && a.alive());
    }
}

static void flak() {
    World w; groups(w);
    const int v = w.spawn(Type::B5N, Nation::IJN, "Kate");
    Aircraft& a = w.ac(v);
    a.placeFlying({6000, 1500, 0}, kPi, 80, 0.8f);
    float holes0 = a.totalHoles();
    for (int k = 0; k < 4; ++k) {
        Projectile p; p.kind = A_5IN_VT; p.proximity = 21; p.owner = -100; p.side = Nation::USN;
        p.pos = p.prev = a.pos + V3{0, -40, 12}; p.vel = {0, 600, 0}; p.maxAge = 10;
        w.bullets.push_back(p);
        for (int i = 0; i < 24; ++i) w.step(dt);
    }
    std::printf("  four VT bursts near a Kate: holes %.3f m2, status: %s\n", a.totalHoles() - holes0, a.statusLine().c_str());
    CHECK(a.totalHoles() > holes0);
}

static void torpedoes() {
    // drop limits: slow and low runs, fast and high breaks up
    int ok[2] = {0, 0};
    for (int k = 0; k < 40; ++k)
        for (int fast = 0; fast < 2; ++fast) {
            World w; groups(w);
            const int id = w.spawn(Type::B5N, Nation::IJN, "Kate");
            Aircraft& a = w.ac(id);
            a.placeFlying({-9000, fast ? 400.0f : 60.0f, 0}, 0, (fast ? 260 : 150) * kKnot, 0.8f);
            w.rng = Rng(77 + uint64_t(k));
            a.ctl.release = true;
            for (int i = 0; i < 240 * 15; ++i) { w.step(dt); for (auto& t : w.torpedoes) if (t.state == Torpedo::Running) { ok[fast]++; w.torpedoes.clear(); i = 1 << 30; break; } }
        }
    std::printf("  torpedo drops: 150 kt / 200 ft ran %d/40, 260 kt / 1,300 ft ran %d/40\n", ok[0], ok[1]);
    CHECK(ok[0] >= 34 && ok[1] <= 4);
    // six Kates against the US carrier group, no fighters: they let down, drop and some hit
    World w; groups(w);
    const int us = w.carrierOf(Nation::USN);
    int lead = -1;
    for (int i = 0; i < 6; ++i) {
        const int id = w.spawn(Type::B5N, Nation::IJN, "Kate");
        w.ac(id).placeFlying({-14000.0f - 60.0f * float(i % 3), 2500, 9000.0f + 50.0f * float(i)}, -0.6f, 140 * kKnot, 0.8f);
        auto p = std::make_unique<AIPilot>(); p->id = id; p->role = Role::TorpedoBomber; p->skill = 0.6f; p->cruiseAlt = 2500; p->targetShip = us; p->recover = false;
        if (lead < 0) lead = id; else { p->leader = lead; p->slot = {-60.0f * float(i % 3), 0, 50.0f * float(i)}; }
        w.ai[size_t(id)] = std::move(p);
    }
    for (int i = 0; i < 240 * 420; ++i) w.step(dt);
    const Ship& cv = w.ships[size_t(us)];
    std::printf("  6 Kates vs the US task group's AA: %d torpedoes dropped, %d hits, %d Kates lost, carrier integrity %.2f, heading now %.0f deg\n",
                w.stats.torpedoesDropped, w.stats.torpedoHits, w.stats.losses[1], cv.integrity, cv.heading / kDeg);
    CHECK(w.stats.torpedoesDropped >= 2);
}

static void diveBombing() {
    World w; groups(w);
    const int ijn = w.carrierOf(Nation::IJN);
    const Ship& cv = w.ships[size_t(ijn)];
    int lead = -1;
    for (int i = 0; i < 3; ++i) {
        const int id = w.spawn(Type::SBD, Nation::USN, "Dauntless");
        w.ac(id).placeFlying(cv.pos + V3{-2500.0f - 60.0f * float(i), 4300, -9000.0f + 40.0f * float(i)}, kPi / 2, 150 * kKnot, 0.8f);
        auto p = std::make_unique<AIPilot>(); p->id = id; p->role = Role::DiveBomber; p->skill = 0.6f; p->cruiseAlt = 4300; p->targetShip = ijn; p->recover = false;
        if (lead < 0) lead = id; else { p->leader = lead; p->slot = {-60, 0, i == 1 ? -45.0f : 45.0f}; }
        w.ai[size_t(id)] = std::move(p);
    }
    float maxDive = 0;
    for (int i = 0; i < 240 * 200; ++i) { w.step(dt); for (int id = 0; id < 3; ++id) if (w.ac(id).bombAboard) maxDive = std::max(maxDive, w.ac(id).ias); }
    std::printf("  3 SBDs vs the IJN task group's AA: %d bombs dropped, %d hits, %d SBDs lost, carrier integrity %.2f, max dive %.0f kt\n",
                w.stats.bombsDropped, w.stats.bombsHit, w.stats.losses[0], cv.integrity, maxDive / kKnot);
    CHECK(w.stats.bombsDropped >= 2);
    CHECKV(maxDive < 290 * kKnot, maxDive / kKnot);
}

static void sorties() {
    for (int k = 0; k < int(Type::COUNT); ++k) {
        const Type t = Type(k);
        World w; Mission m;
        setupMission(w, m, MissionType::Sortie, t, 42);
        w.playerAutopilot = true;
        bool finite = true;
        float playerMaxAlt = 0;
        const int secs = 420;
        for (int i = 0; i < 240 * secs; ++i) {
            w.step(dt); updateMission(w, m, dt);
            playerMaxAlt = std::max(playerMaxAlt, w.ac(w.player).altitude);
            if (i % 240 == 0) for (auto& a : w.aircraft) if (!std::isfinite(a->pos.x + a->pos.y + a->pos.z + a->vel.x + a->rot.w)) finite = false;
        }
        const Ship& foe = w.ships[size_t(m.targetShip)];
        std::printf("  %-30s %d s on autopilot: USN lost %d, IJN lost %d, bombs %d/%d, torpedoes %d/%d, %s integrity %.2f\n",
                    m.title.c_str(), secs, w.stats.losses[0], w.stats.losses[1], w.stats.bombsDropped, w.stats.bombsHit,
                    w.stats.torpedoesDropped, w.stats.torpedoHits, foe.name.c_str(), foe.integrity);
        CHECK(finite);
        CHECK(w.stats.losses[0] + w.stats.losses[1] >= 1);
        CHECKV(playerMaxAlt > 600, playerMaxAlt);
        // one strike is a dice roll (the CAP gets in among the bombers or it doesn't): judge the strikes over three
        if (t == Type::SBD || t == Type::B5N) {
            int drops = t == Type::SBD ? w.stats.bombsDropped : w.stats.torpedoesDropped;
            for (uint64_t sd : {7ull, 1234ull}) {
                World w2; Mission m2;
                setupMission(w2, m2, MissionType::Sortie, t, sd);
                w2.playerAutopilot = true;
                for (int i = 0; i < 240 * 300; ++i) { w2.step(dt); updateMission(w2, m2, dt); }
                drops += t == Type::SBD ? w2.stats.bombsDropped : w2.stats.torpedoesDropped;
            }
            std::printf("  %-30s three strikes: %d %s dropped\n", "", drops, t == Type::SBD ? "bombs" : "torpedoes");
            if (t == Type::SBD) CHECKV(drops >= 7, drops);
            if (t == Type::B5N) CHECKV(drops >= 5, drops);   // most Kates die in the screen: 1944 USN flak was murderous
        }
    }
    // determinism
    float x[2];
    for (int r = 0; r < 2; ++r) {
        World w; Mission m; setupMission(w, m, MissionType::Sortie, Type::F4U, 7); w.playerAutopilot = true;
        for (int i = 0; i < 240 * 60; ++i) { w.step(dt); updateMission(w, m, dt); }
        x[r] = w.ac(w.player).pos.x + w.ac(5).pos.z;
    }
    CHECK(x[0] == x[1]);
}

static void shipClasses() {
    // every class: its dimensions, its guns, and on a calm sea, its speed after three minutes at full power
    for (int c = 0; c < int(ShipClass::COUNT); ++c) {
        const ShipClassDef& d = shipClassDef(ShipClass(c));
        World w;
        const int id = w.addShip(ShipClass(c), d.className, {0, 0, 0}, 0, d.maxKts);
        Ship& s = w.ships[size_t(id)];
        s.targetSpeed = d.maxKts * kKnot;
        for (int i = 0; i < 240 * 180; ++i) w.step(dt);
        int guns = 0; for (const Turret& t : s.turrets) guns += t.barrels;
        std::printf("  %-6s %-22s %5.0f m, %2zu AA mounts, %2d guns (%3.0f mm), %2d tubes, %4.1f kt\n", d.key, d.className, d.length, s.aa.size(),
                    guns, s.turrets.empty() ? 0.0f : s.turrets[0].caliber, d.torpedoes, s.speed / kKnot);
        CHECK(std::isfinite(s.pos.x + s.pos.z) && !s.sinking);
        CHECKV(std::fabs(s.speed / kKnot - d.maxKts) < 2.5f, s.speed / kKnot);
        CHECK(!s.aa.empty());
        if (d.hull != HullType::PT && d.hull != HullType::CV) CHECK(!s.turrets.empty());
    }
}

static void groundWar() {
    // the island missions, every aircraft on autopilot: the flight gets something done from the air, nothing blows up
    const MissionType types[] = {MissionType::AirfieldStrike, MissionType::CloseSupport, MissionType::AntiShipping};
    for (MissionType mt : types) {
        int total = 0;
        for (uint64_t seed : {uint64_t(42), uint64_t(7)})   // two seeds: one strike's luck against the flak is noise
        for (int k = 0; k < int(Type::COUNT); ++k) {
            World w; Mission m;
            setupMission(w, m, mt, Type(k), seed);
            w.playerAutopilot = true;
            bool finite = true; int scrambled = 0;
            for (int i = 0; i < 240 * 420; ++i) {
                w.step(dt); updateMission(w, m, dt);
                if (i % 240 == 0) for (auto& a : w.aircraft) if (!std::isfinite(a->pos.x + a->pos.y + a->pos.z + a->vel.x + a->rot.w)) finite = false;
            }
            const int side = int(w.ac(w.player).side);
            for (int id : m.raid) { const Aircraft& a = w.ac(id); if (a.timeAlive > 0 && (a.status != Status::OnDeck || !a.alive())) ++scrambled; }
            int shipHits = 0;
            for (const Ship& s : w.ships) if (int(s.side) != side && !s.carrier) shipHits += s.bombHits + s.torpedoHits + s.shellHits / 4 + (s.sinking ? 2 : 0);
            const int score = w.stats.airGround[side] + w.stats.airTroops[side] / 3 + (mt == MissionType::AntiShipping ? shipHits : 0);
            total += score;
            std::printf("  %-52s air score %2d (ground %d, troops %d, ships %d), defenders up %zu/%zu, %s\n", m.title.c_str(), score,
                        w.stats.airGround[side], w.stats.airTroops[side], shipHits, size_t(scrambled), m.raid.size(), w.ac(w.player).statusLine().c_str());
            CHECK(finite);
            CHECK(scrambled >= 4);
        }
        CHECKV(total >= 6, total);   // over four aircraft and two seeds: the flights find their targets and hurt them
    }
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : nullptr;
    auto run = [&](const char* name, void (*f)()) { if (!only || std::string(name).find(only) != std::string::npos) { std::printf("%s\n", name); f(); } };
    run("flight model", flightModel);
    run("structure", structure);
    run("ballistics and damage", ballistics);
    run("systems", systems);
    run("carrier operations", carrierOps);
    run("flak", flak);
    run("torpedoes", torpedoes);
    run("dive bombing", diveBombing);
    run("sorties", sorties);
    run("ship classes", shipClasses);
    run("ground war", groundWar);
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("all sim tests passed\n");
    return 0;
}
