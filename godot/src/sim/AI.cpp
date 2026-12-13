#include <cstdlib>
#include <cstdio>
#include "AI.hpp"

namespace pac {

static constexpr float kAiDt = 1.0f / 240.0f;
static constexpr float kGSlew = 6.0f;   // g per second the AI pilot moves its load-factor demand

// Load-factor loop on the elevator. A pilot does not slam the stick: the demand moves at a few g per second, and
// the loop is damped on pitch rate.
static void gLoop(Aircraft& a, float gCmd) {
    a.apGCmd += clampf(gCmd - a.apGCmd, -kGSlew * kAiDt, kGSlew * kAiDt);
    const float gErr = a.apGCmd - a.gLoad;
    // the elevator's bite grows with dynamic pressure: soften the loop when fast, or it overshoots into a wing failure
    const float sched = clampf((125.0f / std::max(a.tas, 60.0f)) * (125.0f / std::max(a.tas, 60.0f)), 0.35f, 1.0f);
    a.apPitchI = clampf(a.apPitchI + 0.9f * sched * gErr * kAiDt, -1, 1);
    a.ctl.pitch = clampf(a.apPitchI + sched * (0.22f * gErr - 0.25f * a.omega.z), -1, 1);
}

// Bank-to-turn steering: roll the lift vector toward the acceleration the turn needs (plus 1 g against gravity),
// then fly a load-factor loop on the elevator. Works for gentle cruise and full-deflection dogfighting alike.
void steerTo(Aircraft& a, V3 dir, float maxG, float precision, bool velocityVector) {
    dir = norm(dir);
    // do not ask for a climb the airspeed cannot pay for: the allowed flight-path angle grows with speed above the stall
    {
        const float h = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        const float gMax = clampf((a.ias / a.approachSpeed() - 1.15f) * 80.0f, 2.0f, 70.0f) * kDeg;
        if (h > 1e-3f && std::atan2(dir.y, h) > gMax) dir = V3{dir.x / h * std::cos(gMax), std::sin(gMax), dir.z / h * std::cos(gMax)};
    }
    const V3 u = a.up(), r = a.right();
    const V3 f = velocityVector && len(a.vel) > 20 ? norm(a.vel) : a.forward();
    const float cosOff = clampf(dot(dir, f), -1, 1);
    const float off = std::acos(cosOff);
    V3 perp = dir - f * cosOff;
    if (len(perp) < 1e-4f) perp = u;
    const float V = std::max(a.tas, 30.0f);
    // fine tracking (guns on a target): a softer loop near the target, or the nose hunts back and forth across it
    const float k = precision > 0 && off < 5 * kDeg ? 2.2f - 1.0f * precision : 2.2f;
    const float turnAcc = std::min(maxG * kG, k * off * V);
    V3 req = norm(perp) * turnAcc + V3{0, kG, 0};
    req -= f * dot(req, f);
    float rollErr = std::atan2(dot(req, r), dot(req, u));
    // near the target: do not roll hard for tiny corrections
    if (off < 4 * kDeg && std::fabs(rollErr) > 60 * kDeg && std::fabs(rollErr) < 120 * kDeg) rollErr = 0;
    // a small correction down: push the stick, don't roll inverted to pull it
    // (only right way up: inverted, the same geometry means roll upright and pull, not push on toward the ground)
    if (off < 25 * kDeg && std::fabs(rollErr) >= 120 * kDeg && u.y > 0.2f) rollErr = wrapPi(rollErr + kPi);
    float gCmd = clampf(dot(req, u) / kG, -1.5f, maxG);
    if (std::fabs(rollErr) > 70 * kDeg) gCmd = std::min(gCmd, 1.5f);      // roll first, then pull
    if (a.stallWarning > 0.4f) gCmd = std::min(gCmd, a.gLoad - 0.4f);       // ease off at the buffet
    a.ctl.roll = clampf(2.6f * rollErr - 0.55f * a.omega.x, -1, 1);
    gLoop(a, gCmd);
    // rudder: keep the ball centred, fine aim with the rudder when the target is almost on the nose
    float yaw = clampf(3.0f * a.slip, -0.6f, 0.6f);
    if (precision > 0 && off < 4 * kDeg) yaw += clampf(dot(norm(perp), r) * off * 25.0f * precision, -0.5f, 0.5f);
    a.ctl.yaw = clampf(yaw, -1, 1);
}

void holdSpeed(Aircraft& a, float targetIas) {
    const float err = targetIas - a.ias;
    a.ctl.throttle = clampf(a.ctl.throttle + err * 0.0008f, 0.05f, 1.0f);
    if (err > 25) a.ctl.throttle = 1;
    if (err < -25) a.ctl.throttle = std::min(a.ctl.throttle, 0.3f);
}

V3 leadDirection(const Aircraft& s, const Aircraft& t, float mv) {
    V3 rel = t.pos - s.pos;
    float tf = len(rel) / mv;
    for (int i = 0; i < 3; ++i) {
        rel = t.pos + (t.vel - s.vel) * tf - s.pos;
        tf = len(rel) / (mv * 0.92f);
    }
    rel.y += 0.5f * kG * tf * tf;   // bullets drop
    return norm(rel);
}

static float muzzleVelocity(const Aircraft& a) {
    float best = 0; for (auto& g : a.def->guns) best = std::max(best, ammoDef(g.belt[0]).mv);
    return best > 0 ? best : 800.0f;
}

static bool threatening(const Aircraft& me, const Aircraft& o, float range) {
    const V3 rel = me.pos - o.pos;
    const float d = len(rel);
    if (d > range) return false;
    return dot(norm(rel), o.forward()) > std::cos(25 * kDeg);   // his nose is on me
}

static float horizDist(V3 a, V3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

static void flyTo(Aircraft& a, V3 point, float maxG) { steerTo(a, point - a.pos, maxG); }

static void formation(World& w, AIPilot& p, Aircraft& a) {
    Aircraft& l = w.ac(p.leader);
    const V3 slot = l.pos + l.rot.rotate(p.slot) + l.vel * 1.5f;
    const V3 aimPt = slot + l.forward() * 250.0f;
    steerTo(a, aimPt - a.pos, 3.0f);
    const float along = dot(slot - a.pos, l.forward());
    holdSpeed(a, l.ias + clampf(along * 0.08f, -15, 25));
}

// Ground (sea, island, tree tops) avoidance overrides everything.
static bool avoidSea(World& w, Aircraft& a) {
    // the height above what is below, and the highest ground along the next few seconds of flight path
    const float under = w.surfaceY(a.pos.x, a.pos.z);
    float ahead = under;
    const V3 hv{a.vel.x, 0, a.vel.z};
    for (float t = 2.0f; t <= 10.0f; t += 2.0f) { const V3 q = a.pos + hv * t; ahead = std::max(ahead, w.surfaceY(q.x, q.z) - 6.0f * (t - 2.0f)); }
    const float agl = a.pos.y - under;
    const float terrainShort = a.pos.y - ahead;
    // height a pull-out at about 4 g needs from this dive angle and speed (plus a margin for the elevator to bite)
    const float v = std::max(len(a.vel), 1.0f), sinG = clampf(-a.vel.y / v, 0, 1);
    const float pullAlt = sinG > 0 ? v * v / (kG * 3.5f) * (1.0f - std::sqrt(1.0f - sinG * sinG)) * 1.3f + 2.0f * -a.vel.y : 0.0f;
    const float tti = a.vel.y < -1 ? (agl - 20) / -a.vel.y : 1e9f;
    // rolled over: the roll back upright comes first, and a split-S from here would need two turn radii of sky
    const float bank = std::fabs(toEuler(a.rot).bank);
    const float rollTime = bank / (70 * kDeg);
    const bool lowInverted = bank > 100 * kDeg && agl < 2.0f * v * v / (kG * 4.0f) + 100;
    if (agl < 60 || terrainShort < 70 || tti < 3.0f + rollTime || agl < pullAlt + 60 + rollTime * std::max(-a.vel.y, 0.0f) || lowInverted) {
        V3 d = a.forward(); d.y = std::max(d.y, terrainShort < 70 ? 0.5f : 0.35f);
        steerTo(a, d, 5.0f);
        a.ctl.throttle = v > 190 ? 0.3f : 1.0f;
        return true;
    }
    return false;
}

static bool isBomber(const Aircraft& o) { return o.def->type == Type::SBD || o.def->type == Type::B5N; }

static int pickTarget(World& w, AIPilot& p, Aircraft& a) {
    int best = -1; float bestScore = 1e9f;
    for (auto& op : w.aircraft) {
        Aircraft& o = *op;
        if (o.side == a.side || !o.alive() || o.status != Status::Flying || w.doomed(o)) continue;
        const float d = len(o.pos - a.pos);
        float score = d;
        if (isBomber(o) && o.bombAboard) score *= 0.4f;       // the bombers are the job
        else if (isBomber(o)) score *= 0.7f;
        if (threatening(a, o, 1500)) score *= 0.25f;          // unless someone is on my tail
        if (p.role == Role::Escort && d > 7000) continue;
        if (d > 25000) continue;
        if (score < bestScore) { bestScore = score; best = o.id; }
    }
    return best;
}

static bool enemiesAirborne(const World& w, Nation side, V3 near, float range) {
    for (auto& op : w.aircraft) {
        const Aircraft& o = *op;
        if (o.side != side && o.alive() && o.status == Status::Flying && !w.doomed(o) && len(o.pos - near) < range) return true;
    }
    return false;
}

static void fighterThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    p.retarget -= dt;
    if (p.retarget <= 0 || p.target < 0 || !w.ac(p.target).alive() || w.doomed(w.ac(p.target))) {
        p.target = pickTarget(w, p, a); p.retarget = 3.0f + a.rng.uniform() * 2;
        p.aimJitter = V3{a.rng.normal(), a.rng.normal(), a.rng.normal()} * (1.0f - p.skill) * 0.012f;
    }
    a.ctl.fire = false;
    if (p.target < 0) {
        // no business: escorts stay with the bombers, fighters patrol, and go home when the sky is clear
        if (p.leader >= 0 && w.ac(p.leader).alive()) { formation(w, p, a); return; }
        if (p.recover && p.role != Role::Drone && a.timeAlive > 60 && !enemiesAirborne(w, a.side, a.pos, 30000)) { p.state = AIState::Join; return; }
        const V3 c = p.patrolCenter;
        V3 tgt = c + V3{std::cos(w.time * 0.05f + float(a.id)) * p.patrolRadius, 0, std::sin(w.time * 0.05f + float(a.id)) * p.patrolRadius};
        tgt.y = p.cruiseAlt;
        flyTo(a, tgt, 2.5f);
        holdSpeed(a, p.cruiseIas);
        return;
    }
    Aircraft& t = w.ac(p.target);
    const V3 rel = t.pos - a.pos;
    const float dist = len(rel);
    // defensive: the target (or anyone) is on my tail
    if (threatening(a, t, 900) && dot(norm(rel), a.forward()) < 0.2f) p.state = AIState::Defend;
    else if (p.state == AIState::Defend) p.state = AIState::Engage;
    if (p.state == AIState::Extend) {
        p.timer -= dt;
        V3 d = a.forward(); d.y = -0.35f;
        steerTo(a, d, 3.0f); a.ctl.throttle = 1; a.ctl.wep = true;
        if (p.timer <= 0 || a.ias > 300 * kKnot) { p.state = AIState::Engage; a.ctl.wep = false; }
        return;
    }
    const bool zeroVsUs = a.side == Nation::USN && t.def->type == Type::A6M;
    if (p.state == AIState::Defend) {
        a.ctl.throttle = 1; a.ctl.wep = true;
        // Corsairs dive away from Zeros when fast enough; everyone else breaks into the attacker
        if (zeroVsUs && a.ias > 200 * kKnot) {
            V3 d = a.forward(); d.y = -0.8f; steerTo(a, d, p.maxG);
        } else {
            const V3 away = norm(a.pos - t.pos);
            V3 brk = norm(cross(a.forward(), V3{0, 1, 0}));
            if (dot(brk, away) > 0) brk = -brk;   // turn toward him
            steerTo(a, a.forward() * 0.3f + brk + V3{0, -0.1f, 0}, p.maxG);
        }
        return;
    }
    p.state = AIState::Engage;
    const float mv = muzzleVelocity(a);
    V3 dir = dist > 1400 ? norm(rel + t.vel * (dist / 300.0f)) : leadDirection(a, t, mv);
    dir = norm(dir + p.aimJitter);
    // too close: break off rather than collide
    const float closure = -dot(t.vel - a.vel, norm(rel));
    if (dist < 70 && closure > 5) { steerTo(a, a.up() + norm(-rel) * 0.5f, p.maxG); a.ctl.throttle = 1; return; }
    steerTo(a, dir, p.maxG, 1.0f);
    holdSpeed(a, 400 * kKnot); a.ctl.wep = dist < 2500;
    // energy tactics: a slow US fighter does not turn with a Zero
    const bool drone = w.ai[size_t(t.id)] && w.ai[size_t(t.id)]->role == Role::Drone;
    if (!drone && zeroVsUs && a.ias < 165 * kKnot && dist < 700 && dot(a.forward(), dir) < 0.9f) {
        p.state = AIState::Extend; p.timer = 12.0f; return;
    }
    // shooting: short bursts when the pipper is on
    const float offDeg = std::acos(clampf(dot(a.forward(), dir), -1, 1)) / kDeg;
    const float range = a.side == Nation::USN ? 420.0f : 330.0f;
    p.burst -= dt;
    if (dist < range && offDeg < 1.2f + 1.8f * (1 - p.skill)) { if (p.burst < -0.4f) p.burst = 0.5f + a.rng.uniform() * 0.7f; }
    a.ctl.fire = p.burst > 0;
    bool anyJam = false; for (int i = 0; i < 8; ++i) anyJam |= a.gunFeedJam[i];
    if (anyJam) a.chargeGuns();
}

static Ship* attackShip(World& w, AIPilot& p, const Aircraft& a) {
    if (p.targetShip < 0 || p.targetShip >= int(w.ships.size()) || w.ships[size_t(p.targetShip)].sinking) {
        p.targetShip = w.carrierOf(a.side == Nation::USN ? Nation::IJN : Nation::USN);
        if (p.targetShip < 0) {   // no carrier: the biggest enemy ship within reach
            float bd = 1e9f;
            for (const Ship& s : w.ships) {
                if (s.side == a.side || s.sinking || s.hull == HullType::PT) continue;
                const float d = len(s.pos - a.pos) / (1.0f + float(int(s.hull)));
                if (d < bd) { bd = d; p.targetShip = s.id; }
            }
        }
    }
    return p.targetShip >= 0 ? &w.ships[size_t(p.targetShip)] : nullptr;
}

// What a ground-attack pilot goes for in the target area: strafers take the flak first, then parked aircraft and
// soft vehicles; bombers the parked aircraft, fuel, flak, hangars, bunkers and tanks. Each pilot picks its own.
static bool groundTarget(World& w, AIPilot& p, Aircraft& a, bool strafer, V3& pos, V3& vel) {
    auto valid = [&]() {
        if (p.gKind == 0) return p.gId >= 0 && p.gId < int(w.units.size()) && !w.units[size_t(p.gId)].dead;
        if (p.gKind == 1) return p.gId >= 0 && p.gId < int(w.aircraft.size()) && w.ac(p.gId).parked && !w.doomed(w.ac(p.gId));
        if (p.gKind == 2) return p.gId >= 0 && p.gId < int(w.ships.size()) && !w.ships[size_t(p.gId)].sinking;
        return false;
    };
    if (!valid()) {
        p.gKind = -1; p.gId = -1;
        float best = 1e9f;
        // the flight spreads itself over the target area: a target someone else has taken counts for less
        auto taken = [&](int kind, int id) {
            int n = 0;
            for (const auto& op : w.ai) if (op && op.get() != &p && op->gKind == kind && op->gId == id && w.ac(op->id).side == a.side) ++n;
            return 1.0f + 1.5f * float(n);
        };
        for (const GroundUnit& u : w.units) {
            if (u.dead || u.side == a.side) continue;
            const UnitDef& d = u.def();
            const float dist = len(V3{u.pos.x - p.groundPoint.x, 0, u.pos.z - p.groundPoint.z});
            if (dist > 2500) continue;
            float pri;
            if (strafer) {
                if (d.armorMm > 13 || (d.structure && u.type != UnitType::FuelDump)) continue;   // bullets won't do it
                pri = u.hasAA ? 0.3f : d.vehicle ? 0.6f : u.type == UnitType::FuelDump ? 0.5f : 1.4f;
            } else pri = u.type == UnitType::FuelDump ? 0.4f : u.hasAA ? 0.6f : u.type == UnitType::HangarIJN ? 0.6f : u.type == UnitType::BunkerIJN ? 1.1f :
                         d.armorMm > 0 ? 0.7f : d.structure ? 0.9f : d.infantry ? 2.5f : 1.0f;
            const float score = (dist + 200.0f) * pri * (0.6f + 0.8f * a.rng.uniform()) * taken(0, u.id);
            if (score < best) { best = score; p.gKind = 0; p.gId = u.id; }
        }
        for (const auto& op : w.aircraft) {
            const Aircraft& o = *op;
            if (!o.parked || o.side == a.side || w.doomed(o)) continue;
            const float dist = len(V3{o.pos.x - p.groundPoint.x, 0, o.pos.z - p.groundPoint.z});
            if (dist > 2500) continue;
            const float score = (dist + 200.0f) * (strafer ? 0.45f : 0.5f) * (0.6f + 0.8f * a.rng.uniform()) * taken(1, o.id);
            if (score < best) { best = score; p.gKind = 1; p.gId = o.id; }
        }
        // strafers at sea: the PT boats (plywood and petrol) first, then the destroyers' open AA mounts
        if (strafer) for (const Ship& s : w.ships) {
            if (s.sinking || s.side == a.side || (s.hull != HullType::PT && s.hull != HullType::DD)) continue;
            const float dist = len(V3{s.pos.x - p.groundPoint.x, 0, s.pos.z - p.groundPoint.z});
            if (dist > 12000) continue;
            const float score = (dist * 0.25f + 200.0f) * (s.hull == HullType::PT ? 0.4f : 1.3f) * (0.6f + 0.8f * a.rng.uniform()) * taken(2, s.id);
            if (score < best) { best = score; p.gKind = 2; p.gId = s.id; }
        }
    }
    if (p.gKind == 2) { const Ship& s = w.ships[size_t(p.gId)]; pos = s.pos + V3{0, 2.0f, 0}; vel = s.velocity(); return true; }
    if (p.gKind == 0) { const GroundUnit& u = w.units[size_t(p.gId)]; pos = u.pos + V3{0, u.def().height * 0.4f, 0}; vel = V3{std::cos(u.heading), 0, std::sin(u.heading)} * u.speed; return true; }
    if (p.gKind == 1) { pos = w.ac(p.gId).pos; vel = {}; return true; }
    pos = p.groundPoint; pos.y = std::max(0.0f, w.groundHeight(pos.x, pos.z)); vel = {};
    return false;
}

static void bomberThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    (void)dt;
    V3 tpos, tvel; float ty;
    Quat trot = Quat{};
    if (p.groundAttack) {
        groundTarget(w, p, a, false, tpos, tvel);
        ty = tpos.y;
    } else {
        Ship* cvp = attackShip(w, p, a);
        if (!cvp) { p.state = AIState::Join; return; }
        tpos = cvp->pos; tvel = cvp->velocity(); ty = cvp->deckY; trot = cvp->rot();
    }
    const float hd = horizDist(a.pos, tpos);
    switch (p.state) {
    case AIState::Cruise:
    case AIState::Approach: {
        if (!a.bombAboard) { p.state = AIState::Egress; p.timer = 0; break; }
        const float elev = std::atan2(a.pos.y - ty, hd);
        if (elev > (62 + 6 * a.rng.uniform()) * kDeg && hd < 4500) { p.state = AIState::Dive; p.timer = 0; break; }
        if (p.leader >= 0 && w.ac(p.leader).controllable() && hd > 9000) { formation(w, p, a); break; }
        p.state = AIState::Approach;
        V3 tgt = tpos + tvel * 40.0f; tgt.y = p.cruiseAlt;
        flyTo(a, tgt, 2.0f);
        holdSpeed(a, 150 * kKnot);
        break;
    }
    case AIState::Dive: {
        a.ctl.diveBrakes = true; a.ctl.throttle = 0.25f;
        const float h = a.pos.y - ty;
        const float tImp = h / std::max(-a.vel.y, 40.0f);
        V3 target = tpos + tvel * tImp + trot.rotate({p.aimJitter.x * 900, 0, p.aimJitter.z * 300});
        target.y = ty;
        const V3 bombAt = a.toWorld(center(a.def->parts[P_BOMB].box));
        V3 impact = w.predictImpact(bombAt, a.vel, ty);
        V3 corr = target - impact; corr.y = 0;
        steerTo(a, target + corr * 0.9f - a.pos, 3.0f);
        if (a.pos.y - ty < 600) { a.ctl.release = true; p.state = AIState::PullOut; }
        break;
    }
    case AIState::PullOut: {
        a.ctl.diveBrakes = false; a.ctl.throttle = 1;
        V3 d = a.forward(); d.y = 0.15f;
        steerTo(a, d, 5.0f);
        if (a.vel.y > 0) { p.state = AIState::Egress; p.timer = 0; }
        break;
    }
    case AIState::Egress:
    default: {
        p.timer += dt;
        V3 d = norm(a.pos - tpos); d.y = 0; d = norm(d); d.y = 0.05f;   // low and fast, away from the flak
        steerTo(a, d, 3.0f); a.ctl.throttle = 1;
        if (p.timer > 40 || hd > 9000) p.state = p.recover ? AIState::Join : AIState::Cruise;
        break;
    }
    }
}

