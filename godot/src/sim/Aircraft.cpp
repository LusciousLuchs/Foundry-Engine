#include "Aircraft.hpp"
#include <cstdio>

namespace pac {

float Projectile::pen() const {
    const AmmoDef& a = ammoDef(kind);
    return a.pen0 * std::pow(clampf(len(vel) / a.mv, 0.05f, 1.2f), 1.4f);
}
float Projectile::energyKJ() const { return 0.5f * ammoDef(kind).mass * dot(vel, vel) * 1e-3f; }

static float roundMass(const GunDef& g) {
    const AmmoDef& a = ammoDef(g.belt.empty() ? 0 : g.belt[0]);
    return a.caliberMM > 15 ? 0.22f : a.caliberMM > 10 ? 0.11f : 0.027f;   // round + case + link
}

// ======================= setup =======================
void Aircraft::init(const AircraftDef& d, int id_, Nation side_, uint64_t seed) {
    def = &d; id = id_; side = side_; rng = Rng(seed);
    status = Status::Flying;
    for (auto& p : parts) p = PartState{};
    for (int i = 0; i < 3; ++i) { tanks[i] = Tank{}; tanks[i].part = i == 0 ? P_FUEL_FUS : i == 1 ? P_FUEL_L : P_FUEL_R; tanks[i].cap = tanks[i].fuel = d.tankCap[i]; }
    eng = EngineState{};
    eng.oil = d.engine.oilL; eng.wepLeft = d.engine.wepSeconds; eng.extinguishers = d.extinguisher ? 1.0f : 0.0f;
    eng.rpm = d.engine.rpmMax * 0.85f; eng.cht = 180; eng.oilT = 75;
    pilot = PilotState{};
    ammo.clear(); gunCooldown.clear(); gunBeltPos.clear();
    for (auto& g : d.guns) { ammo.push_back(g.ammo); gunCooldown.push_back(0); gunBeltPos.push_back(0); }
    for (bool& j : gunsJammed) j = false;
    bombAboard = d.bombKg > 0; torpedoLoad = d.torpedo; storeKg = d.bombKg; gunnerAmmo = d.parts[P_GUNNER].present ? d.gunnerRounds : 0; gunnerCooldown = 0;
    hydraulics = true; emergencyGearUsed = false;
    cgOffset = {}; omega = {}; marks.clear(); events.clear();
    gearPos = d.fixedGear ? 1.0f : 0.0f; flapPos = 0; hookPos = 0; diveBrakePos = 0;
    for (float& x : defl) x = 0;
    trappedWire = -1; carrierId = -1; kills = 0; lastAttacker = -1; timeAlive = 0;
    mass = massNow();
}

float Aircraft::massNow() const {
    float m = def->emptyMass + (pilot.bailedOut ? 0 : def->pilotMass) + fuelTotal() * 0.72f + eng.oil * 0.9f;
    for (size_t i = 0; i < ammo.size(); ++i) m += float(ammo[i]) * roundMass(def->guns[i]);
    if (bombAboard) m += storeKg;
    for (int p = 0; p < P_COUNT; ++p) if (def->parts[p].present && parts[p].detached) m -= def->parts[p].mass;
    return std::max(m, def->emptyMass * 0.4f);
}

void Aircraft::placeFlying(V3 p, float heading, float speed, float throttle) {
    pos = p; rot = fromEuler(heading, 0, 0); vel = forward() * speed; omega = {};
    status = Status::Flying; ctl = Controls{}; ctl.throttle = throttle;
    gearPos = def->fixedGear ? 1.0f : 0.0f; ctl.gearDown = def->fixedGear;
    eng.running = true; eng.rpm = def->engine.rpmMax * (0.7f + 0.3f * throttle);
    autoTrim();
}

void Aircraft::placeOnDeck(V3 p, float heading, V3 deckVel) {
    // three-point attitude: main gear and tail wheel both on the deck
    const V3 m = def->mainGear[0], t = def->tailGear;
    const float pitch = std::atan2(t.y - m.y, m.x - t.x);   // nose up
    rot = fromEuler(heading, pitch, 0);
    pos = p; pos.y = p.y - rot.rotate(m - cgOffset).y - 0.08f;   // tyres slightly compressed
    vel = deckVel; omega = {};
    status = Status::OnDeck; ctl = Controls{}; ctl.throttle = 0.15f; ctl.gearDown = true; ctl.brakes = true; ctl.flaps = 0.5f;
    gearPos = 1; flapPos = 0.5f;
    eng.running = true; eng.rpm = def->engine.rpmIdle * 1.5f;
}

// Elevator trim and pitch attitude for 1 g level flight at the current speed (bisection on both).
void Aircraft::autoTrim() {
    const float speed = len(vel);
    if (speed < 20) return;
    const float heading = toEuler(rot).heading;
    Environment calm;
    float lo = -0.3f, hi = 0.35f, trim = 0;
    for (int outer = 0; outer < 24; ++outer) {
        const float pitch = (lo + hi) * 0.5f;
        rot = fromEuler(heading, pitch, 0);
        vel = V3{std::cos(heading), 0, std::sin(heading)} * speed;
        // inner: pitch moment zero
        float tl = -1, th = 1;
        for (int inner = 0; inner < 22; ++inner) {
            trim = (tl + th) * 0.5f; ctl.trimPitch = trim; ctl.pitch = 0;
            defl[1] = trim * 0.18f;   // see stepSystems: trim tab angle range
            V3 F, M; computeForces(calm, F, M, 0);
            if (M.z > 0) th = trim; else tl = trim;
        }
        V3 F, M; computeForces(calm, F, M, 0);
        V3 Fw = rot.rotate(F);
        if (Fw.y > mass * kG) hi = pitch; else lo = pitch;
    }
    ctl.trimPitch = clampf(trim, -1, 1);
}

// ======================= aerodynamics =======================
static float liftCoef(float a, const SurfaceDef& s, float cl0, float clMax, float& stalled) {
    const float as = (clMax - cl0) / s.clAlpha, an = (s.clMin - cl0) / s.clAlpha;
    stalled = 0;
    if (a <= as && a >= an) return cl0 + s.clAlpha * a;
    const float edge = a > as ? as : an, clEdge = a > as ? clMax : s.clMin;
    const float over = std::fabs(a - edge);
    const float fp = 1.05f * std::sin(2 * a);   // flat plate
    stalled = smooth01(over / (7 * kDeg));
    return lerpf(clEdge * (1.0f - 0.25f * smooth01(over / (2.5f * kDeg))), fp, stalled);
}

void Aircraft::computeForces(const Environment& env, V3& F, V3& M, float dt) {
    (void)dt;
    F = {}; M = {};
    const Air air = atmosphere(pos.y);
    rho = air.rho;
    const V3 vAir = rot.unrotate(vel - env.wind);
    const float V = len(vAir);
    wingLift[0] = wingLift[1] = 0;
    float partLoad[P_COUNT] = {};
    stallWarning = 0; buffet = 0;
    bool firstWing = true;
    for (const SurfaceDef& sd : def->surfaces) {
        if (sd.part >= 0 && parts[sd.part].detached) continue;
        const PartState& ps = parts[sd.part];
        const V3 r = sd.pos - cgOffset;
        const V3 v = vAir + cross(omega, r);
        const V3 span = cross(sd.fwd, sd.up);
        const V3 vp = v - span * dot(v, span);
        const float sp = len(vp);
        if (sp < 0.5f) continue;
        const float alpha = std::atan2(-dot(vp, sd.up), dot(vp, sd.fwd));
        float aEff = alpha + sd.incidence;
        // control surface
        float ctrlScale = 1;
        if (sd.ctrl != C_NONE) {
            float d = defl[sd.ctrl == C_AILERON ? 0 : sd.ctrl == C_ELEVATOR ? 1 : 2] * sd.ctrlSign;
            const PartState& cs = parts[sd.ctrlPart];
            if (sd.ctrlPart >= 0 && cs.detached) { d = 0; ctrlScale = 0.8f; }
            else {
                if (sd.cablePart >= 0 && parts[sd.cablePart].severed) d = 0.04f * std::sin(timeAlive * 7.3f + float(sd.ctrlPart));   // floats free
                if (cs.jammed) d = cs.jamAngle;
                d *= 0.3f + 0.7f * cs.health;
            }
            aEff += sd.ctrlTau * d;
        }
        float cl0 = sd.cl0, clMax = sd.clMax;
        if (sd.flap) { cl0 += flapPos * 0.95f; clMax += flapPos * 0.8f; }
        float stalled;
        float cl = liftCoef(aEff, sd, cl0, clMax, stalled) * ctrlScale;
        // damage: holes cost lift and add drag
        const float holeFrac = sd.part >= 0 ? ps.holes / std::max(sd.area, 0.5f) : 0;
        cl *= 1.0f - std::min(0.6f, holeFrac * 2.5f);
        const float clLin = clampf(cl, sd.clMin * 1.2f, sd.clMax * 1.5f);
        float cd = sd.cd0 + clLin * clLin / (kPi * sd.oswald * sd.aspect) + 1.3f * stalled * std::sin(aEff) * std::sin(aEff) + holeFrac * 1.2f;
        if (sd.flap) cd += flapPos * 0.02f;
        const float q = 0.5f * air.rho * sp * sp;
        const V3 liftDir = norm(cross(span, vp));
        const V3 Fs = (liftDir * cl - vp * (cd / sp)) * (q * sd.area);
        F += Fs; M += cross(r, Fs);
        if (sd.part >= 0) partLoad[sd.part] += std::fabs(dot(Fs, sd.up));
        if (sd.part == P_WING_IN_L || sd.part == P_WING_OUT_L) wingLift[0] += dot(Fs, sd.up);
        if (sd.part == P_WING_IN_R || sd.part == P_WING_OUT_R) wingLift[1] += dot(Fs, sd.up);
        if (sd.part >= P_WING_IN_L && sd.part <= P_WING_OUT_R) {
            const float as = (clMax - cl0) / sd.clAlpha;
            stallWarning = std::max(stallWarning, smooth01((aEff - (as - 3.5f * kDeg)) / (3.5f * kDeg)));
            buffet = std::max(buffet, stalled);
            if (firstWing) { aoa = alpha; firstWing = false; }
        }
    }
    // parasite drag (fuselage, cowling, gear, flaps, dive brakes, external bomb, fuselage holes, dead propeller)
    if (V > 0.5f) {
        const float q = 0.5f * air.rho * V * V;
        float cda = def->parasiteCdA + gearPos * def->gearCdA + flapPos * def->flapCdA + diveBrakePos * def->diveBrakeCdA;
        if (bombAboard) cda += 0.06f;
        cda += (parts[P_FUS_FWD].holes + parts[P_FUS_AFT].holes) * 1.0f;
        if (!eng.running) cda += eng.seized ? 0.55f : 0.3f;
        if (parts[P_GEAR_L].health < 0.5f && !def->fixedGear) cda += 0.08f;   // hanging gear doors
        F += vAir * (-q * cda / V);
        slip = std::atan2(vAir.z, vAir.x);
        // propeller thrust, torque reaction and slipstream on the fin
        const float T = eng.thrust;
        F += V3{T, 0, 0};
        const float propOmega = std::max(eng.rpm * def->engine.propGear * 2 * kPi / 60.0f, 10.0f);
        const float torque = eng.power / propOmega;
        M += V3{-torque * 0.35f, 0, 0};                    // left-rolling reaction
        M += V3{0, 0.04f * (T - q * 0.45f), 0};            // slipstream swirl: nose left at high power / low speed
    }
    // structural loads (checked by the damage step)
    const float wingArea = def->wingArea;
    for (int p : {P_WING_IN_L, P_WING_OUT_L, P_WING_IN_R, P_WING_OUT_R, P_STAB_L, P_STAB_R, P_FIN}) {
        if (!def->parts[p].present || parts[p].detached) continue;
        float load = partLoad[p];
        float share = 0;
        for (const SurfaceDef& sd : def->surfaces) if (sd.part == p) share += sd.area;
        if (p == P_WING_IN_L && !parts[P_WING_OUT_L].detached) { load += partLoad[P_WING_OUT_L]; for (const SurfaceDef& sd : def->surfaces) if (sd.part == P_WING_OUT_L) share += sd.area; }
        if (p == P_WING_IN_R && !parts[P_WING_OUT_R].detached) { load += partLoad[P_WING_OUT_R]; for (const SurfaceDef& sd : def->surfaces) if (sd.part == P_WING_OUT_R) share += sd.area; }
        const bool tail = p == P_STAB_L || p == P_STAB_R || p == P_FIN;
        const float strength = def->ultimateG * def->designMass * kG * (share / wingArea) * (tail ? 2.2f : 1.0f);
        const float holeFrac = parts[p].holes / std::max(share, 0.5f);
        const float limit = strength * std::pow(std::max(parts[p].spar, 0.0f), 1.3f) * (1.0f - std::min(0.5f, holeFrac));
        if (dt > 0 && load > limit && status == Status::Flying) {
            char buf[96]; std::snprintf(buf, sizeof buf, "%s failed under load (%.1f g)", partName(p), gLoad);
            event(EvKind::Overstress, p, center(def->parts[p].box), buf);
            detach(p, "structural failure");
        }
    }
}

// ======================= systems =======================
void Aircraft::stepEngine(float dt) {
    const EngineDef& ed = def->engine;
    const Air air = atmosphere(pos.y);
    const bool wep = ctl.wep && ed.wepW > 0 && eng.wepLeft > 0 && eng.running;
    if (wep) eng.wepLeft = std::max(0.0f, eng.wepLeft - dt);
    // fuel feed
    float fuel = fuelTotal();
    if (fuel <= 0.01f) { eng.starveTimer += dt; if (eng.starveTimer > 3 && eng.running && !eng.fuelStarved) { eng.running = false; eng.fuelStarved = true; event(EvKind::EngineSeized, P_ENGINE, center(def->parts[P_ENGINE].box), "engine stopped: fuel exhausted"); } }
    else eng.starveTimer = 0;
    const float thr = clampf(ctl.throttle, 0, 1);
    const Air crit = atmosphere(ed.critAlt);
    const float altFactor = pos.y < ed.critAlt ? 1.0f : std::pow(air.rho / crit.rho, 1.1f);
    float negG = 1;
    if (def->nation == Nation::IJN && gLoad < -0.2f) negG = 0.15f;   // float carburettor cuts out under negative g
    const float cyl = 1.0f - eng.cylindersOut / float(ed.cylinders);
    float pf = std::pow(thr, 1.25f) * altFactor * std::max(cyl, 0.0f) * (1.0f - 0.45f * eng.wear) * negG;
    float rated = wep ? ed.wepW : ed.powerW;
    float target = eng.running ? rated * pf : 0;
    eng.power = approach(eng.power, target, ed.powerW * dt * 1.5f);
    eng.manifold = eng.running ? (12.0f + 40.0f * thr * (wep ? 1.12f : 1.0f)) * std::min(1.0f, altFactor * 1.05f) : air.pressure / 3386.0f;
    // propeller: constant speed unless the governor is shot out
    const float V = std::max(tas, 0.0f);
    float rpmTarget;
    if (!eng.running) rpmTarget = eng.seized ? 0 : clampf(V * 9.0f, 0, ed.rpmMax * 0.6f);   // windmilling
    else if (eng.governorBroken) rpmTarget = clampf(ed.rpmIdle + eng.power / ed.powerW * ed.rpmMax * 0.7f + V * 6.5f, ed.rpmIdle, ed.rpmMax * 1.35f);
    else rpmTarget = ed.rpmIdle + (ed.rpmMax - ed.rpmIdle) * (0.55f + 0.45f * thr);
    eng.rpm = approach(eng.rpm, rpmTarget, (eng.seized ? 4000.0f : 900.0f) * dt);
    eng.propAngle = std::fmod(eng.propAngle + eng.rpm * ed.propGear / 60.0f * 2 * kPi * dt, 2 * kPi);
    // thrust: eta P / V blended to the static figure
    const float vs = ed.propEff * ed.powerW / ed.staticThrust;
    const float eff = ed.propEff * (1.0f - 0.6f * clampf(eng.propDamage, 0, 1));
    eng.thrust = eng.running ? eff * eng.power / std::sqrt(V * V + vs * vs) : 0;
    // fuel burn (litres), spread over the tanks that still hold fuel
    const float burn = ed.bsfc * eng.power * 1e-3f / 3600.0f / 0.72f * dt * (wep ? 1.15f : 1.0f);
    if (burn > 0 && fuel > 0) for (Tank& t : tanks) t.fuel = std::max(0.0f, t.fuel - burn * t.fuel / fuel);
    // temperatures: heat in from power, out through cooling air
    const float heat = eng.power / ed.powerW * (wep ? 1.12f : 1.0f);
    const float airflow = (0.35f + V / 110.0f) * (ctl.cowlOpen ? 1.35f : 1.0f) * ed.coolingK;
    const float oilFrac = clampf(eng.oil / ed.oilL, 0, 1);
    const float chtEq = air.temperatureC + 40 + 150 * heat / airflow + eng.cylindersOut * 4.0f + (1 - oilFrac) * 40;
    const float oilEq = air.temperatureC + 25 + 55 * heat / (airflow * std::max(0.15f, 1.0f - 0.85f * eng.coolerDamage)) + (1 - oilFrac) * 70;
    eng.cht += (chtEq - eng.cht) * clampf(dt / 35.0f, 0, 1);
    eng.oilT += (oilEq - eng.oilT) * clampf(dt / 55.0f, 0, 1);
    // oil: leaks faster under pressure
    if (eng.oilLeakCm2 > 0 && eng.oil > 0) {
        eng.oil = std::max(0.0f, eng.oil - eng.oilLeakCm2 * (eng.running ? 0.35f : 0.08f) * dt);
        smokeOil = true;
        if (eng.oilLeakCm2 > 0.2f && def->parts[P_OILTANK].box.hi.x > def->eye.x) windscreenOil = true;   // oil streams back over the glass
    } else smokeOil = false;
    const float rpmFrac = clampf(eng.rpm / ed.rpmMax, 0, 1.4f);
    eng.oilP = (eng.running || eng.rpm > 300) ? 80.0f * std::sqrt(rpmFrac) * (1 - eng.pumpDamage) * clampf(oilFrac / 0.3f, 0, 1) *
                                                    (eng.oilT > 95 ? clampf(1 - (eng.oilT - 95) / 70, 0.2f, 1) : 1.0f)
                                              : 0;
    // bearing wear: starved of oil, cooked or over-revved
    if (eng.running) {
        const float load = 0.3f + eng.power / ed.powerW;
        float w = 0;
        if (eng.oilP < 30) w += (30 - eng.oilP) / 30 * 0.028f * load;
        if (eng.cht > 260) w += (eng.cht - 260) / 40 * 0.012f;
        if (eng.oilT > 110) w += (eng.oilT - 110) / 30 * 0.006f;
        if (eng.rpm > ed.rpmMax * 1.12f) w += 0.02f * (eng.rpm / ed.rpmMax - 1.12f) * 10;
        eng.wear = std::min(1.0f, eng.wear + w * dt);
        if (eng.wear >= 1.0f && !eng.seized) {
            eng.running = false; eng.seized = true;
            event(EvKind::EngineSeized, P_ENGINE, center(def->parts[P_ENGINE].box), eng.oil < 1 ? "engine seized: oil starvation" : "engine seized");
        }
    }
    eng.roughness = clampf(eng.cylindersOut / float(ed.cylinders) * 3.0f + eng.wear * 0.6f + eng.propDamage * 1.5f, 0, 2);
    if (!eng.running && !eng.seized) eng.roughness *= 0.3f;
    smokeEngine = eng.running && (eng.cylindersOut > 0 || eng.wear > 0.35f || eng.cht > 250);
}

void Aircraft::stepSystems(float dt) {
    const AircraftDef& d = *def;
    // ---- pilot: G tolerance (grey-out, blackout), wounds ----
    if (!pilot.dead && !pilot.bailedOut) {
        const float tol = 4.9f + (d.gSuit ? 1.1f : 0.0f) - (1 - pilot.health) * 1.8f;
        if (gLoad > tol) pilot.gStress += (gLoad - tol) * 0.32f * dt;
        else pilot.gStress -= dt * (0.18f + 0.04f * std::max(0.0f, tol - gLoad));
        pilot.gStress = clampf(pilot.gStress, 0, 1.6f);
        pilot.blackout = smooth01(pilot.gStress);
        if (gLoad < -2.0f) pilot.redout = std::min(1.0f, pilot.redout + (-2.0f - gLoad) * 0.35f * dt);
        else pilot.redout = std::max(0.0f, pilot.redout - 0.4f * dt);
        if (pilot.bleed > 0) {
            pilot.health -= pilot.bleed * dt;
            if (pilot.health <= 0) { pilot.health = 0; pilot.dead = true; event(EvKind::PilotKilled, P_PILOT, d.eye, "pilot died of wounds"); }
        }
    }
    const bool conscious = !pilot.dead && !pilot.bailedOut && pilot.gStress < 1.0f;
    // ---- control surfaces: stick force limits deflection at high dynamic pressure ----
    const float q = 0.5f * 1.225f * ias * ias;   // equivalent dynamic pressure
    // a pilot's arm can only push so hard: ailerons stiffen first (strongly), then the elevator
    const float fit = 0.45f + 0.55f * pilot.health;
    const float authAil = std::min(1.0f, std::pow(d.stiffQ / std::max(q, 1.0f), 1.6f)) * fit;
    const float authority = std::min(1.0f, std::pow(d.stiffQ * 1.6f / std::max(q, 1.0f), 1.0f)) * fit;
    float target[3] = {0, 0, 0};
    if (conscious) {
        target[0] = clampf(ctl.roll, -1, 1) * 20 * kDeg * authAil;
        target[1] = clampf(ctl.pitch, -1, 1) * 25 * kDeg * authority;
        target[2] = clampf(ctl.yaw, -1, 1) * 25 * kDeg * std::min(1.0f, authority * 1.5f);
    }
    target[1] += ctl.trimPitch * 0.18f;    // trim tabs are not limited by stick force
    target[2] += ctl.trimYaw * 0.10f;
    // defl[] is signed like the command (roll right, nose up, nose right); each surface's ctrlSign turns it into
    // its own deflection.
    for (int i = 0; i < 3; ++i) defl[i] = approach(defl[i], target[i], 70 * kDeg * dt);
    // ---- gear, flaps, hook, dive brakes ----
    const bool hyd = hydraulics;
    if (!d.fixedGear) {
        float gt = ctl.gearDown ? 1.0f : 0.0f;
        if (hyd) gearPos = approach(gearPos, gt, dt / 7.0f);
        else if (ctl.gearDown && !emergencyGearUsed) { emergencyGearUsed = true; event(EvKind::Hit, P_HYDRAULICS, center(d.parts[P_HYDRAULICS].box), "hydraulics out: emergency gear blow-down"); }
        if (!hyd && emergencyGearUsed) gearPos = approach(gearPos, 1.0f, dt / 4.0f);
        if (gearPos > 0.2f && ias > d.gearLimit) {   // doors torn off, legs damaged
            for (int g : {P_GEAR_L, P_GEAR_R}) parts[g].health = std::max(0.0f, parts[g].health - dt * 0.25f * (ias / d.gearLimit - 0.9f));
        }
    }
    float ft = clampf(ctl.flaps, 0, 1);
    if (ias > d.flapLimit) {
        if (d.nation == Nation::USN) ft = 0;   // US Navy flap blow-up valve retracts them
        else if (flapPos > 0.1f) { parts[P_WING_IN_L].holes += dt * 0.01f; parts[P_WING_IN_R].holes += dt * 0.01f; }
    }
    if (hyd) flapPos = approach(flapPos, ft, dt / 5.0f);
    if (d.hasHook && !parts[P_HOOK].detached) hookPos = approach(hookPos, ctl.hookDown ? 1.0f : 0.0f, dt / 1.5f);
    if (d.diveBrakeCdA > 0) diveBrakePos = approach(diveBrakePos, ctl.diveBrakes ? 1.0f : 0.0f, dt / 2.0f);
}

void Aircraft::startFire(int where) {
    if (where == P_ENGINE) {
        if (eng.fire > 0) return;
        eng.fire = 0.25f;
        event(EvKind::EngineFire, P_ENGINE, center(def->parts[P_ENGINE].box), "engine fire");
        return;
    }
    for (Tank& t : tanks)
        if (t.part == where && t.fire <= 0 && !parts[where].detached && t.fuel > 1) {
            t.fire = 0.25f;
            event(EvKind::Fire, where, center(def->parts[where].box), std::string("fire in ") + partName(where));
        }
}

static int hostPanel(int tankPart) {
    return tankPart == P_FUEL_L ? P_WING_IN_L : tankPart == P_FUEL_R ? P_WING_IN_R : P_FUS_FWD;
}

void Aircraft::stepDamage(float dt) {
    const AircraftDef& d = *def;
    // ---- fuel tanks: leaks (self-sealing tanks close bullet holes), fires, explosions ----
    for (int i = 0; i < 3; ++i) {
        Tank& t = tanks[i];
        if (parts[t.part].detached || !d.parts[t.part].present) { t.fuel = 0; t.fire = 0; smokeFuel[i] = false; continue; }
        if (d.selfSealing && t.sealedCm2 > 0) {   // the rubber liner swells shut over bullet holes in seconds
            t.sealedCm2 *= std::exp(-dt / 3.5f);
            if (t.sealedCm2 < 0.02f) t.sealedCm2 = 0;
        }
        const float leak = t.leakCm2 + t.sealedCm2;
        if (leak > 0 && t.fuel > 0) {
            const float head = std::sqrt(clampf(t.fuel / std::max(t.cap, 1.0f), 0.05f, 1.0f));
            t.fuel = std::max(0.0f, t.fuel - leak * 0.22f * head * dt);
        }
        smokeFuel[i] = leak > 0.15f && t.fuel > 0.5f;
        if (t.fire > 0) {
            const bool fuelLeft = t.fuel > 0.5f;
            t.fire = clampf(t.fire + (fuelLeft ? 0.22f : -0.3f) * dt, 0, 1);
            t.fuel = std::max(0.0f, t.fuel - t.fire * 0.4f * dt);
            const int host = hostPanel(t.part);
            parts[host].spar -= t.fire * (d.selfSealing ? 0.018f : 0.035f) * dt;   // aluminium burns through
            parts[host].holes += t.fire * 0.004f * dt;
            if (t.part == P_FUEL_FUS || i == 0) { pilot.health -= t.fire * 0.025f * dt; if (pilot.health <= 0 && !pilot.dead) { pilot.dead = true; event(EvKind::PilotKilled, P_PILOT, d.eye, "pilot killed by fire"); } }
            // blow-out in a fast dive
            if (ias > 125 && rng.chance((d.selfSealing ? 0.12f : 0.04f) * dt * (ias / 125.0f))) {
                t.fire = 0; event(EvKind::Extinguished, t.part, center(d.parts[t.part].box), std::string("fire in ") + partName(t.part) + " blown out");
            }
            // vapour explosion in an unprotected tank
            const float ullage = 1.0f - t.fuel / std::max(t.cap, 1.0f);
            if (!d.co2Purge && rng.chance(0.05f * t.fire * ullage * dt * 6.0f)) {
                event(EvKind::Explosion, t.part, center(d.parts[t.part].box), std::string(partName(t.part)) + " exploded");
                parts[host].spar = 0; t.fire = 0; t.fuel = 0;
                applyBlast(toWorld(center(d.parts[t.part].box)), 0.15f, 2.5f, lastAttacker, 0);
            }
            if (parts[host].spar <= 0 && !parts[host].detached) detach(host, "burned through");
        }
    }
    // ---- engine fire ----
    if (eng.fire > 0) {
        eng.fire = clampf(eng.fire + ((eng.oil > 1 || fuelTotal() > 1) ? 0.12f : -0.3f) * dt, 0, 1);
        parts[P_FUS_FWD].spar -= eng.fire * 0.01f * dt;
        eng.wear = std::min(1.0f, eng.wear + eng.fire * 0.02f * dt);
        if (rng.chance(eng.fire * 0.02f * dt)) startFire(P_FUEL_FUS);   // spreads back through the firewall
        if (ias > 120 && rng.chance(0.05f * dt)) { eng.fire = 0; event(EvKind::Extinguished, P_ENGINE, center(d.parts[P_ENGINE].box), "engine fire blown out"); }
    }
    // ---- overspeed: flutter, skin wrinkling, control surfaces torn away ----
    if (ias > d.vne && status == Status::Flying) {
        const float over = ias / d.vne - 1.0f;
        for (int p : {P_AIL_L, P_AIL_R, P_ELEV_L, P_ELEV_R, P_RUDDER})
            if (d.parts[p].present && !parts[p].detached && rng.chance(over * 2.0f * dt)) {
                parts[p].health -= 0.4f;
                if (parts[p].health <= 0) detach(p, "flutter");
                else event(EvKind::Hit, p, center(d.parts[p].box), std::string(partName(p)) + " fluttering");
            }
        for (int p : {P_WING_OUT_L, P_WING_OUT_R}) parts[p].spar -= over * 0.25f * dt;
    }
    if (parts[P_FUS_AFT].spar <= 0 && !parts[P_FUS_AFT].detached) detach(P_FUS_AFT, "tail shot away");
}

// ======================= contacts (deck, water) =======================
void Aircraft::contacts(float dt, const Environment& env, V3& Fw, V3& Mb) {
    const AircraftDef& d = *def;
    wheelsOnDeck = false;
    auto pointVel = [&](V3 rb) { return vel + rot.rotate(cross(omega, rb)); };
    auto addForce = [&](V3 rb, V3 f) { Fw += f; Mb += cross(rb, rot.unrotate(f)); };
    const float m = mass;
    // wheels
    struct W { V3 p; int part; float share; float latMu; };
    // the tail wheel is locked for take-off and landing (stick neutral or back), castering otherwise
    const float tailMu = ctl.pitch > -0.2f ? 0.9f : 0.3f;
    W wheels[3] = {{d.mainGear[0], P_GEAR_L, 0.45f, 0.7f}, {d.mainGear[1], P_GEAR_R, 0.45f, 0.7f}, {d.tailGear, -1, 0.10f, tailMu}};
    const bool gearOut = gearPos > 0.95f;
    for (const W& w : wheels) {
        if (!gearOut && w.part >= 0) continue;
        if (w.part >= 0 && (parts[w.part].health <= 0 || parts[w.part].detached)) continue;
        if (w.part < 0 && parts[P_FUS_AFT].detached) continue;
        const V3 rb = w.p - cgOffset;
        const V3 wp = pos + rot.rotate(rb);
        ContactQuery c = env.contact(wp);
        if ((c.kind != ContactQuery::Deck && c.kind != ContactQuery::Ground) || c.depth <= 0) continue;
        wheelsOnDeck = true; carrierId = c.carrier;
        const V3 rv = pointVel(rb) - c.surfaceVel;
        const float vn = dot(rv, c.normal);
        const float k = m * kG * w.share / 0.10f, cdamp = 2.0f * 0.55f * std::sqrt(k * m * w.share);
        float fn = std::max(0.0f, k * c.depth - cdamp * vn);
        // hard landing: the gear collapses
        if (w.part >= 0 && (-vn > 7.0f * parts[w.part].health + 0.5f || fn > m * kG * 4.5f * std::max(parts[w.part].health, 0.1f))) {
            parts[w.part].health = 0;
            event(EvKind::GearCollapse, w.part, w.p, std::string(partName(w.part)) + " collapsed");
            continue;
        }
        if (vn < -1.0f && status == Status::Flying) sinkAtTouch = std::max(sinkAtTouch, -vn);
        V3 f = c.normal * fn;
        // tyre friction: rolling along the wheel, gripping sideways
        V3 fwdT = forward() - c.normal * dot(forward(), c.normal); fwdT = norm(fwdT);
        const V3 latT = norm(cross(c.normal, fwdT));
        const float vf = dot(rv, fwdT), vl = dot(rv, latT);
        const float muRoll = (ctl.brakes && w.part >= 0) ? 0.5f : 0.025f + 0.12f * c.rough;
        // rough ground at speed: ruts and holes load the gear until it folds
        if (c.rough > 0.4f && w.part >= 0 && std::fabs(vf) > 18.0f && rng.chance(dt * (c.rough - 0.4f) * std::fabs(vf) * 0.01f)) {
            parts[w.part].health = 0;
            event(EvKind::GearCollapse, w.part, w.p, std::string(partName(w.part)) + " collapsed on rough ground");
            continue;
        }
        const float limF = m * w.share / std::max(dt, 1e-3f);
        f += fwdT * -clampf(vf * limF * 0.5f, -muRoll * fn, muRoll * fn);
        f += latT * -clampf(vl * limF * 0.5f, -w.latMu * fn, w.latMu * fn);
        addForce(rb, f);
    }
    // hard points: wingtips, nose, propeller, belly, tail
    if (status == Status::Flying || status == Status::OnDeck || status == Status::Trapped) {
        for (size_t i = 0; i < d.hardPoints.size(); ++i) {
            if ((i == 0 && parts[P_WING_OUT_L].detached) || (i == 1 && parts[P_WING_OUT_R].detached)) continue;
            if ((i == 4 || i == 5 || i >= 9) && parts[P_FUS_AFT].detached) continue;
            const V3 rb = d.hardPoints[i] - cgOffset;
            const V3 wp = pos + rot.rotate(rb);
            ContactQuery c = env.contact(wp);
            if (c.kind == ContactQuery::None || c.depth <= 0) continue;
            const V3 rv = pointVel(rb) - c.surfaceVel;
            if (c.kind == ContactQuery::Water) {
                const Euler e = toEuler(rot);
                const bool gentle = vel.y > -4.5f && len(vel) < 58 && std::fabs(e.bank) < 18 * kDeg && e.pitch > -6 * kDeg && e.pitch < 16 * kDeg;
                if (gentle && gearPos < 0.5f && !parts[P_WING_OUT_L].detached && !parts[P_WING_OUT_R].detached) { status = Status::Ditched; event(EvKind::Ditch, -1, d.hardPoints[i], "ditched"); }
                else crash("hit the water", true);
                return;
            }
            if (c.kind == ContactQuery::Obstacle) { crash(c.what ? c.what : "hit the ship", false); return; }
            // deck: a slow scrape is survivable, a fast one is a crash
            const float sp = len(rv);
            if (sp > 9.0f && (i <= 3 || i == 7)) { crash(i == 3 ? "propeller strike, nosed over" : c.kind == ContactQuery::Ground ? "cartwheeled across the ground" : "cartwheeled on the deck", false); return; }
            if (i == 3 && eng.running && eng.propDamage < 1) { eng.propDamage = 1; eng.running = false; event(EvKind::Hit, P_PROP, d.hardPoints[i], "propeller strike"); }
            const float k = m * kG / 0.06f;
            const float vn = dot(rv, c.normal);
            const float fn = std::max(0.0f, k * c.depth - 2.0f * std::sqrt(k * m) * 0.5f * vn);
            V3 f = c.normal * fn;
            const V3 vt = rv - c.normal * vn;
            if (len(vt) > 0.01f) f += norm(vt) * -std::min(0.45f * fn, m * len(vt) / std::max(dt, 1e-3f) * 0.3f);
            addForce(rb, f);
        }
    }
    // arresting hook
    if (d.hasHook && hookPos > 0.9f && !parts[P_HOOK].detached && parts[P_HOOK].health > 0) {
        const V3 rb = d.hookPoint - cgOffset;
        const V3 hp = pos + rot.rotate(rb);
        V3 f = const_cast<Environment&>(env).hookForce(*this, hp, pointVel(rb), dt);
        if (len(f) > 0) {
            const float strength = mass * kG * 6.0f * (0.3f + 0.7f * parts[P_HOOK].health);
            if (len(f) > strength) { parts[P_HOOK].detached = true; trappedWire = -1; event(EvKind::HookBroke, P_HOOK, d.hookPoint, "tail hook tore out"); }
            else {
                // the shank carries the pull to its pivot on the tail cone, angled down: it holds the tail on the deck
                const V3 pivot = d.hookPoint + V3{0.9f, 0.5f, 0} - cgOffset;
                addForce(pivot, f + V3{0, -0.55f * len(f), 0});
            }
        }
    }
}

void Aircraft::crash(const char* why, bool water) {
    if (status == Status::Crashed) return;
    status = Status::Crashed;
    event(EvKind::Crash, -1, {}, why);
    (void)water;
}

// ======================= step =======================
void Aircraft::step(float dt, const Environment& envc) {
    if (status == Status::Sunk) return;
    if (status == Status::Crashed || status == Status::Ditched) {
        wreckTime += dt;
        // a wreck on a deck stays with the ship until the crash crew push it over the side
        ContactQuery c = envc.contact(pos + V3{0, -1.6f, 0});
        if (c.kind == ContactQuery::Ground) { vel = {}; omega = {}; eng.running = false; eng.thrust = 0; return; }   // on land: the wreck lies where it fell
        if (c.kind == ContactQuery::Deck && wreckTime < 45) { vel = c.surfaceVel; pos += vel * dt; omega = {}; return; }
        if (c.kind == ContactQuery::Deck) { status = Status::Sunk; pos.y = -50; return; }
        // wreck in the sea: settle and sink
        vel = vel * std::max(0.0f, 1.0f - 1.5f * dt);
        vel.y -= (status == Status::Ditched ? 0.05f : 0.6f) * dt * 3;
        pos += vel * dt;
        if (pos.y < -40) status = Status::Sunk;
        omega = omega * std::max(0.0f, 1.0f - 2.0f * dt);
        rot = rot.integrated(omega, dt);
        eng.running = false; eng.thrust = 0;
        return;
    }
    Environment& env = const_cast<Environment&>(envc);
    timeAlive += dt;
    mass = massNow();
    if (chargeTimer > 0 && (chargeTimer -= dt) <= 0) for (bool& j : gunFeedJam) j = false;
    stepSystems(dt);
    stepEngine(dt);
    V3 Fb, Mb;
    computeForces(env, Fb, Mb, dt);
    if (status == Status::Crashed) return;
    V3 Fw = rot.rotate(Fb);
    V3 Fc{}, Mc{};
    contacts(dt, env, Fc, Mc);
    if (status == Status::Crashed || status == Status::Ditched) return;
    // specific force along body up = load factor
    const V3 nonGrav = Fw + Fc;
    gLoad = dot(rot.unrotate(nonGrav), {0, 1, 0}) / (mass * kG);
    Fw += Fc; Mb += Mc;
    Fw.y -= mass * kG;
    // integrate (semi-implicit Euler)
    vel += Fw * (dt / mass);
    pos += vel * dt;
    const float scale = mass / def->designMass;
    V3 I = def->inertia * std::max(scale, 0.5f);
    // a missing outer wing panel shifts roll inertia a lot
    if (parts[P_WING_OUT_L].detached || parts[P_WING_OUT_R].detached) I.x *= 0.7f;
    const V3 Iw = mul(I, omega);
    const V3 domega = {(Mb.x - (cross(omega, Iw)).x) / I.x, (Mb.y - (cross(omega, Iw)).y) / I.y, (Mb.z - (cross(omega, Iw)).z) / I.z};
    omega += domega * dt;
    // rotational limit (numerical safety for tumbling wreckage)
    const float wl = len(omega); if (wl > 12) omega = omega * (12 / wl);
    rot = rot.integrated(omega, dt);
    // derived flight data
    const V3 vAir = vel - env.wind;
    tas = len(vAir);
    ias = tas * std::sqrt(rho / 1.225f);
    altitude = pos.y; vs = vel.y;
    vibration = clampf(eng.roughness * 0.5f + buffet * 0.6f + (ias > def->vne ? 0.8f : 0), 0, 2);
    if (status == Status::OnDeck && !wheelsOnDeck && pos.y > 25) status = Status::Flying;
    if (status == Status::Flying && wheelsOnDeck && tas < 30 && trappedWire < 0) status = Status::OnDeck;
    stepDamage(dt);
}

// ======================= damage =======================
void Aircraft::event(EvKind k, int part, V3 bodyPoint, const std::string& text) {
    DamageEvent e{k, part, toWorld(bodyPoint), vel, text};
    events.push_back(std::move(e));
}

void Aircraft::detach(int p, const char* why) {
    if (parts[p].detached || !def->parts[p].present) return;
    parts[p].detached = true;
    // CG moves away from the lost mass; keep the airframe where it is in the world
    const float mp = def->parts[p].mass;
    if (mp > 0 && mass > mp) {
        const V3 c = center(def->parts[p].box);
        const V3 newCg = (cgOffset * mass - c * mp) / (mass - mp);
        pos += rot.rotate(newCg - cgOffset);
        cgOffset = newCg;
    }
    DamageEvent e{EvKind::Detached, p, toWorld(center(def->parts[p].box)), vel + rot.rotate(cross(omega, center(def->parts[p].box) - cgOffset)),
                  std::string(partName(p)) + " torn off (" + why + ")"};
    events.push_back(e);
    // children go with it
    for (int c = 0; c < P_COUNT; ++c)
        if (def->parts[c].present && def->parts[c].parent == p && !parts[c].detached) detach(c, why);
    // consequences
    for (Tank& t : tanks) if (t.part == p) { t.fuel = 0; t.fire = 0; }
    if (p == P_WING_IN_L) { parts[P_FUEL_L].detached = true; parts[P_CABLE_AIL_L].severed = true; }
    if (p == P_WING_IN_R) { parts[P_FUEL_R].detached = true; parts[P_CABLE_AIL_R].severed = true; }
    if (p == P_FUS_AFT) { parts[P_CABLE_ELEV].severed = parts[P_CABLE_RUD].severed = true; }
    mass = massNow();
}

static float holeArea(const AmmoDef& a, bool he) {
    const float r = a.caliberMM * 0.5e-3f;
    return he ? 0.03f : kPi * r * r * 3.0f;   // entry plus a torn exit
}

void Aircraft::hitPart(int p, const Projectile& pr, V3 bp, float sev, bool he, float now) {
    (void)now;
    const AircraftDef& d = *def;
    const AmmoDef& am = ammoDef(pr.kind);
    PartState& ps = parts[p];
    const float holeCm2 = holeArea(am, he) * 1e4f;
    char buf[128];
    switch (d.parts[p].kind) {
    case PartKind::Panel:
    case PartKind::Fuselage: {
        ps.holes += holeArea(am, he) * (he ? 1.0f : 0.7f);
        const float sparHit = std::fabs(bp.x - d.parts[p].sparX) < 0.2f || d.parts[p].sparX > 1e8f;
        if (sparHit) {
            const float dmg = (d.parts[p].sparX > 1e8f ? 0.012f : 0.06f) * sev * (he ? 4.0f : 1.0f);
            ps.spar = std::max(0.0f, ps.spar - dmg);
        }
        if (p == P_FUS_AFT && ps.spar <= 0) detach(p, "tail shot away");
        break;
    }
    case PartKind::ControlSurface:
        ps.health -= 0.18f * sev + (he ? 0.45f : 0.04f);
        if (ps.health <= 0) detach(p, "shot away");
        else if (rng.chance(0.06f * sev + (he ? 0.15f : 0))) { ps.jammed = true; ps.jamAngle = defl[p == P_RUDDER ? 2 : (p == P_ELEV_L || p == P_ELEV_R) ? 1 : 0] * (p == P_AIL_L ? 1.0f : -1.0f); std::snprintf(buf, sizeof buf, "%s jammed", partName(p)); event(EvKind::Hit, p, bp, buf); }
        break;
    case PartKind::Cable:
        if (!ps.severed) { ps.severed = true; std::snprintf(buf, sizeof buf, "%s severed", partName(p)); event(EvKind::CableCut, p, bp, buf); }
        break;
    case PartKind::Engine: {
        if (rng.chance(0.45f * sev + (he ? 0.5f : 0))) {
            eng.cylindersOut = std::min(float(d.engine.cylinders), eng.cylindersOut + (he ? 2.0f : 1.0f));
            event(EvKind::CylinderOut, p, bp, "cylinder hit");
        }
        if (rng.chance(0.35f + (he ? 0.3f : 0))) { eng.oilLeakCm2 += holeCm2 * 0.6f; event(EvKind::OilLeak, p, bp, "oil line hit"); }
        if (rng.chance(0.07f)) eng.pumpDamage = std::min(1.0f, eng.pumpDamage + 0.5f);
        if (rng.chance(0.05f) && !eng.governorBroken) { eng.governorBroken = true; event(EvKind::Hit, p, bp, "prop governor shot out"); }
        if (rng.chance(0.03f + 0.07f * am.incendiary + (he ? 0.08f : 0))) startFire(P_ENGINE);
        ps.health -= 0.05f * sev + (he ? 0.15f : 0);
        if (ps.health <= 0 && !eng.seized) { eng.seized = true; eng.running = false; event(EvKind::EngineSeized, p, bp, "engine smashed"); }
        break;
    }
    case PartKind::Prop:
        eng.propDamage = std::min(1.0f, eng.propDamage + 0.12f * sev + (he ? 0.3f : 0));
        event(EvKind::Hit, p, bp, "propeller blade hit");
        break;
    case PartKind::OilTank:
        eng.oilLeakCm2 += holeCm2;
        event(EvKind::OilLeak, p, bp, "oil tank holed");
        if (rng.chance(0.04f * am.incendiary)) startFire(P_ENGINE);
        break;
    case PartKind::OilCooler:
        eng.coolerDamage = std::min(1.0f, eng.coolerDamage + 0.3f * sev + (he ? 0.4f : 0));
        eng.oilLeakCm2 += holeCm2 * 0.5f;
        event(EvKind::OilLeak, p, bp, "oil cooler holed");
        break;
    case PartKind::FuelTank: {
        Tank* t = nullptr;
        for (Tank& x : tanks) if (x.part == p) t = &x;
        if (!t) break;
        const Box& b = d.parts[p].box;
        const float level = b.lo.y + (b.hi.y - b.lo.y) * clampf(t->fuel / std::max(t->cap, 1.0f), 0, 1);
        const bool vapour = bp.y > level;
        if (d.selfSealing && !he) t->sealedCm2 += holeCm2; else t->leakCm2 += holeCm2;
        if (t->fuel > 0.5f) { std::snprintf(buf, sizeof buf, "%s holed", partName(p)); event(EvKind::FuelLeak, p, bp, buf); }
        // a self-sealing liner keeps the fuel mist a round sprays out through the hole away from the incendiary flash
        float base = vapour ? (d.co2Purge ? 0.05f : d.selfSealing ? 0.18f : 0.40f) : (d.selfSealing ? 0.05f : 0.14f);
        float pFire = base * am.incendiary + (he ? (d.selfSealing ? 0.15f : 0.35f) : 0) + (am.tracer ? 0.03f : 0);
        if (t->fuel > 0.5f && rng.chance(pFire)) startFire(p);
        if (vapour && he && !d.co2Purge && rng.chance(0.3f)) {
            event(EvKind::Explosion, p, bp, std::string(partName(p)) + " vapour exploded");
            parts[hostPanel(p)].spar = 0; t->fuel = 0;
            if (hostPanel(p) != P_FUS_FWD) detach(hostPanel(p), "tank explosion");
        }
        break;
    }
    case PartKind::Pilot: {
        const float dmg = 0.32f * sev + (he ? 0.45f : 0.05f);
        pilot.health -= dmg; pilot.bleed += dmg * 0.006f;
        if (pilot.health <= 0) { pilot.health = 0; if (!pilot.dead) { pilot.dead = true; event(EvKind::PilotKilled, p, bp, "pilot killed"); } }
        else event(EvKind::PilotHit, p, bp, pilot.health < 0.4f ? "pilot badly wounded" : "pilot wounded");
        break;
    }
    case PartKind::Glass:
        windscreenCracks += 1;
        break;
    case PartKind::Hydraulics:
        if (hydraulics) { hydraulics = false; event(EvKind::Hit, p, bp, "hydraulics shot out"); }
        break;
    case PartKind::Gear:
        ps.health = std::max(0.0f, ps.health - 0.4f * sev - (he ? 0.4f : 0));
        break;
    case PartKind::Hook:
        ps.health = std::max(0.0f, ps.health - 0.5f * sev - (he ? 0.5f : 0));
        break;
    case PartKind::Guns: {
        for (size_t i = 0; i < d.guns.size(); ++i)
            if (d.guns[i].part == p && !gunsJammed[i] && rng.chance(0.3f * sev + (he ? 0.4f : 0))) { gunsJammed[i] = true; event(EvKind::GunsOut, p, bp, "gun knocked out"); break; }
        // 20mm ammunition in the wing drums can cook off
        bool heAmmo = false; for (auto& g : d.guns) if (g.part == p && !g.belt.empty() && ammoDef(g.belt[0]).heKg > 0) heAmmo = true;
        if (heAmmo && rng.chance(0.04f * am.incendiary + (he ? 0.08f : 0))) {
            event(EvKind::Explosion, p, bp, "ammunition cooked off");
            applyBlast(toWorld(bp), 0.05f, 1.6f, pr.owner, now);
        }
        break;
    }
    case PartKind::Bomb:
        if (bombAboard && rng.chance(0.02f * am.incendiary + (he ? 0.05f : 0))) {
            bombAboard = false;
            event(EvKind::Explosion, p, bp, "bomb detonated");
            for (int q : {P_WING_IN_L, P_WING_IN_R, P_FUS_FWD, P_FUS_AFT}) parts[q].spar = 0;
            pilot.dead = true; pilot.health = 0;
            detach(P_WING_IN_L, "bomb explosion"); detach(P_WING_IN_R, "bomb explosion"); detach(P_FUS_AFT, "bomb explosion");
        }
        break;
    case PartKind::Gunner:
        ps.health -= 0.4f * sev + (he ? 0.6f : 0.1f);
        if (ps.health <= 0 && !ps.detached) { ps.health = 0; event(EvKind::Hit, p, bp, "rear gunner hit"); }
        break;
    case PartKind::Armor: break;
    }
}

bool Aircraft::applyHit(const Projectile& pr, V3 w0, V3 wdir, int shooter, float now) {
    if (!def) return false;
    const AmmoDef& am = ammoDef(pr.kind);
    const bool he = am.heKg > 0;
    // segment through the airframe in body coordinates (8 m covers any of these aircraft)
    const V3 p0 = toBody(w0);
    const V3 dir = norm(rot.unrotate(wdir));
    const V3 seg = dir * 22.0f;
    struct H { float t; int part; };
    H hits[P_COUNT]; int n = 0;
    for (int p = 0; p < P_COUNT; ++p) {
        if (!def->parts[p].present || parts[p].detached) continue;
        float t0, t1;
        if (segBox(p0, seg, def->parts[p].box, t0, t1)) hits[n++] = {t0, p};
    }
    // nearest first; at equal entry the enclosing (bigger) box is crossed first
    auto vol = [&](int p) { const Box& b = def->parts[p].box; const V3 e = b.hi - b.lo; return e.x * e.y * e.z; };
    std::sort(hits, hits + n, [&](const H& a, const H& b) { return std::fabs(a.t - b.t) > 1e-4f ? a.t < b.t : vol(a.part) > vol(b.part); });
    float pen = pr.pen();
    const float sev = clampf(pr.energyKJ() / 15.0f, 0.05f, 2.0f);
    bool marked = false, any = false;
    for (int i = 0; i < n; ++i) {
        const int p = hits[i].part;
        const PartDef& pd = def->parts[p];
        const V3 bp = p0 + seg * hits[i].t;
        if (!marked && (pd.kind == PartKind::Panel || pd.kind == PartKind::Fuselage || pd.kind == PartKind::ControlSurface || pd.kind == PartKind::Engine || pd.kind == PartKind::Glass)) {
            if (marks.size() > 160) marks.erase(marks.begin());
            marks.push_back({bp, he ? 0.35f : am.caliberMM * 0.012f + 0.05f, p, false});
            marked = true;
        }
        if (!rng.chance(pd.hitChance)) continue;
        if (!marked && pd.kind != PartKind::Prop && pd.kind != PartKind::Cable) continue;   // grazed the box, missed the airframe
        lastAttacker = shooter; lastHitTime = now; any = true;
        if (pd.armorMM > 0) {
            const float axis = pd.armorAxis == 0 ? dir.x : pd.armorAxis == 1 ? dir.y : dir.z;
            const float c = std::fabs(axis);
            const float eff = pd.armorMM / std::max(c, 0.1f);
            if (pd.kind == PartKind::Glass) windscreenCracks += 1;
            if (c < 0.34f) { events.push_back({EvKind::Hit, p, toWorld(bp), vel, "ricochet off " + std::string(partName(p))}); return true; }
            if (pen < eff) {
                events.push_back({EvKind::Hit, p, toWorld(bp), vel, std::string(partName(p)) + " stopped a round"});
                if (he) applyBlast(toWorld(bp - dir * 0.05f), am.heKg, 4.5f * std::cbrt(am.heKg), shooter, now);
                return true;
            }
            pen -= eff;
            continue;
        }
        if (he && pd.resist > 0.2f) {   // contact fuze: bursts just inside the skin
            hitPart(p, pr, bp, sev, true, now);
            applyBlast(toWorld(bp + dir * 0.1f), am.heKg, 4.5f * std::cbrt(am.heKg), shooter, now);
            return true;
        }
        hitPart(p, pr, bp, sev, false, now);
        pen -= pd.resist;
        if (pen <= 0) return true;
    }
    return any;
}

void Aircraft::applyBlast(V3 wp, float heKg, float radius, int shooter, float now) {
    if (!def || !alive()) return;
    static int depth = 0;   // cook-offs and tank explosions can chain; keep it bounded
    if (depth > 2) return;
    struct Guard { Guard() { ++depth; } ~Guard() { --depth; } } guard;
    lastAttacker = shooter; lastHitTime = now;
    const V3 bp = toBody(wp);
    const float kgScale = std::cbrt(heKg / 0.01f);   // 1 = a 20mm shell
    // blast and close fragments: every part within the radius
    for (int p = 0; p < P_COUNT; ++p) {
        if (!def->parts[p].present || parts[p].detached) continue;
        const float dd = boxDistance(def->parts[p].box, bp);
        if (dd > radius) continue;
        const float s = (1.0f - dd / radius) * std::min(kgScale, 6.0f);
        if (def->parts[p].armorMM > 0) continue;
        Projectile frag; frag.kind = A_FRAG; frag.vel = {900, 0, 0}; frag.owner = shooter;
        switch (def->parts[p].kind) {
        case PartKind::Panel: case PartKind::Fuselage:
            parts[p].holes += 0.03f * s;
            parts[p].spar = std::max(0.0f, parts[p].spar - 0.22f * s);
            if (p == P_FUS_AFT && parts[p].spar <= 0) detach(p, "tail blown off");
            break;
        default:
            if (rng.chance(clampf(0.6f * s, 0, 1))) hitPart(p, frag, center(def->parts[p].box), s, true, now);
            break;
        }
    }
    if (marks.size() > 160) marks.erase(marks.begin());
    marks.push_back({bp, std::min(0.25f + 0.1f * kgScale, 1.2f), -1, true});
    // wings that lost their spar give way under load in computeForces; detach immediately if nothing is left
    for (int p : {P_WING_OUT_L, P_WING_OUT_R, P_WING_IN_L, P_WING_IN_R, P_STAB_L, P_STAB_R, P_FIN})
        if (def->parts[p].present && !parts[p].detached && parts[p].spar <= 0.02f) detach(p, "blown apart");
}

void Aircraft::bailOut() {
    if (pilot.bailedOut || pilot.dead || status != Status::Flying) return;
    pilot.bailedOut = true;
    ctl.pitch = ctl.roll = ctl.yaw = 0; ctl.fire = false;
    event(EvKind::BailOut, P_PILOT, def->eye, "bailed out");
}
// Methyl-bromide / CO2 bottle on the engine section: one shot, works on an engine fire (not on a wing-tank fire).
bool Aircraft::useExtinguisher() {
    if (eng.extinguishers <= 0) return false;
    eng.extinguishers = 0;
    if (eng.fire > 0 && rng.chance(eng.running ? 0.6f : 0.85f)) {   // cutting the mixture first starves the fire
        eng.fire = 0; event(EvKind::Extinguished, P_ENGINE, center(def->parts[P_ENGINE].box), "engine fire extinguished");
        return true;
    }
    event(EvKind::Hit, P_ENGINE, center(def->parts[P_ENGINE].box), eng.fire > 0 ? "extinguisher fired: engine still burning" : "extinguisher fired");
    return false;
}
bool Aircraft::gunUsable(int i) const {
    const GunDef& g = def->guns[size_t(i)];
    if (gunsJammed[i] || gunFeedJam[i] || ammo[size_t(i)] <= 0) return false;
    if (g.part >= 0 && parts[g.part].detached) return false;
    return true;
}
float Aircraft::approachSpeed() const { return def->approachKt * kKnot; }

// ======================= queries =======================
float Aircraft::totalHoles() const { float h = 0; for (auto& p : parts) h += p.holes; return h; }
float Aircraft::wingIntegrity(int s) const {
    const int in = s == 0 ? P_WING_IN_L : P_WING_IN_R, out = s == 0 ? P_WING_OUT_L : P_WING_OUT_R;
    if (parts[in].detached) return 0;
    float a = parts[in].spar * (1 - std::min(0.5f, parts[in].holes));
    float b = parts[out].detached ? 0 : parts[out].spar * (1 - std::min(0.5f, parts[out].holes));
    return std::min(a, b);
}
bool Aircraft::onFire() const { return eng.fire > 0 || tanks[0].fire > 0 || tanks[1].fire > 0 || tanks[2].fire > 0; }
float Aircraft::burnIntensity() const { return std::max({eng.fire, tanks[0].fire, tanks[1].fire, tanks[2].fire}); }

std::string Aircraft::statusLine() const {
    std::string s;
    auto add = [&](const char* t) { if (!s.empty()) s += ", "; s += t; };
    if (pilot.dead) add("pilot dead");
    else if (pilot.health < 1) add(pilot.health < 0.4f ? "pilot badly wounded" : "pilot wounded");
    if (onFire()) add("ON FIRE");
    if (eng.seized) add("engine seized");
    else if (!eng.running) add("engine out");
    else if (eng.cylindersOut > 0) add("engine damaged");
    if (eng.oilLeakCm2 > 0) add("oil leak");
    if (tanks[0].leakCm2 + tanks[1].leakCm2 + tanks[2].leakCm2 + tanks[0].sealedCm2 + tanks[1].sealedCm2 + tanks[2].sealedCm2 > 0.05f) add("fuel leak");
    for (int p : {P_WING_OUT_L, P_WING_OUT_R, P_WING_IN_L, P_WING_IN_R, P_FUS_AFT, P_STAB_L, P_STAB_R, P_FIN})
        if (def->parts[p].present && parts[p].detached) add((std::string(partName(p)) + " gone").c_str());
    for (int p : {P_CABLE_ELEV, P_CABLE_RUD, P_CABLE_AIL_L, P_CABLE_AIL_R})
        if (parts[p].severed && !parts[P_FUS_AFT].detached) add((std::string(partName(p)) + " cut").c_str());
    if (!hydraulics) add("hydraulics out");
    return s.empty() ? "no damage" : s;
}

} // namespace pac
