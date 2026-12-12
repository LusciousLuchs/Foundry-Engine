// Simulation tests: flight model numbers against period figures, the damage model's behaviour (armour, tanks,
// fires, oil, structure), carrier operations (deck launch, arrested landing) and a full AI battle.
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

static void flightModel() {
    const float f6fSL = topSpeed(Type::F6F, 300), f6fHigh = topSpeed(Type::F6F, 6700);
    const float a6mSL = topSpeed(Type::A6M, 300), a6mHigh = topSpeed(Type::A6M, 5500);
    const float d3a = topSpeed(Type::D3A, 3000);
    std::printf("  top speeds (kt TAS): F6F %.0f SL / %.0f @22kft, A6M %.0f SL / %.0f @18kft, D3A %.0f @10kft\n", f6fSL, f6fHigh, a6mSL, a6mHigh, d3a);
    CHECKV(f6fSL > 265 && f6fSL < 300, f6fSL);
    CHECKV(f6fHigh > 320 && f6fHigh < 350, f6fHigh);
    CHECKV(a6mSL > 240 && a6mSL < 270, a6mSL);
    CHECKV(a6mHigh > 295 && a6mHigh < 320, a6mHigh);
    CHECKV(d3a > 200 && d3a < 230, d3a);
    CHECK(f6fHigh > a6mHigh && f6fSL > a6mSL);   // the Hellcat is faster everywhere

    // trimmed at spawn: holds level hands-off for 20 s
    {
        Environment env; Aircraft a; a.init(aircraftDef(Type::F6F), 1, Nation::USN, 3);
        a.placeFlying({0, 2000, 0}, 0, 105, 0.55f);
        for (int i = 0; i < 240 * 20; ++i) { a.ctl.roll = clampf(-2.0f * toEuler(a.rot).bank, -1, 1); a.step(dt, env); }
        CHECKV(std::fabs(a.pos.y - 2000) < 150, a.pos.y);
    }
    // the roll rate falls off at high speed, and much more for the Zero
    auto rollRate = [](Type t, float kt) {
        Environment env; Aircraft a; a.init(aircraftDef(t), 1, aircraftDef(t).nation, 3);
        a.placeFlying({0, 3000, 0}, 0, kt * kKnot, 0.8f);
        float p = 0; for (int i = 0; i < 240 * 2; ++i) { a.ctl.roll = 1; a.step(dt, env); p = std::max(p, a.omega.x); }
        return p / kDeg;
    };
    const float z200 = rollRate(Type::A6M, 200), z330 = rollRate(Type::A6M, 330), h330 = rollRate(Type::F6F, 330);
    std::printf("  roll rates (deg/s): Zero 200kt %.0f, Zero 330kt %.0f, Hellcat 330kt %.0f\n", z200, z330, h330);
    CHECK(z330 < z200 * 0.75f);
    CHECK(h330 > z330);
    // clean, idle, too slow: it stalls and loses height
    {
        Environment env; Aircraft a; a.init(aircraftDef(Type::F6F), 1, Nation::USN, 3);
        a.placeFlying({0, 2000, 0}, 0, 70 * kKnot, 0.0f); a.ctl.throttle = 0;
        float sw = 0; for (int i = 0; i < 240 * 8; ++i) { holdLevel(a, 2000); a.step(dt, env); sw = std::max(sw, a.stallWarning); }
        CHECK(sw > 0.5f);
        CHECKV(a.pos.y < 1960, a.pos.y);
    }
}