// Strafing: from 1,500 m or so, a shallow dive on the target, short bursts inside 700 m, pull out low, extend
// away, climb back and come round again. A few passes, then home.
// The mean line of the guns in world space: the wing guns are harmonised on the pilot's sight line at their
// convergence range and lifted for drop, so they point a little above the fuselage datum.
static V3 gunLine(const Aircraft& a) {
    const AircraftDef& d = *a.def;
    V3 sum{};
    for (const GunDef& g : d.guns) {
        const float conv = g.convergence > 0 ? g.convergence : 300.0f;
        V3 dirB = norm(V3{d.eye.x + conv, d.eye.y, 0} - g.pos);
        const float tf = conv / ammoDef(g.belt[0]).mv;
        dirB.y += 0.5f * kG * tf * tf / conv;
        sum += norm(dirB);
    }
    return d.guns.empty() ? a.forward() : a.rot.rotate(norm(sum));
}

static void strafeThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    V3 tpos, tvel;
    const bool have = groundTarget(w, p, a, true, tpos, tvel);
    const float hd = horizDist(a.pos, tpos);
    const float agl = a.pos.y - std::max(0.0f, w.groundHeight(a.pos.x, a.pos.z));
    // jumped by fighters: fight only when one is actually on us (close, or behind and pointing at us); otherwise the
    // job is the target, and the escort and the speed take care of the rest
    if (p.state != AIState::Dive && p.state != AIState::PullOut) {
        bool threatened = false;
        for (const auto& op : w.aircraft) {
            const Aircraft& o = *op;
            if (o.side == a.side || o.status != Status::Flying || w.doomed(o) || o.parked) continue;
            if (o.def->type != Type::F4U && o.def->type != Type::A6M) continue;
            const V3 rel = a.pos - o.pos; const float r = len(rel);
            if (r < 600 || (r < 1500 && dot(o.forward(), rel / std::max(r, 1.0f)) > 0.8f)) { threatened = true; break; }
        }
        if (threatened) { p.aimValid = false; fighterThink(w, p, a, dt); return; }
        if (p.state != AIState::Extend && p.state != AIState::Approach) p.state = AIState::Approach;
    }
    a.ctl.fire = false; p.aimValid = false;
    switch (p.state) {
    case AIState::Dive: {
        p.timer += dt;
        // time of flight: the round leaves at muzzle velocity plus the aircraft's own speed, and slows a little
        const float mv = a.def->guns.empty() ? 850.0f : ammoDef(a.def->guns[0].belt[0]).mv;
        const float tf = len(tpos - a.pos) / ((mv + len(a.vel)) * 0.93f);
        V3 aim = tpos + tvel * tf + V3{0, 0.5f * kG * tf * tf, 0} - a.pos;
        // fly the nose so that the gun line (not the nose) lies on the aim point
        const V3 gl = gunLine(a);
        const V3 err = norm(aim) - gl;
        if (len(err) < 0.06f) p.aimBias = p.aimBias + err * (dt * 3.0f);
        if (len(p.aimBias) > 0.05f) p.aimBias = norm(p.aimBias) * 0.05f;
        steerTo(a, norm(aim) + (a.forward() - gl) + p.aimBias, 4.0f, 0.7f);
        holdSpeed(a, 260 * kKnot);
        const float off = std::acos(clampf(dot(gl, norm(aim)), -1, 1)) / kDeg;
        const float range = len(tpos - a.pos);
        // a long burst, walked onto the target: open fire once the pipper is within a few metres of it
        const float tol = 1.0f + 1.5f * p.skill;
        a.ctl.fire = have && range < 1100 && off < tol;
        p.aimDir = norm(aim); p.aimValid = a.ctl.fire;
        // the height the pull-out will take: R (1 - cos dive angle), R = v^2 / (g (n - 1)) at about 4 g, plus the trees
        const float sp = len(a.vel), gam = std::asin(clampf(-a.vel.y / std::max(sp, 1.0f), 0, 1));
        const float need = sp * sp / (kG * 3.0f) * (1 - std::cos(gam)) * 1.25f + 60.0f;
        const float steep = std::atan2(a.pos.y - tpos.y, std::max(hd, 1.0f));
        // and the ground ahead (a ridge between us and the target)
        float aheadClear = 1e9f;
        for (float tt = 1; tt <= 4 && sp * tt < range - 150; tt += 1) {
            const V3 q = a.pos + a.vel * tt; const float sy = std::max(0.0f, w.surfaceY(q.x, q.z));
            if (sy > tpos.y + 15) aheadClear = std::min(aheadClear, q.y - sy);   // only ground standing up above the target
        }
        if (agl < need || aheadClear < need * 0.5f || range < 220 || p.timer > 25 || steep > 50 * kDeg) { p.state = AIState::PullOut; p.timer = 0; ++p.passes; }
        break;
    }
    case AIState::PullOut: {
        p.timer += dt;
        V3 d = a.forward(); d.y = 0; d = norm(d); d.y = 0.2f;
        steerTo(a, d, 5.5f); a.ctl.throttle = 1;
        if (p.timer > 3) { p.state = AIState::Extend; p.timer = 0; }
        break;
    }
    case AIState::Extend: {
        p.timer += dt;
        // out low and fast, jinking, then a climbing turn back
        V3 d = norm(V3{a.pos.x - tpos.x, 0, a.pos.z - tpos.z});
        d = norm(d + V3{-d.z, 0, d.x} * std::sin(p.timer * 0.7f) * 0.25f);
        d.y = agl < 250 ? 0.12f : 0.25f;
        // over the island: climb over whatever stands ahead (a ridge, the jungle)
        for (float tt = 2; tt <= 10; tt += 2) {
            const V3 q = a.pos + norm(V3{d.x, 0, d.z}) * (len(a.vel) * tt);
            if (w.surfaceY(q.x, q.z) + 120.0f > a.pos.y) { d.y = std::max(d.y, 0.45f); break; }
        }
        steerTo(a, d, 4.0f); a.ctl.throttle = 1;
        if (hd > 3200 || p.timer > 35) { p.state = AIState::Approach; p.timer = 0; }
        break;
    }
    case AIState::Approach:
    default: {
        if (p.passes >= 4 || (!have && p.passes > 0)) { p.state = p.recover ? AIState::Join : AIState::Cruise; p.role = Role::Escort; break; }
        if (p.leader >= 0 && w.ac(p.leader).controllable() && hd > 7000) { formation(w, p, a); break; }
        const float wantAgl = 1000;
        V3 tgt = tpos; tgt.y = tpos.y + wantAgl;
        flyTo(a, tgt, 3.0f); holdSpeed(a, 200 * kKnot);
        const float elev = std::atan2(a.pos.y - tpos.y, hd);
        if (hd < 2600 && elev > 18 * kDeg) { p.state = AIState::Dive; p.timer = 0; p.aimBias = {}; }
        break;
    }
    }
}

