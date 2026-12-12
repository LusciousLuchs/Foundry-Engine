#include "AI.hpp"

namespace pac {

static constexpr float kAiDt = 1.0f / 240.0f;
static constexpr float kGSlew = 6.0f;   // g per second the AI pilot moves its load-factor demand

// Bank-to-turn steering: roll the lift vector toward the acceleration the turn needs (plus 1 g against gravity),
// then fly a load-factor loop on the elevator. Works for gentle cruise and full-deflection dogfighting alike.
void steerTo(Aircraft& a, V3 dir, float maxG, float precision) {
    dir = norm(dir);
    // do not ask for a climb the airspeed cannot pay for: the allowed flight-path angle grows with speed above the stall
    {
        const float h = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        const float gMax = clampf((a.ias / a.approachSpeed() - 1.15f) * 80.0f, 2.0f, 70.0f) * kDeg;
        if (h > 1e-3f && std::atan2(dir.y, h) > gMax) dir = V3{dir.x / h * std::cos(gMax), std::sin(gMax), dir.z / h * std::cos(gMax)};
    }
    const V3 f = a.forward(), u = a.up(), r = a.right();
    const float cosOff = clampf(dot(dir, f), -1, 1);
    const float off = std::acos(cosOff);
    V3 perp = dir - f * cosOff;
    if (len(perp) < 1e-4f) perp = u;
    const float V = std::max(a.tas, 30.0f);
    const float turnAcc = std::min(maxG * kG, 2.2f * off * V);
    V3 req = norm(perp) * turnAcc + V3{0, kG, 0};
    req -= f * dot(req, f);
    float rollErr = std::atan2(dot(req, r), dot(req, u));
    // near the target: do not roll hard for tiny corrections
    if (off < 4 * kDeg && std::fabs(rollErr) > 60 * kDeg) rollErr = 0;
    float gCmd = clampf(dot(req, u) / kG, -1.5f, maxG);
    if (std::fabs(rollErr) > 70 * kDeg) gCmd = std::min(gCmd, 1.5f);      // roll first, then pull
    if (a.stallWarning > 0.4f) gCmd = std::min(gCmd, a.gLoad - 0.4f);       // ease off at the buffet
    a.ctl.roll = clampf(2.6f * rollErr - 0.55f * a.omega.x, -1, 1);
    // a pilot does not slam the stick: the demand moves at a few g per second, and the loop is damped on pitch rate
    a.apGCmd += clampf(gCmd - a.apGCmd, -kGSlew * kAiDt, kGSlew * kAiDt);
    const float gErr = a.apGCmd - a.gLoad;
    a.apPitchI = clampf(a.apPitchI + 0.9f * gErr * kAiDt, -1, 1);
    a.ctl.pitch = clampf(a.apPitchI + 0.22f * gErr - 0.25f * a.omega.z, -1, 1);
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

// Ground (sea) and ship avoidance overrides everything.
static bool avoidSea(World& w, Aircraft& a) {
    (void)w;
    const float tti = a.vel.y < -1 ? (a.pos.y - 20) / -a.vel.y : 1e9f;
    if (a.pos.y < 60 || tti < 3.0f) {
        V3 d = a.forward(); d.y = std::max(d.y, 0.35f);
        steerTo(a, d, 5.0f);
        a.ctl.throttle = 1;
        return true;
    }
    return false;
}

static int pickTarget(World& w, AIPilot& p, Aircraft& a) {
    int best = -1; float bestScore = 1e9f;
    for (auto& op : w.aircraft) {
        Aircraft& o = *op;
        if (o.side == a.side || !o.alive() || o.status != Status::Flying || w.doomed(o)) continue;
        const float d = len(o.pos - a.pos);
        float score = d;
        if (a.side == Nation::USN) {
            if (o.def->type == Type::D3A) score *= 0.45f;           // the bombers are the job
            if (threatening(a, o, 1500)) score *= 0.2f;              // unless someone is on my tail
            if (d > 25000) continue;
        } else {
            if (p.role == Role::Escort && d > 7000) continue;
            if (threatening(a, o, 1500)) score *= 0.3f;
        }
        if (score < bestScore) { bestScore = score; best = o.id; }
    }
    return best;
}

static void fighterThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    p.retarget -= dt;
    if (p.retarget <= 0 || p.target < 0 || !w.ac(p.target).alive() || w.doomed(w.ac(p.target))) {
        p.target = pickTarget(w, p, a); p.retarget = 3.0f + a.rng.uniform() * 2;
        p.aimJitter = V3{a.rng.normal(), a.rng.normal(), a.rng.normal()} * (1.0f - p.skill) * 0.012f;
    }
    a.ctl.fire = false;
    if (p.target < 0) {
        // no business: escorts stay with the bombers, fighters patrol
        if (p.leader >= 0 && w.ac(p.leader).alive()) { formation(w, p, a); return; }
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
    if (p.state == AIState::Defend) {
        a.ctl.throttle = 1; a.ctl.wep = true;
        // Hellcats dive away from Zeros when fast enough; everyone else breaks into the attacker
        if (a.side == Nation::USN && t.def->type == Type::A6M && a.ias > 200 * kKnot) {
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
    // energy tactics: a slow Hellcat does not turn with a Zero
    const bool drone = w.ai[size_t(t.id)] && w.ai[size_t(t.id)]->role == Role::Drone;
    if (!drone && a.side == Nation::USN && t.def->type == Type::A6M && a.ias < 165 * kKnot && dist < 700 && dot(a.forward(), dir) < 0.9f) {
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

static void bomberThink(World& w, AIPilot& p, Aircraft& a, float dt) {
    (void)dt;
    Ship& cv = w.carrierShip();
    const float hd = horizDist(a.pos, cv.pos);
    switch (p.state) {
    case AIState::Cruise:
    case AIState::Approach: {
        const float elev = std::atan2(a.pos.y - cv.deckY, hd);
        if (elev > (58 + 6 * a.rng.uniform()) * kDeg && hd < 4500) { p.state = AIState::Dive; p.timer = 0; break; }
        if (p.leader >= 0 && w.ac(p.leader).controllable() && hd > 9000) { formation(w, p, a); break; }
        p.state = AIState::Approach;
        V3 tgt = cv.pos + cv.velocity() * 40.0f; tgt.y = p.cruiseAlt;
        flyTo(a, tgt, 2.0f);
        holdSpeed(a, 150 * kKnot);
        break;
    }
    case AIState::Dive: {
        a.ctl.diveBrakes = true; a.ctl.throttle = 0.25f;
        const float h = a.pos.y - cv.deckY;
        const float tImp = h / std::max(-a.vel.y, 40.0f);
        V3 target = cv.pos + cv.velocity() * tImp + cv.rot().rotate({p.aimJitter.x * 900, 0, p.aimJitter.z * 300});
        target.y = cv.deckY;
        const V3 bombAt = a.toWorld(center(a.def->parts[P_BOMB].box));
        V3 impact = w.predictImpact(bombAt, a.vel, cv.deckY);
        V3 corr = target - impact; corr.y = 0;
        steerTo(a, target + corr * 0.9f - a.pos, 3.0f);
        if (a.pos.y < 520 + 120 * p.skill * 0) { a.ctl.release = true; p.state = AIState::PullOut; }
        break;
    }
    case AIState::PullOut: {
        a.ctl.diveBrakes = false; a.ctl.throttle = 1;
        V3 d = a.forward(); d.y = 0.15f;
        steerTo(a, d, 5.0f);
        if (a.vel.y > 0) { p.state = AIState::Egress; }
        break;
    }
    case AIState::Egress:
    default: {
        V3 home = p.home; home.y = 150;
        flyTo(a, home, 3.0f); a.ctl.throttle = 1;
        // the rear gunner covers; evade if someone sits on the tail
        break;
    }
    }
}

void aiThink(World& w, AIPilot& p, float dt) {
    Aircraft& a = w.ac(p.id);
    if (a.controllable() && a.status == Status::OnDeck && p.role == Role::Fighter && a.timeAlive > 3.0f) {
        // deck launch: brakes off, full power, half flaps, keep straight down the deck, lift off at ~75 kt
        const Ship& cv = w.ships[size_t(a.carrierId >= 0 ? a.carrierId : w.carrier)];
        const Euler e = toEuler(a.rot);
        a.ctl.brakes = false; a.ctl.throttle = 1; a.ctl.flaps = 0.5f; a.ctl.gearDown = true; a.ctl.hookDown = false; a.ctl.fire = false;
        a.ctl.roll = clampf(-2 * e.bank - 0.5f * a.omega.x, -1, 1);
        a.ctl.yaw = clampf(-10.0f * wrapPi(e.heading - cv.heading) + 1.5f * a.omega.y - 0.05f * cv.toLocal(a.pos).z, -1, 1);
        a.ctl.pitch = a.ias > 72 * kKnot ? clampf(2.0f * (10 * kDeg - e.pitch) - 0.2f * a.omega.z, -1, 1) : 0.0f;
        p.timer = 0;
        return;
    }
    if (!a.controllable() || a.status != Status::Flying) {
        if (a.status == Status::OnDeck) { a.ctl.brakes = true; a.ctl.throttle = 0.1f; }
        return;
    }
    // just off the deck: climb straight ahead, clean up gear and flaps
    if (p.role == Role::Fighter && a.ctl.gearDown && a.ctl.flaps > 0 && p.timer < 12.0f && a.altitude < 400 && p.state == AIState::Cruise) {
        p.timer += dt;
        const Euler e = toEuler(a.rot);
        if (a.vs > 2 && a.altitude > 25) a.ctl.gearDown = false;
        if (a.ias > 110 * kKnot) a.ctl.flaps = 0;
        a.ctl.throttle = 1;
        steerTo(a, norm(V3{std::cos(e.heading), 0.12f, std::sin(e.heading)}), 2.5f);
        if (p.timer >= 12.0f || a.altitude >= 400) { a.ctl.gearDown = false; a.ctl.flaps = 0; }
        else return;
    }
    a.ctl.release = false;
    // bad damage: get out (USN parachutes) or nurse it away
    const bool wingGone = a.parts[P_WING_OUT_L].detached || a.parts[P_WING_OUT_R].detached || a.parts[P_WING_IN_L].detached || a.parts[P_WING_IN_R].detached || a.parts[P_FUS_AFT].detached;
    const bool burning = a.burnIntensity() > 0.35f;
    if ((wingGone || burning || (a.pilot.health < 0.25f && a.side == Nation::USN)) && a.side == Nation::USN && a.pos.y > 150) {
        if (p.bailTimer < 0) p.bailTimer = 1.5f + a.rng.uniform() * 3.0f;
        p.bailTimer -= dt;
        if (p.bailTimer <= 0) { a.bailOut(); return; }
    }
    if (wingGone) { a.ctl.fire = false; return; }   // nothing to fly with
    if (!a.eng.running) {   // glide toward the nearest friendly ship and ditch near it
        V3 best = p.home; float bd = 1e9f;
        if (a.side == Nation::USN) for (Ship& s : w.ships) { const float d = horizDist(s.pos, a.pos); if (d < bd) { bd = d; best = s.pos + s.forward() * 800.0f; } }
        best.y = std::max(a.pos.y - 300, 0.0f);
        a.ctl.fire = false; a.ctl.gearDown = false; a.ctl.throttle = 0;
        V3 d = norm(best - a.pos); d.y = std::min(d.y, -0.08f); if (a.pos.y < 40) d.y = 0.02f;
        steerTo(a, d, 2.0f);
        return;
    }
    const bool bombingRun = p.role == Role::DiveBomber && p.state == AIState::Dive;   // the dive owns its own pull-out
    if (!bombingRun && avoidSea(w, a)) return;
    switch (p.role) {
    case Role::Fighter: case Role::Escort: case Role::Patrol: fighterThink(w, p, a, dt); break;
    case Role::DiveBomber: bomberThink(w, p, a, dt); break;
    case Role::Drone: {
        const float weave = std::sin(w.time * 0.15f + float(a.id)) * 0.25f;
        V3 d{std::cos(p.home.x + weave), (p.cruiseAlt - a.pos.y) * 0.002f, std::sin(p.home.x + weave)};
        steerTo(a, d, 2.0f); holdSpeed(a, p.cruiseIas); a.ctl.fire = false;
        break;
    }
    }
}

} // namespace pac