static void structure() {
    Environment env;
    // a full-stick pull at 400 kt takes the wings off; at 250 kt it does not
    for (float kt : {250.0f, 400.0f}) {
        Aircraft a; a.init(aircraftDef(Type::F6F), 1, Nation::USN, 3);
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
        CHECK(a.parts[P_AIL_R].detached);           // the aileron goes with it
        for (int i = 0; i < 240 * 2; ++i) { a.ctl.roll = 0; a.step(dt, env); }
        const float bank = toEuler(a.rot).bank / kDeg;
        CHECKV(bank > 45 || bank < -150, bank);        // rolled over toward the missing panel in two seconds, hands off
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
    // 7.7 mm from dead astern: the Hellcat's seat armour stops it, the Zero's pilot has none
    int hellcatHurt = 0, zeroHurt = 0;
    for (int k = 0; k < 20; ++k) {
        Aircraft h; h.init(aircraftDef(Type::F6F), 1, Nation::USN, 100 + k);
        h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        const V3 pc = center(h.def->parts[P_PILOT].box);
        for (int s = 0; s < 5; ++s) shoot(h, A_77_BALL, pc, {1, 0, 0});
        if (h.pilot.health < 1) ++hellcatHurt;
        Aircraft z; z.init(aircraftDef(Type::A6M), 1, Nation::IJN, 100 + k);
        z.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        const V3 zc = center(z.def->parts[P_PILOT].box);
        for (int s = 0; s < 5; ++s) shoot(z, A_77_BALL, zc, {1, 0, 0});
        if (z.pilot.health < 1) ++zeroHurt;
    }
    std::printf("  7.7mm x5 from astern: Hellcat pilot hurt %d/20, Zero pilot hurt %d/20\n", hellcatHurt, zeroHurt);
    CHECK(hellcatHurt == 0);
    CHECK(zeroHurt >= 15);
    // .50 AP gets through the seat armour from close astern
    {
        int hurt = 0;
        for (int k = 0; k < 20; ++k) {
            Aircraft h; h.init(aircraftDef(Type::F6F), 1, Nation::USN, 300 + k); h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
            for (int s = 0; s < 4; ++s) shoot(h, A_50_AP, center(h.def->parts[P_PILOT].box), {1, 0, 0}, 50);
            if (h.pilot.health < 1) ++hurt;
        }
        CHECK(hurt >= 10);
    }
    // incendiaries into wing tanks: the unprotected Zero burns far more readily than the self-sealing Hellcat
    int zf = 0, hf = 0;
    for (int k = 0; k < 300; ++k) {
        for (Type t : {Type::A6M, Type::F6F}) {
            Aircraft a; a.init(aircraftDef(t), 1, aircraftDef(t).nation, 1000 + k);
            a.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
            for (Tank& tk : a.tanks) tk.fuel *= 0.6f;   // part-full: vapour above the fuel
            const V3 c = center(a.def->parts[P_FUEL_L].box);
            shoot(a, A_50_API, c + V3{0, 0.06f, 0}, {0.9f, -0.35f, 0});
            if (a.tanks[1].fire > 0) (t == Type::A6M ? zf : hf)++;
        }
    }
    std::printf("  one .50 API into a wing tank: Zero fire %d/300, Hellcat fire %d/300\n", zf, hf);
    CHECK(zf > 2 * hf && zf > 45);
    // self-sealing: the Hellcat's tank closes the holes, the Zero's keeps pouring fuel
    {
        Environment env;
        Aircraft h; h.init(aircraftDef(Type::F6F), 1, Nation::USN, 5); h.placeFlying({0, 3000, 0}, 0, 120, 0.7f);
        Aircraft z; z.init(aircraftDef(Type::A6M), 1, Nation::IJN, 5); z.placeFlying({0, 3000, 0}, 0, 120, 0.7f);
        for (int s = 0; s < 3; ++s) { shoot(h, A_50_AP, center(h.def->parts[P_FUEL_R].box) - V3{0, 0.1f, 0}, {1, -0.2f, 0}); shoot(z, A_50_AP, center(z.def->parts[P_FUEL_R].box) - V3{0, 0.1f, 0}, {1, -0.2f, 0}); }
        const float h0 = h.tanks[2].fuel, z0 = z.tanks[2].fuel;
        for (int i = 0; i < 240 * 60; ++i) { holdLevel(h, 3000); holdLevel(z, 3000); h.step(dt, env); z.step(dt, env); }
        const float hLoss = h0 - h.tanks[2].fuel, zLoss = z0 - z.tanks[2].fuel;
        std::printf("  60 s after three .50 holes: Hellcat lost %.1f L, Zero lost %.1f L from the tank\n", hLoss, zLoss);
        CHECK(h.tanks[2].sealedCm2 < 0.01f);
        CHECK(zLoss > 3 * hLoss);
    }
    // 20 mm HE in a wing: big holes, a damaged spar
    {
        Aircraft h; h.init(aircraftDef(Type::F6F), 1, Nation::USN, 9); h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
        const Box& b = h.def->parts[P_WING_OUT_L].box;
        shoot(h, A_20_HE, {h.def->parts[P_WING_OUT_L].sparX, center(b).y, center(b).z}, {0.3f, -1, 0});
        CHECK(h.parts[P_WING_OUT_L].holes > 0.02f);
        CHECK(h.parts[P_WING_OUT_L].spar < 0.95f);
    }
    // an armour plate turns a glancing round
    {
        Aircraft h; h.init(aircraftDef(Type::F6F), 1, Nation::USN, 9); h.placeFlying({0, 3000, 0}, 0, 120, 0.8f);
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
    // oil leak at full power: the engine seizes; a tight leak lasts much longer
    auto seizeTime = [&](float leak, float throttle) {
        Aircraft a; a.init(aircraftDef(Type::F6F), 1, Nation::USN, 3);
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
    // a sustained hard pull greys out an unsuited pilot well before one in a G-suit
    {
        Aircraft z; z.init(aircraftDef(Type::A6M), 1, Nation::IJN, 3);
        Aircraft h; h.init(aircraftDef(Type::F6F), 1, Nation::USN, 3);
        h.placeFlying({0, 4000, 0}, 0, 150, 1); z.placeFlying({0, 4000, 0}, 0, 150, 1);
        for (int i = 0; i < 240 * 4; ++i) { h.ctl.pitch = 0.75f; z.ctl.pitch = 0.6f; h.step(dt, env); z.step(dt, env); }
        std::printf("  4 s pull: Hellcat pilot blackout %.2f at %.1f g, Zero pilot blackout %.2f at %.1f g\n", h.pilot.blackout, h.gLoad, z.pilot.blackout, z.gLoad);
        CHECK(z.pilot.blackout > 0.3f || z.gLoad < 5);
    }
    // cut elevator cables: the stick no longer moves the elevator (full back and full forward fly the same)
    {
        float pitch[2];
        for (int k = 0; k < 2; ++k) {
            Aircraft a; a.init(aircraftDef(Type::F6F), 1, Nation::USN, 3);
            a.placeFlying({0, 3000, 0}, 0, 120, 0.7f);
            a.parts[P_CABLE_ELEV].severed = true;
            for (int i = 0; i < 240 * 2; ++i) { a.ctl.pitch = k ? 1.0f : -1.0f; a.step(dt, env); }
            pitch[k] = toEuler(a.rot).pitch;
        }
        CHECKV(std::fabs(pitch[0] - pitch[1]) < 0.01f, pitch[0] - pitch[1]);
    }
}

static void carrierOps() {
    // deck launch: full power, half flaps, off the bow and climbing
    {
        World w; w.addCarrierGroup({0, 0, 0}, 0, 28); w.wind = {-7, 0, 0};
        Ship& cv = w.carrierShip();
        w.player = w.spawn(Type::F6F, Nation::USN, "test");
        Aircraft& a = w.ac(w.player);
        a.placeOnDeck(cv.toWorld({-72, cv.deckY, 0}), cv.heading, cv.velocity());
        for (int i = 0; i < 240; ++i) w.step(dt);   // settle on the gear
        CHECK(a.status == Status::OnDeck);
        a.ctl.throttle = 1; a.ctl.brakes = false; a.ctl.flaps = 0.5f;
        float maxY = 0; bool airborne = false;
        for (int i = 0; i < 240 * 25; ++i) {
            const Euler e = toEuler(a.rot);
            a.ctl.roll = clampf(-2 * e.bank - 0.5f * a.omega.x, -1, 1);
            a.ctl.yaw = clampf(-10.0f * wrapPi(e.heading - cv.heading) + 1.5f * a.omega.y - 0.05f * cv.toLocal(a.pos).z, -1, 1);
            a.ctl.pitch = a.ias > 72 * kKnot ? clampf(0.5f * (10 * kDeg - e.pitch) * 4 - 0.2f * a.omega.z, -1, 1) : 0.0f;
            w.step(dt);
            maxY = std::max(maxY, a.pos.y);
            if (a.pos.y > cv.deckY + 30) airborne = true;
        }
        std::printf("  deck launch: max altitude %.0f m, status %d, IAS %.0f kt\n", maxY, int(a.status), a.ias / kKnot);
        CHECK(airborne && a.alive());
    }
    // arrested landing: rolling onto the wires at approach closure speed, hook down
    for (bool hook : {true, false}) {
        World w; w.addCarrierGroup({0, 0, 0}, 0, 28); w.wind = {-7, 0, 0};
        Ship& cv = w.carrierShip();
        w.player = w.spawn(Type::F6F, Nation::USN, "test");
        Aircraft& a = w.ac(w.player);
        a.placeOnDeck(cv.toWorld({-113, cv.deckY, 0}), cv.heading, cv.velocity());
        a.status = Status::Flying; a.ctl.brakes = false; a.ctl.throttle = 0; a.ctl.flaps = 0; a.flapPos = 0;
        a.ctl.hookDown = hook; a.hookPos = hook ? 1.0f : 0.0f;
        const V3 f = a.forward(); a.vel = cv.velocity() + norm(V3{f.x, 0, f.z}) * 18.0f;   // ~80 kt airspeed with the wind over the deck
        for (int i = 0; i < 240 * 8; ++i) { w.step(dt); if (a.trappedWire >= 0 && len(a.vel - cv.velocity()) < 2) a.ctl.brakes = true; }
        const float rel = len(a.vel - cv.velocity());
        const V3 l = cv.toLocal(a.pos);
        std::printf("  rolling into the wires, hook %s: wire %d, payout %.1f m, closure now %.1f m/s, deck x %.0f\n", hook ? "down" : "up", a.trappedWire + 1, a.wirePayout, rel, l.x);
        if (hook) { CHECK(a.trappedWire >= 0); CHECK(a.wirePayout < 44); CHECK(rel < 3); CHECK(a.alive()); }
        else CHECK(a.trappedWire < 0);
    }
}

static void flak() {
    World w; w.addCarrierGroup({0, 0, 0}, 0, 28);
    const int v = w.spawn(Type::D3A, Nation::IJN, "Val");
    Aircraft& a = w.ac(v);
    a.placeFlying({6000, 1500, 0}, kPi, 80, 0.8f);
    Mission m; (void)m;
    float holes0 = a.totalHoles();
    // 5in VT bursts at 12 m
    for (int k = 0; k < 4; ++k) {
        Projectile p; p.kind = A_5IN_VT; p.proximity = 21; p.owner = -100; p.side = Nation::USN;
        p.pos = p.prev = a.pos + V3{0, -40, 12}; p.vel = {0, 600, 0}; p.maxAge = 10;
        w.bullets.push_back(p);
        for (int i = 0; i < 24; ++i) w.step(dt);
    }
    std::printf("  four VT bursts near a Val: holes %.3f m2, status: %s\n", a.totalHoles() - holes0, a.statusLine().c_str());
    CHECK(a.totalHoles() > holes0);
}

static void diveBombing() {
    // three Vals, no fighter opposition: they push over, dive with brakes out, release low and pull out
    World w; w.addCarrierGroup({0, 0, 0}, 0, 28); w.wind = {-7, 0, 0};
    int lead = -1;
    for (int i = 0; i < 3; ++i) {
        const int id = w.spawn(Type::D3A, Nation::IJN, "Val");
        w.ac(id).placeFlying({-2500.0f - 60.0f * float(i), 3800, 9000.0f + 40.0f * float(i)}, -kPi / 2, 150 * kKnot, 0.8f);
        auto p = std::make_unique<AIPilot>(); p->id = id; p->role = Role::DiveBomber; p->skill = 0.6f; p->cruiseAlt = 3800; p->home = {0, 300, 30000};
        if (lead < 0) lead = id; else { p->leader = lead; p->slot = {-60, 0, i == 1 ? -45.0f : 45.0f}; }
        w.ai[size_t(id)] = std::move(p);
    }
    float maxDive = 0;
    for (int i = 0; i < 240 * 200; ++i) { w.step(dt); for (int id = 0; id < 3; ++id) if (w.ac(id).bombAboard) maxDive = std::max(maxDive, w.ac(id).ias); }
    std::printf("  3 Vals vs the task group's AA: %d bombs dropped, %d hits, %d Vals lost, carrier integrity %.2f, max dive %.0f kt\n",
                w.stats.bombsDropped, w.stats.bombsHit, w.stats.losses[1], w.carrierShip().integrity, maxDive / kKnot);
    CHECK(w.stats.bombsDropped >= 2);
    CHECKV(maxDive < 270 * kKnot, maxDive / kKnot);   // dive brakes hold the speed down
}

static void battle() {
    for (MissionType t : {MissionType::Scramble, MissionType::Dogfight}) {
        World w; Mission m;
        setupMission(w, m, t, 42);
        w.playerAutopilot = true;
        bool finite = true;
        float playerMaxAlt = 0;
        const int secs = t == MissionType::Scramble ? 540 : 240;
        for (int i = 0; i < 240 * secs; ++i) {
            w.step(dt); updateMission(w, m, dt);
            playerMaxAlt = std::max(playerMaxAlt, w.ac(w.player).altitude);
            if (i % 240 == 0) for (auto& a : w.aircraft) if (!std::isfinite(a->pos.x + a->pos.y + a->pos.z + a->vel.x + a->rot.w)) finite = false;
        }
        std::printf("  %s, %d s on autopilot: IJN lost %d, USN lost %d, bombs %d dropped / %d hit, carrier integrity %.2f, %d bullets live\n",
                    m.title.c_str(), secs, w.stats.losses[1], w.stats.losses[0], w.stats.bombsDropped, w.stats.bombsHit, w.carrierShip().integrity, int(w.bullets.size()));
        CHECK(finite);
        CHECK(w.stats.losses[1] >= 1);
        CHECKV(playerMaxAlt > 1000, playerMaxAlt);   // the autopilot launches from the deck and climbs to the raid
    }
    // determinism
    float x[2];
    for (int r = 0; r < 2; ++r) {
        World w; Mission m; setupMission(w, m, MissionType::Intercept, 7); w.playerAutopilot = true;
        for (int i = 0; i < 240 * 60; ++i) { w.step(dt); updateMission(w, m, dt); }
        x[r] = w.ac(w.player).pos.x + w.ac(3).pos.z;
    }
    CHECK(x[0] == x[1]);
}

int main() {
    std::printf("flight model\n"); flightModel();
    std::printf("structure\n"); structure();
    std::printf("ballistics and damage\n"); ballistics();
    std::printf("systems\n"); systems();
    std::printf("carrier operations\n"); carrierOps();
    std::printf("flak\n"); flak();
    std::printf("dive bombing\n"); diveBombing();
    std::printf("battle\n"); battle();
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("all pacific sim tests passed\n");
    return 0;
}