// Level bombing (the Kate with an 800 kg bomb from 3,000 m): straight and level over the target, the bombsight's
// release when the predicted impact reaches it.
static void levelThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    V3 tpos, tvel;
    if (p.groundAttack) groundTarget(w, p, a, false, tpos, tvel);
    else { Ship* s = attackShip(w, p, a); if (!s) { p.state = AIState::Join; return; } tpos = s->pos; tvel = s->velocity(); tpos.y = s->deckY; }
    const float hd = horizDist(a.pos, tpos);
    switch (p.state) {
    case AIState::Egress: {
        p.timer += dt;
        V3 d = norm(V3{a.pos.x - tpos.x, 0, a.pos.z - tpos.z}); d.y = 0.03f;
        steerTo(a, d, 2.5f); a.ctl.throttle = 1;
        if (p.timer > 40) p.state = p.recover ? AIState::Join : AIState::Cruise;
        break;
    }
    default: {
        if (!a.bombAboard) { p.state = AIState::Egress; p.timer = 0; break; }
        if (p.leader >= 0 && w.ac(p.leader).controllable()) {
            formation(w, p, a);
            if (!w.ac(p.leader).bombAboard) a.ctl.release = true;   // drop on the leader, as the IJN bombed
            break;
        }
        const V3 bombAt = a.toWorld(center(a.def->parts[P_BOMB].box));
        const V3 impact = w.predictImpact(bombAt, a.vel, tpos.y);
        const V3 thrw{impact.x - a.pos.x, 0, impact.z - a.pos.z};
        const float tFall = std::sqrt(std::max(0.0f, 2.0f * (a.pos.y - tpos.y) / kG));
        V3 aim = tpos + tvel * tFall - thrw; aim.y = p.cruiseAlt;
        flyTo(a, aim, 1.5f); holdSpeed(a, 140 * kKnot);
        const V3 hv = norm(V3{a.vel.x, 0, a.vel.z});
        const V3 miss{tpos.x + tvel.x * tFall - impact.x, 0, tpos.z + tvel.z * tFall - impact.z};
        if (dot(miss, hv) < 0 && std::fabs(dot(miss, V3{-hv.z, 0, hv.x})) < 120 && hd < 6000) { a.ctl.release = true; p.state = AIState::Egress; p.timer = 0; }
        break;
    }
    }
}

// Torpedo attack: close the target at altitude, let down to about 60 m, fly a collision course so the torpedo
// (42 kt along the aircraft's track) meets the ship, release inside the drop limits at ~900 m, then break away low.
static void torpedoThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    Ship* cvp = attackShip(w, p, a);
    if (!cvp) { p.state = AIState::Join; return; }
    Ship& cv = *cvp;
    const float hd = horizDist(a.pos, cv.pos);
    switch (p.state) {
    case AIState::Cruise:
    case AIState::Approach: {
        if (hd < 14000) { p.state = AIState::TorpedoRun; p.timer = 0; break; }
        if (p.leader >= 0 && w.ac(p.leader).controllable() && hd > 15000) { formation(w, p, a); break; }
        p.state = AIState::Approach;
        // start the let-down well out, so the run-in is flown at wave-top height and not dived into the flak
        V3 tgt = cv.pos + cv.velocity() * 60.0f; tgt.y = std::min(p.cruiseAlt, 300.0f + (hd - 14000) * 0.25f);
        flyTo(a, tgt, 2.0f);
        holdSpeed(a, 140 * kKnot);
        break;
    }
    case AIState::TorpedoRun: {
        p.timer += dt;
        if (!a.bombAboard) { p.state = AIState::Egress; p.timer = 0; break; }
        const float vt = 42 * kKnot, dropRange = 900.0f + 150.0f * p.aimJitter.x / 0.012f * (1 - p.skill);
        // collision point: where the ship will be when the torpedo arrives
        V3 c = cv.pos;
        for (int it = 0; it < 4; ++it) {
            const float dc = horizDist(a.pos, c);
            const float tFly = std::max(0.0f, dc - dropRange) / std::max(a.tas, 50.0f);
            c = cv.pos + cv.velocity() * (tFly + std::min(dc, dropRange) / vt);
        }
        const float dc = horizDist(a.pos, c);
        // let down early, slow to the drop speed
        const float wantAlt = clampf(50.0f + (dc - 5000) * 0.12f, 50.0f, p.cruiseAlt);
        V3 tgt = c; tgt.y = wantAlt;
        V3 dir = tgt - a.pos;
        // flight path: the let-down profile's own slope plus a correction back onto it
        const float profileSlope = dc > 5000 && wantAlt < p.cruiseAlt ? 0.12f : 0.0f;
        dir.y = len(V3{dir.x, 0, dir.z}) * (-profileSlope + (wantAlt - a.pos.y) * 0.06f / std::max(a.tas, 40.0f));
        if (dc > 2500) dir.y = clampf(dir.y, -0.3f * len(dir), 0.1f * len(dir));
        else dir.y = clampf(dir.y, -0.08f * len(dir), 0.05f * len(dir));
        steerTo(a, dir, 3.0f, 0.6f);
        holdSpeed(a, dc > 4000 ? 190 * kKnot : 150 * kKnot);
        a.ctl.diveBrakes = false;
        const V3 hv = norm(V3{a.vel.x, 0, a.vel.z}), toC = norm(V3{c.x - a.pos.x, 0, c.z - a.pos.z});
        const bool aligned = dot(hv, toC) > std::cos(6 * kDeg);
        if (dc < dropRange && a.pos.y < 130 && a.ias < 185 * kKnot && aligned) { a.ctl.release = true; p.state = AIState::Egress; p.timer = 0; }
        else if (dc < 450) { p.state = AIState::Egress; p.timer = 0; }   // too close, no solution: go round again later
        break;
    }
    case AIState::Egress:
    default: {
        p.timer += dt;
        // break away across the bow at wave-top height, then climb out
        V3 d = norm(V3{a.pos.x - cv.pos.x, 0, a.pos.z - cv.pos.z});
        d = norm(d + cv.forward() * -0.3f);
        V3 aim = d;
        aim.y = p.timer < 25 ? clampf((40.0f - a.pos.y) * 0.004f, -0.05f, 0.05f) : 0.08f;   // stay down on the water, then climb out
        steerTo(a, aim, 3.5f); a.ctl.throttle = 1;
        if (p.timer > 60 || hd > 10000) p.state = a.bombAboard ? AIState::Approach : (p.recover ? AIState::Join : AIState::Cruise);
        break;
    }
    }
}

// ---------------- carrier recovery ----------------
// A straight-in recovery flown against the moving deck: join a corner 5 km astern at 300 m, turn onto a long
// final, gear / hook / flaps down, ride the LSO's flat 3-degree path at the approach speed, take the cut over the
// ramp, flare to the three-point attitude and let the hook find a wire. A bolter or a bad pass goes round.
static float threePointPitch(const AircraftDef& d) {
    return std::atan2(d.tailGear.y - d.mainGear[0].y, d.mainGear[0].x - d.tailGear.x);
}

bool flyRecovery(World& w, AIPilot& p, Aircraft& a, float dt) {
    const int sid = w.homeCarrier(a);
    if (sid < 0) return false;
    Ship& s = w.ships[size_t(sid)];
    if (a.status == Status::Trapped || (a.status == Status::OnDeck && p.state == AIState::Landed)) {
        a.ctl.throttle = 0; a.ctl.brakes = true; a.ctl.pitch = 0.3f; p.state = AIState::Landed; return false;
    }
    if (!a.controllable()) return false;
    const V3 l = s.toLocal(a.pos);
    const V3 hook = s.toLocal(a.toWorld(a.def->hookPoint));
    const Euler e = toEuler(a.rot);
    const float relHdg = wrapPi(e.heading - s.heading);
    const float vApp = a.approachSpeed();
    a.ctl.fire = false; a.ctl.diveBrakes = false; a.ctl.wep = false;
    const bool hookStillBehindWires = !s.wires.empty() && hook.x < s.wires.back() + 2.0f && a.ctl.hookDown;
    if (a.status == Status::OnDeck && hookStillBehindWires && p.state == AIState::Final) {
        // wheels down short of the last wire: stay off the power and keep the tail down, the hook may yet catch
        a.ctl.throttle = 0; a.ctl.brakes = false;
        a.ctl.pitch = clampf(2.5f * (threePointPitch(*a.def) + s.pitch - e.pitch) - 0.35f * a.omega.z, -1, 1);
        a.ctl.roll = clampf(-2.0f * e.bank - 0.5f * a.omega.x, -1, 1);
        a.ctl.yaw = clampf(-4.0f * relHdg - 0.03f * l.z, -1, 1);
        return true;
    }
    if (a.status == Status::OnDeck) {   // rolled out without a wire: bolter, full power off the bow
        a.ctl.brakes = false; a.ctl.throttle = 1; a.ctl.hookDown = false; a.ctl.flaps = 0.5f;
        a.ctl.roll = clampf(-2 * e.bank - 0.5f * a.omega.x, -1, 1);
        a.ctl.yaw = clampf(-6.0f * relHdg + 1.5f * a.omega.y - 0.05f * l.z, -1, 1);
        a.ctl.pitch = a.ias > vApp * 0.95f ? clampf(2.0f * (8 * kDeg - e.pitch) - 0.2f * a.omega.z, -1, 1) : 0.0f;
        p.state = AIState::Bolter; p.timer = 0;
        return true;
    }
    switch (p.state) {
    case AIState::Bolter: {
        p.timer += dt;
        a.ctl.throttle = 1; a.ctl.hookDown = false; a.ctl.cowlOpen = true;
        if (a.altitude > 30) a.ctl.gearDown = false;
        if (a.ias > vApp * 1.25f) a.ctl.flaps = 0;
        steerTo(a, norm(s.forward() + V3{0, 0.12f, 0} + s.rot().rotate({0, 0, -0.25f})), 2.5f);
        if (p.timer > 25 && a.altitude > 150) p.state = AIState::Join;
        return true;
    }
    case AIState::Final: break;
    default: {   // Join
        p.state = AIState::Join;
        a.ctl.gearDown = a.altitude < 80 && a.ctl.gearDown;
        a.ctl.hookDown = true; a.ctl.cowlOpen = false;
        const V3 corner = s.toWorld({-2900, 0, p.joinSide * 1300}), entry = s.toWorld({-1900, 0, 0});
        const bool behind = l.x < -1500 && l.x > -3400 && std::fabs(l.z) < 1600;
        V3 tgt = behind ? entry : corner;
        tgt.y = behind ? 110.0f : 250.0f;
        flyTo(a, tgt, 2.5f);
        holdSpeed(a, behind ? vApp * 1.6f : 165 * kKnot);
        a.ctl.flaps = a.ias < a.def->flapLimit * 0.95f && behind ? 0.5f : 0.0f;
        if (behind && len(V3{tgt.x - a.pos.x, 0, tgt.z - a.pos.z}) < 500 && std::fabs(relHdg) < 30 * kDeg) { p.state = AIState::Final; p.timer = 0; }
        return true;
    }
    }
    // ---- final ----
    p.timer += dt;
    const float dist = s.deckAft - hook.x;   // hook behind the ramp
    if (a.ias < a.def->gearLimit) a.ctl.gearDown = true;
    a.ctl.hookDown = true;
    a.ctl.flaps = a.ias < a.def->flapLimit ? 1.0f : 0.5f;
    a.ctl.brakes = false;
    const float slope = std::tan(3.0f * kDeg);
    const bool cut = (dist < 12 && dist > -60) || (a.id == w.player && w.lso.cutGiven && !w.lso.lights);
    if (cut) {
        // chop the throttle and flare to the three-point attitude: the hook drops into the wires
        a.ctl.throttle = 0;
        // no flare: a carrier landing is flown into the deck, a flare floats her over every wire. Hold a nose-high
        // attitude short of three-point and let her sink onto the hook.
        const float tp = threePointPitch(*a.def);
        const float want = std::min(tp * 0.6f, 8.0f * kDeg) + s.pitch;
        a.ctl.pitch = clampf(2.5f * (want - e.pitch) - 0.35f * a.omega.z, -1, 1);
        a.ctl.roll = clampf(-2.0f * e.bank - 0.5f * a.omega.x - 0.02f * l.z, -1, 1);
        a.ctl.yaw = clampf(-3.0f * relHdg + 3.0f * a.slip, -1, 1);
        if (dist < -20 && a.trappedWire < 0 && hook.x > s.wires.back() + 6) { p.state = AIState::Bolter; p.timer = 0; }
        return true;
    }
    // go round from a pass that cannot be saved
    // aim the hook at the middle of the wire pack, so the float after the cut still finds a wire
    const float aim = s.wires.empty() ? s.deckAft + 30 : s.wires[s.wires.size() / 2];
    const float hWant = std::max(0.6f, std::max(aim - hook.x, 0.0f) * slope);
    const float hErr = (hook.y - s.deckY) - hWant;
    if ((dist < 200 && (std::fabs(l.z) > 14 || std::fabs(hErr) > 9)) || (a.id == w.player && w.lso.waveOffGiven)) { p.state = AIState::Bolter; p.timer = 0; return true; }
    // vertical: the glide path is fixed to the moving deck, so the sink rate it needs is set by the closure rate
    const V3 rv = a.vel - s.velocity();
    const V3 sf = s.forward(), sr{-sf.z, 0, sf.x};
    const float closure = std::max(dot(rv, sf), 5.0f);
    const float vsCmd = clampf(-slope * closure - 0.14f * hErr, -5.0f, 3.0f);
    float gCmd = 1.0f + clampf(0.08f * (vsCmd - a.vs), -0.6f, 0.6f);
    // lateral: fly the lineup with a bank angle set by the sideways drift relative to the deck
    const float vzCmd = clampf(-0.12f * l.z, -6.0f, 6.0f);
    a.apLatI = clampf(a.apLatI + 0.004f * (vzCmd - dot(rv, sr)) * dt, -0.08f, 0.08f);   // trims out torque and crosswind
    const float bankCmd = clampf(0.06f * (vzCmd - dot(rv, sr)) + a.apLatI, -0.35f, 0.35f);
    const float bankNow = e.bank;
    gCmd /= std::max(std::cos(bankNow), 0.7f);
    a.ctl.roll = clampf(2.6f * (bankCmd - bankNow) - 0.55f * a.omega.x, -1, 1);
    a.ctl.yaw = clampf(3.0f * a.slip, -0.6f, 0.6f);
    gLoop(a, gCmd);
    // speed on the throttle (the back side of the power curve wants a quick hand)
    const float err = vApp - a.ias;
    a.apThrottleI = clampf(a.apThrottleI + err * 0.03f * dt, -0.4f, 0.6f);
    a.ctl.throttle = clampf(0.38f + 0.08f * err + a.apThrottleI, 0.0f, 1.0f);
    return true;
}

void aiThink(World& w, AIPilot& p, float dt) {
    Aircraft& a = w.ac(p.id);
    if (a.controllable() && a.status == Status::OnDeck && p.launch && a.timeAlive > p.launchAt && p.state != AIState::Landed && p.state != AIState::Bolter && p.state != AIState::Final) {
        // deck launch: brakes off, full power, half flaps, keep straight down the deck, lift off near 1.25 x approach speed
        // the deck (or the runway) frame: centreline direction, lateral offset and drift, heading and pitch
        V3 sf, sp, sv; float shd, spitch;
        int isl = -1, rwi = -1;
        if (a.carrierId < 0 && w.isRunway(a.pos.x, a.pos.z, &isl, &rwi)) {
            const Runway& rw = w.islands[size_t(isl)].runways[size_t(rwi)];
            sf = norm(V3{rw.b.x - rw.a.x, 0, rw.b.z - rw.a.z}); sp = rw.a; sv = {}; shd = std::atan2(sf.z, sf.x); spitch = 0;
        } else {
            const int sid = a.carrierId >= 0 ? a.carrierId : w.homeCarrier(a);
            const Ship& cv = w.ships[size_t(sid >= 0 ? sid : 0)];
            sf = cv.forward(); sp = cv.pos; sv = cv.velocity(); shd = cv.heading; spitch = cv.pitch;
        }
        const Euler e = toEuler(a.rot);
        a.ctl.brakes = false; a.ctl.throttle = 1; a.ctl.wep = a.def->type == Type::SBD || a.def->type == Type::B5N;
        a.ctl.flaps = 0.5f; a.ctl.gearDown = true; a.ctl.hookDown = false; a.ctl.fire = false; a.ctl.cowlOpen = true;
        a.ctl.roll = clampf(-2 * e.bank - 0.5f * a.omega.x, -1, 1);
        // hold the centreline: a heading toward it set by the offset and the sideways drift, then rudder on the heading
        const V3 sr{-sf.z, 0, sf.x};
        const float lz = dot(a.pos - sp, sr), vz = dot(a.vel - sv, sr);
        const float hdgCmd = clampf(-0.02f * lz - 0.06f * vz, -6 * kDeg, 6 * kDeg);
        a.ctl.yaw = clampf(-10.0f * (wrapPi(e.heading - shd) - hdgCmd) + 1.5f * a.omega.y, -1, 1);
        // tail up in the run, then rotate to a little short of three-point to fly her off
        const float tp = std::atan2(a.def->tailGear.y - a.def->mainGear[0].y, a.def->mainGear[0].x - a.def->tailGear.x);
        a.ctl.pitch = a.ias > a.approachSpeed() * 0.85f ? clampf(25.0f * (tp - 1.5f * kDeg + spitch - e.pitch) - 0.8f * a.omega.z, -1, 1) : 0.0f;
        p.timer = 0;
        return;
    }
    if (!a.controllable() || (a.status != Status::Flying && !(a.status == Status::OnDeck && (p.state == AIState::Bolter || p.state == AIState::Final)))) {
        if (a.status == Status::OnDeck || a.status == Status::Trapped) { a.ctl.brakes = true; a.ctl.throttle = 0.0f; }
        return;
    }
    // just off the deck: climb straight ahead, clean up gear and flaps
    if (a.ctl.gearDown && a.ctl.flaps > 0 && p.timer < 14.0f && a.altitude < 400 && (p.state == AIState::Cruise || p.state == AIState::Approach)) {
        p.timer += dt;
        const Euler e = toEuler(a.rot);
        if (a.vs > 2 && a.altitude > 25) a.ctl.gearDown = false;
        if (a.ias > a.approachSpeed() * 1.45f) a.ctl.flaps = 0;
        a.ctl.throttle = 1; a.ctl.cowlOpen = true;
        steerTo(a, norm(V3{std::cos(e.heading), 0.10f, std::sin(e.heading)}), 2.5f);
        if (p.timer >= 14.0f || a.altitude >= 400) { a.ctl.gearDown = false; a.ctl.flaps = 0; a.ctl.wep = false; }
        else return;
    }
    a.ctl.release = false;
    // bad damage: get out (US crews had parachutes and were picked up; IJN aircrew seldom jumped) or nurse it away
    const bool wingGone = a.parts[P_WING_OUT_L].detached || a.parts[P_WING_OUT_R].detached || a.parts[P_WING_IN_L].detached || a.parts[P_WING_IN_R].detached || a.parts[P_FUS_AFT].detached;
    const bool burning = a.burnIntensity() > 0.35f;
    if ((wingGone || burning || a.pilot.health < 0.25f) && a.side == Nation::USN && a.pos.y > 150) {
        if (p.bailTimer < 0) p.bailTimer = 1.5f + a.rng.uniform() * 3.0f;
        p.bailTimer -= dt;
        if (p.bailTimer <= 0) { a.bailOut(); return; }
    }
    if (wingGone) { a.ctl.fire = false; return; }   // nothing to fly with
    if (!a.eng.running) {   // glide toward the nearest friendly ship and ditch near it
        V3 best = p.home; float bd = 1e9f;
        for (Ship& s : w.ships) if (s.side == a.side) { const float d = horizDist(s.pos, a.pos); if (d < bd) { bd = d; best = s.pos + s.forward() * 800.0f; } }
        best.y = std::max(a.pos.y - 300, 0.0f);
        a.ctl.fire = false; a.ctl.gearDown = false; a.ctl.throttle = 0;
        V3 d = norm(best - a.pos); d.y = std::min(d.y, -0.08f); if (a.pos.y < 40) d.y = 0.02f;
        steerTo(a, d, 2.0f);
        return;
    }
    const bool recovering = p.state == AIState::Join || p.state == AIState::Final || p.state == AIState::Bolter || p.state == AIState::Landed;
    const bool lowWork = (p.role == Role::DiveBomber && p.state == AIState::Dive) || (p.role == Role::Strafer && (p.state == AIState::Dive || p.state == AIState::PullOut)) || (p.role == Role::TorpedoBomber && (p.state == AIState::TorpedoRun || p.state == AIState::Egress)) ||
                         (recovering && (p.state == AIState::Final || p.state == AIState::Bolter));
    if (!lowWork && avoidSea(w, a)) return;
    // a recovering fighter still fights if jumped
    if (recovering && p.state == AIState::Join && (p.role == Role::Fighter || p.role == Role::Escort || p.role == Role::Patrol) && enemiesAirborne(w, a.side, a.pos, 4000)) p.state = AIState::Cruise;
    if (recovering) { flyRecovery(w, p, a, dt); return; }
    switch (p.role) {
    case Role::Fighter: case Role::Escort: case Role::Patrol: fighterThink(w, p, a, dt); break;
    case Role::DiveBomber: bomberThink(w, p, a, dt); break;
    case Role::TorpedoBomber: torpedoThink(w, p, a, dt); break;
    case Role::Strafer: strafeThink(w, p, a, dt); break;
    case Role::LevelBomber: levelThink(w, p, a, dt); break;
    case Role::Ferry: p.state = AIState::Join; break;
    case Role::Drone: {
        const float weave = std::sin(w.time * 0.15f + float(a.id)) * 0.25f;
        V3 d{std::cos(p.home.x + weave), (p.cruiseAlt - a.pos.y) * 0.002f, std::sin(p.home.x + weave)};
        steerTo(a, d, 2.0f); holdSpeed(a, p.cruiseIas); a.ctl.fire = false;
        break;
    }
    }
}

} // namespace pac
