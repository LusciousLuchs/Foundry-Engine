#include <cstdlib>
#include "World.hpp"
#include "AI.hpp"
#include <cstdio>

namespace pac {

const char* lsoName(Lso s) {
    switch (s) {
    case Lso::Roger: return "ROGER"; case Lso::High: return "HIGH"; case Lso::Low: return "LOW";
    case Lso::Fast: return "FAST"; case Lso::Slow: return "SLOW"; case Lso::ComeLeft: return "COME LEFT";
    case Lso::ComeRight: return "COME RIGHT"; case Lso::Cut: return "CUT"; case Lso::WaveOff: return "WAVE OFF";
    case Lso::TooHigh: return "TOO HIGH"; case Lso::TooLow: return "TOO LOW"; default: return "";
    }
}

V3 Ship::velAt(V3) const {
    const float heaveRate = 0.25f * (2 * kPi / 7.0f) * std::cos(2 * kPi * phase / 7.0f);
    return velocity() + V3{0, heaveRate, 0};
}
bool Ship::deckUsable() const {
    for (const DeckHole& h : holes) if (h.repair < 1 && h.x < barrierX + 5) return false;
    return true;
}

World::World() { wind = {0, 0, 0}; }
World::~World() = default;
World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;

int World::spawn(Type t, Nation side, const std::string& callsign) {
    auto a = std::make_unique<Aircraft>();
    const int id = int(aircraft.size());
    a->init(aircraftDef(t), id, side, rng.next());
    a->callsign = callsign;
    aircraft.push_back(std::move(a));
    ai.push_back(nullptr);
    lastHookLocal.push_back({});
    killCounted.push_back(false);
    return id;
}

void World::say(const std::string& text, Msg kind) {
    radio.push_back({time, text, kind});
    while (radio.size() > 60) radio.pop_front();
}

// ---------------- the task groups ----------------
int World::carrierOf(Nation side) const {
    for (const Ship& s : ships) if (s.carrier && s.side == side && !s.sinking) return s.id;
    for (const Ship& s : ships) if (s.carrier && s.side == side) return s.id;
    return -1;
}
int World::homeCarrier(const Aircraft& a) const {
    if (a.homeShip >= 0 && a.homeShip < int(ships.size())) return a.homeShip;
    return carrierOf(a.side);
}

// ---------------- contacts ----------------
float World::waterHeight(V3) const { return 0; }

ContactQuery World::contact(V3 p) const {
    ContactQuery q;
    for (const Ship& s : ships) {
        const V3 d = p - s.pos;
        if (d.x * d.x + d.z * d.z > (s.length * 0.6f) * (s.length * 0.6f) || p.y > s.deckY + 45) continue;
        const V3 l = s.toLocal(p);
        auto inBox = [&](const Box& b) { return l.x > b.lo.x && l.x < b.hi.x && l.z > b.lo.z && l.z < b.hi.z && l.y > b.lo.y && l.y < b.hi.y; };
        if (inBox(s.island)) { q.kind = ContactQuery::Obstacle; q.depth = 1; q.what = "hit the ship"; return q; }
        for (const Box& b : s.structure) if (inBox(b)) { q.kind = ContactQuery::Obstacle; q.depth = 1; q.what = "hit the ship"; return q; }
        const bool overDeck = l.x > s.deckAft && l.x < s.deckFwd && std::fabs(l.z) < s.deckHalfW;
        if (s.carrier && overDeck && l.y < s.deckY && l.y > s.deckY - 3.0f) {
            for (const DeckHole& h : s.holes)
                if (h.repair < 1 && (l.x - h.x) * (l.x - h.x) + (l.z - h.z) * (l.z - h.z) < h.r * h.r * (1 - h.repair)) { q.kind = ContactQuery::Obstacle; q.depth = 1; q.what = "hit the ship"; return q; }
            q.kind = ContactQuery::Deck; q.depth = s.deckY - l.y; q.normal = s.rot().rotate({0, 1, 0});
            q.surfaceVel = s.velAt(p); q.carrier = s.id;
            return q;
        }
        if (s.carrier && s.barrierUp && std::fabs(l.x - s.barrierX) < 0.6f && l.y < s.deckY + 1.4f && l.y > s.deckY && std::fabs(l.z) < 13) {
            q.kind = ContactQuery::Obstacle; q.depth = 1; q.what = "hit the ship"; return q;
        }
        // hull (tapered at the bow)
        const float half = s.length * 0.48f;
        if (l.x > -half && l.x < half && l.y > -s.draft && l.y < s.deckY - (s.carrier ? 0.5f : 0.0f)) {
            const float taper = l.x > half * 0.55f ? 1.0f - (l.x - half * 0.55f) / (half * 0.45f) * 0.85f : 1.0f;
            if (std::fabs(l.z) < s.beam * 0.5f * taper) { q.kind = ContactQuery::Obstacle; q.depth = 1; q.what = "hit the ship"; return q; }
        }
    }
    // islands: the ground, and the jungle canopy above it
    for (const Island& isl : islands) {
        if (!isl.inside(p.x, p.z)) continue;
        const float gh = isl.heightAt(p.x, p.z);
        if (gh <= 0.0f) break;   // reef flat and lagoon: water
        const float can = isl.canopyAt(p.x, p.z);
        if (can > 0 && p.y < gh + can && p.y > gh - 0.5f) { q.kind = ContactQuery::Obstacle; q.depth = gh + can - p.y; q.what = "flew into the trees"; return q; }
        if (p.y < gh) {
            q.kind = ContactQuery::Ground; q.depth = gh - p.y; q.normal = isl.normalAt(p.x, p.z);
            const Surface sf = isl.surfaceAt(p.x, p.z);
            q.rough = sf == Surface::Runway ? 0.0f : sf == Surface::Road ? 0.25f : sf == Surface::Grass || sf == Surface::Camp ? 0.5f : sf == Surface::Sand ? 0.7f : 1.0f;
            return q;
        }
        break;
    }
    if (p.y < waterHeight(p)) { q.kind = ContactQuery::Water; q.depth = waterHeight(p) - p.y; }
    return q;
}

float World::groundHeight(float x, float z) const {
    for (const Island& isl : islands) if (isl.inside(x, z)) return isl.heightAt(x, z);
    return -50.0f;
}
float World::surfaceY(float x, float z) const {
    for (const Island& isl : islands) if (isl.inside(x, z)) { const float gh = isl.heightAt(x, z); return gh > 0 ? gh + isl.canopyAt(x, z) : 0.0f; }
    return 0.0f;
}
int World::islandAt(float x, float z) const {
    for (const Island& isl : islands) if (isl.inside(x, z) && isl.heightAt(x, z) > 0) return isl.id;
    return -1;
}
bool World::isRunway(float x, float z, int* island, int* runway) const {
    for (const Island& isl : islands) {
        if (!isl.inside(x, z)) continue;
        for (size_t r = 0; r < isl.runways.size(); ++r) {
            const Runway& rw = isl.runways[r];
            const V3 ab = rw.b - rw.a; const float L = len(V3{ab.x, 0, ab.z});
            const V3 f = V3{ab.x, 0, ab.z} / std::max(L, 1.0f);
            const V3 rel{x - rw.a.x, 0, z - rw.a.z};
            const float al = dot(rel, f), ac = dot(rel, V3{-f.z, 0, f.x});
            if (al > -10 && al < L + 10 && std::fabs(ac) < rw.halfWidth) { if (island) *island = isl.id; if (runway) *runway = int(r); return true; }
        }
    }
    return false;
}

V3 World::hookForce(Aircraft& a, V3 hw, V3 hv, float dt) {
    (void)dt;
    int sid = a.carrierId;
    if (sid < 0) {   // the hook is about to meet whichever carrier deck it is over
        float bd = 400;
        for (const Ship& sh : ships) if (sh.carrier) { const float d = len(sh.pos - hw); if (d < bd) { bd = d; sid = sh.id; } }
        if (sid < 0) return {};
    }
    Ship& s = ships[size_t(sid)];
    const V3 l = s.toLocal(hw);
    V3& prev = lastHookLocal[size_t(a.id)];
    const V3 before = prev; prev = l;
    if (a.trappedWire < 0) {
        if (std::fabs(l.z) > s.wireHalfW || l.y > s.deckY + 0.45f || l.y < s.deckY - 0.8f) return {};
        for (size_t i = 0; i < s.wires.size(); ++i) {
            const float x = s.wires[i];
            if (before.x < x && l.x >= x && l.x - before.x < 3.0f) {
                a.trappedWire = int(i); a.wirePayout = 0;
                a.events.push_back({EvKind::Trap, P_HOOK, hw, a.vel, "caught the " + std::to_string(i + 1) + " wire"});
                break;
            }
        }
        if (a.trappedWire < 0) return {};
    }
    // hydraulic arresting engine: force grows with the payout speed and the length run out
    const float wx = s.wires[size_t(a.trappedWire)];
    const float payout = std::max(0.0f, l.x - wx);
    a.wirePayout = payout;
    const V3 fwd = s.rot().rotate({1, 0, 0});
    const float rv = dot(hv - s.velAt(hw), fwd);
    if (payout > 44) {   // ran out the whole purchase: the wire parts
        a.trappedWire = -1;
        a.events.push_back({EvKind::HookBroke, P_HOOK, hw, a.vel, "arresting wire parted"});
        return {};
    }
    if (rv < 1.0f && payout > 1) { a.ctl.brakes = true; if (a.status == Status::Flying || a.status == Status::OnDeck) a.status = Status::Trapped; }
    float f = 110.0f * std::max(rv, 0.0f) * std::fabs(rv) + 1800.0f * payout + 4000.0f * std::max(rv, 0.0f);
    if (rv < 0) f = std::max(0.0f, 600.0f * payout + 3000.0f * rv);   // the wire only pulls
    f = std::min(f, 190000.0f);
    // the wire pulls back toward the deck centreline sheaves
    V3 dir = -fwd; dir = dir + s.rot().rotate({0, 0, -l.z * 0.02f});
    return norm(dir) * f;
}

bool World::doomed(const Aircraft& a) const {
    if (a.parked) {   // nobody aboard: destroyed when it burns, breaks or blows up
        if (!a.alive() || a.wreck || a.eng.fire > 0) return true;
        for (const Tank& t : a.tanks) if (t.fire > 0) return true;
    } else if (!a.alive() || a.pilot.dead || a.pilot.bailedOut) return true;
    for (int p : {P_WING_IN_L, P_WING_IN_R, P_WING_OUT_L, P_WING_OUT_R, P_FUS_AFT})
        if (a.def->parts[p].present && a.parts[p].detached) return true;
    return false;
}

V3 World::predictImpact(V3 p, V3 v, float groundY) const {
    for (int i = 0; i < 600 && p.y > groundY; ++i) { const float dt = 0.05f; v.y -= kG * dt; v = v * (1 - 0.004f * dt); p += v * dt; }
    return p;
}

// ---------------- frame / step ----------------
void World::update(float frameDt) {
    accumulator += std::min(frameDt, 0.1f);
    while (accumulator >= fixedDt) { step(fixedDt); accumulator -= fixedDt; }
}

void World::step(float dt) {
    time += dt;
    stepShips(dt);
    for (size_t i = 0; i < aircraft.size(); ++i) {
        Aircraft& a = *aircraft[i];
        if (a.parked) { if (a.alive()) { a.ctl = Controls{}; a.ctl.brakes = true; a.ctl.gearDown = true; } a.step(dt, *this); handleEvents(a); continue; }
        if (ai[i] && (int(i) != player || playerAutopilot) && a.controllable()) aiThink(*this, *ai[i], dt);
        if (!a.controllable() && a.alive()) { a.ctl.fire = false; if (a.pilot.dead || a.pilot.bailedOut) { a.ctl.pitch *= 0.99f; } }
        a.step(dt, *this);
        if (a.alive()) { fireGuns(a, dt); rearGunner(a, dt); }
        if (a.ctl.release && a.bombAboard && a.status == Status::Flying) {
            a.bombAboard = false; a.ctl.release = false;
            const V3 at = a.toWorld(center(a.def->parts[P_BOMB].box)) + a.up() * -0.3f;
            if (a.torpedoLoad) {
                Torpedo t; t.pos = at; t.vel = a.vel + a.up() * -1.0f; t.owner = a.id; t.side = a.side;
                t.heading = std::atan2(a.vel.z, a.vel.x);
                torpedoes.push_back(t); stats.torpedoesDropped++;
                if (int(i) == player) say("Torpedo away!", Msg::Info);
            } else {
                Bomb b; b.pos = at; b.vel = a.vel + a.up() * -1.5f; b.kg = a.storeKg; b.owner = a.id;
                bombs.push_back(b); stats.bombsDropped++;
            }
        }
        handleEvents(a);
    }
    stepUnits(dt);
    stepBullets(dt);
    stepBombs(dt);
    stepTorpedoes(dt);
    stepDebris(dt);
    stepLso(dt);
    for (Effect& e : effects) { e.age += dt; e.pos += e.vel * dt; }
    effects.erase(std::remove_if(effects.begin(), effects.end(), [](const Effect& e) { return e.age > e.life; }), effects.end());
}

// ---------------- guns ----------------
void World::fireGuns(Aircraft& a, float dt) {
    const AircraftDef& d = *a.def;
    const bool trigger = a.ctl.fire && a.controllable() && a.status == Status::Flying;
    for (size_t i = 0; i < d.guns.size(); ++i) {
        const GunDef& g = d.guns[i];
        float& cd = a.gunCooldown[i];
        cd = std::max(cd - dt, -0.05f);
        if (!trigger || !a.gunUsable(int(i))) continue;
        const float rof = g.rof * (g.synchronized ? 0.85f : 1.0f);
        while (cd <= 0 && a.ammo[i] > 0) {
            cd += 1.0f / rof;
            // harmonised: wing guns converge on the sight line at the convergence range, lifted for drop
            V3 aimB{d.eye.x + (g.convergence > 0 ? g.convergence : 300.0f), d.eye.y, 0};
            V3 dirB = norm(aimB - g.pos);
            const float tf = (g.convergence > 0 ? g.convergence : 300.0f) / ammoDef(g.belt[0]).mv;
            dirB.y += 0.5f * kG * tf * tf / (g.convergence > 0 ? g.convergence : 300.0f);
            // an AI pilot strafing walks the burst onto the target: the guns' line pulled toward it, by at most
            // about a degree and a half (the fine stick and rudder work the AI's steering does not model)
            if (const AIPilot* ap = ai[size_t(a.id)].get(); ap && ap->aimValid && (a.id != player || playerAutopilot)) {
                const V3 want = a.rot.unrotate(ap->aimDir);
                const float ang = std::acos(clampf(dot(norm(dirB), want), -1, 1));
                if (ang > 1e-4f) dirB = norm(norm(dirB) + (want - norm(dirB)) * std::min(1.0f, 0.026f / ang));
            }
            dirB = norm(dirB + V3{0, a.rng.normal() * 0.0018f, a.rng.normal() * 0.0018f});
            Projectile p;
            p.kind = g.belt[a.gunBeltPos[i] % g.belt.size()]; a.gunBeltPos[i]++;
            p.vel = a.vel + a.rot.rotate(dirB) * ammoDef(p.kind).mv;
            p.pos = p.prev = a.toWorld(g.pos) + p.vel * (a.rng.uniform() * dt);
            p.owner = a.id; p.side = a.side; p.maxAge = 3.5f;
            bullets.push_back(p);
            a.ammo[i]--;
            // wing .50s jam under g (ammunition feed)
            if (!g.synchronized && std::fabs(a.gLoad) > 4.5f && a.rng.chance(0.0015f * (std::fabs(a.gLoad) - 4.5f))) a.gunFeedJam[i] = true;
        }
    }
}

void World::rearGunner(Aircraft& a, float dt) {
    if (!a.def->parts[P_GUNNER].present || a.parts[P_GUNNER].health <= 0 || a.gunnerAmmo <= 0 || a.status != Status::Flying) return;
    a.gunnerCooldown -= dt;
    if (a.gunnerCooldown > 0) return;
    // nearest enemy fighter in the rear hemisphere, inside 650 m
    int best = -1; float bd = 550;
    for (auto& o : aircraft) {
        if (o->side == a.side || !o->alive() || o->status != Status::Flying) continue;
        const V3 rel = o->pos - a.pos; const float d = len(rel);
        if (d > bd) continue;
        const V3 rb = a.rot.unrotate(rel);
        if (rb.x > d * 0.2f) continue;                      // not forward
        if (rb.x < -0.7f * d && std::fabs(rb.y) < 0.12f * d) continue;   // dead astern, below the fin: masked by the tail
        best = o->id; bd = d;
    }
    if (best < 0) { a.gunnerCooldown = 0.3f; return; }
    const Aircraft& t = ac(best);
    const std::vector<uint8_t>& belt = a.def->gunnerBelt;
    const AmmoDef& am = ammoDef(belt.empty() ? int(A_77_BALL) : int(belt[0]));
    const V3 gun = a.toWorld(a.def->gunnerPos);
    const V3 rel = t.pos - gun;
    const float tf = len(rel) / am.mv;
    // a hand-held flexible gun in a 100-knot slipstream: the lead is guessed (ring sight), not computed, and the
    // gunner is thrown about by every manoeuvre. Wartime figures put flexible-gun hits at around one round in a hundred.
    const V3 relVel = t.vel - a.vel;
    const float leadGuess = 1.0f + 0.35f * a.rng.normal();
    V3 aim = rel + relVel * (tf * leadGuess) + V3{0, 0.5f * kG * tf * tf, 0};
    const float angRate = len(cross(rel, relVel)) / std::max(dot(rel, rel), 1.0f);
    const float spread = 0.018f * (0.4f + a.parts[P_GUNNER].health) + 0.012f * std::fabs(a.gLoad - 1) + 0.15f * angRate;
    V3 dir = norm(norm(aim) + V3{a.rng.normal(), a.rng.normal(), a.rng.normal()} * spread);
    Projectile p; p.kind = belt.empty() ? uint8_t(A_77_BALL) : belt[size_t(a.gunnerAmmo) % belt.size()];
    p.vel = a.vel + dir * am.mv; p.pos = p.prev = gun; p.owner = a.id; p.side = a.side; p.maxAge = 2.5f;
    bullets.push_back(p);
    a.gunnerAmmo--;
    a.gunnerCooldown = 1.0f / 13.0f;
    if (a.gunnerAmmo % 25 == 0) a.gunnerCooldown = 0.6f;   // bursts, drum changes
}

// ---------------- projectiles ----------------
void World::flakBurst(V3 at, float heKg, int owner) {
    spawnFx(heKg > 1 ? FxKind::Flak : FxKind::Explosion, at, {}, heKg > 1 ? 9.0f : 1.2f, heKg > 1 ? 9.0f : 2.0f);
    const float lethal = 4.5f * std::cbrt(heKg) * 1.4f, fragR = heKg > 1 ? 70.0f : 12.0f;
    for (auto& ap : aircraft) {
        Aircraft& a = *ap;
        if (!a.alive() || a.status != Status::Flying) continue;
        const float d = len(a.pos - at);
        if (d > fragR) continue;
        if (d < lethal) a.applyBlast(at, heKg, lethal, owner, time);
        // fragments: count by the solid angle the aircraft presents
        const float area = a.def->wingArea + 10.0f;
        const int n = std::min(30, int(heKg * 110.0f * area / (4 * kPi * std::max(d * d, 4.0f))));
        // fragments land where the airframe presents area: weight the parts by box cross-section
        float areas[P_COUNT]; float total = 0;
        for (int q = 0; q < P_COUNT; ++q) {
            areas[q] = 0;
            if (!a.def->parts[q].present || a.parts[q].detached) continue;
            const V3 e = a.def->parts[q].box.hi - a.def->parts[q].box.lo;
            areas[q] = (e.x * e.y + e.y * e.z + e.x * e.z) * a.def->parts[q].hitChance;
            total += areas[q];
        }
        for (int k = 0; k < n; ++k) {
            float pick = a.rng.uniform() * total; int p = 0;
            while (p < P_COUNT - 1 && (pick -= areas[p]) > 0) ++p;
            if (areas[p] <= 0) continue;
            const Box& b = a.def->parts[p].box;
            const V3 tb{a.rng.range(b.lo.x, b.hi.x), a.rng.range(b.lo.y, b.hi.y), a.rng.range(b.lo.z, b.hi.z)};
            const V3 tw = a.toWorld(tb);
            Projectile fr; fr.kind = A_FRAG; fr.vel = norm(tw - at) * 900.0f; fr.owner = owner;
            a.applyHit(fr, tw - norm(tw - at) * 11.0f, norm(tw - at), owner, time);
        }
    }
}

void World::stepBullets(float dt) {
    for (Projectile& p : bullets) {
        if (!p.alive) continue;
        p.prev = p.pos;
        const AmmoDef& am = ammoDef(p.kind);
        const float r = atmosphere(p.pos.y).rho / 1.225f;
        p.vel -= p.vel * (len(p.vel) * am.dragK * r * dt);
        p.vel.y -= kG * dt;
        p.pos += p.vel * dt;
        p.age += dt;
        if (p.age > p.maxAge) {
            p.alive = false;
            if (am.heKg > 0.03f) flakBurst(p.pos, am.heKg, p.owner);   // timed / self-destruct burst
            continue;
        }
        // aircraft
        for (auto& ap : aircraft) {
            Aircraft& a = *ap;
            if (a.id == p.owner || !a.alive()) continue;
            const float R = a.def->span * 0.5f + 1.0f;
            const V3 s0 = p.prev + a.vel * dt, s1 = p.pos;   // segment relative to the aircraft's current position
            const V3 d = s1 - s0;
            const float dl = len(d);
            if (dl < 1e-4f) continue;
            const V3 dn = d / dl;
            const float t = clampf(dot(a.pos - s0, dn), 0, dl);
            const V3 closest = s0 + dn * t;
            const float miss = len(closest - a.pos);
            if (p.proximity > 0 && miss < p.proximity && a.side != p.side) {   // VT fuze
                p.alive = false; flakBurst(closest, am.heKg, p.owner); break;
            }
            if (miss > R) continue;
            if (a.applyHit(p, closest - dn * 11.0f, dn, p.owner, time)) {
                p.alive = false;
                spawnFx(am.heKg > 0 ? FxKind::Explosion : FxKind::HitSpark, closest, a.vel, am.heKg > 0 ? 0.35f : 0.15f, am.heKg > 0 ? 1.4f : 0.5f);
                break;
            }
        }
        if (!p.alive) continue;
        // ground units, the ground, ships and the sea
        const float gh = groundHeight(p.pos.x, p.pos.z);
        if (gh > -5 && p.pos.y < gh + 14 && !units.empty()) {
            const V3 mid = (p.prev + p.pos) * 0.5f;
            const int cx = int(std::floor(mid.x / 16.0f)), cz = int(std::floor(mid.z / 16.0f));
            for (int dx = -1; dx <= 1 && p.alive; ++dx) for (int dz = -1; dz <= 1 && p.alive; ++dz) {
                const uint32_t h = (uint32_t(cx + dx) * 73856093u ^ uint32_t(cz + dz) * 19349663u) & 4095u;
                for (int ui = unitGrid.empty() ? -1 : unitGrid[h]; ui >= 0; ui = unitNext[size_t(ui)]) {
                    GroundUnit& u = units[size_t(ui)];
                    if (int(u.side) == int(p.side) && p.owner < -9999) continue;   // troops don't shoot through their own
                    const UnitDef& ud = u.def();
                    const float c = std::cos(u.heading), sn = std::sin(u.heading);
                    auto loc = [&](V3 w) { const V3 d = w - u.pos; return V3{d.x * c + d.z * sn, d.y, -d.x * sn + d.z * c}; };
                    const float hgt = u.state == UnitState::Prone || u.dead ? 0.45f : ud.height;
                    const float hl = ud.infantry && (u.state == UnitState::Prone || u.dead) ? 0.9f : ud.halfL;
                    const Box b{{-hl, 0, -ud.halfW}, {hl, hgt, ud.halfW}};
                    const V3 a0 = loc(p.prev), a1 = loc(p.pos);
                    float t0, t1;
                    if (!segBox(a0, a1 - a0, b, t0, t1) || t0 > 1 || t1 < 0) continue;
                    const V3 at = p.prev + (p.pos - p.prev) * clampf(t0, 0, 1);
                    if (u.dead && !ud.structure) continue;
                    if (unitHitByBullet(u, p, at)) { p.alive = false; break; }
                }
            }
            if (!p.alive) continue;
        }
        if (p.pos.y < 45 || p.pos.y < gh + 45) {
            ContactQuery c = contact(p.pos);
            if (c.kind == ContactQuery::Water) {
                p.alive = false;
                if (rng.chance(0.35f)) spawnFx(FxKind::Splash, {p.pos.x, 0, p.pos.z}, {}, 1.2f, am.caliberMM > 15 ? 2.0f : 1.0f);
                if (am.heKg > 0.03f) flakBurst({p.pos.x, 0.5f, p.pos.z}, am.heKg, p.owner);
            } else if (c.kind == ContactQuery::Ground || (c.kind == ContactQuery::Obstacle && c.what && c.what[0] == 'f')) {
                p.alive = false;
                const V3 at{p.pos.x, std::max(gh, 0.0f), p.pos.z};
                if (rng.chance(am.caliberMM > 10 ? 0.6f : 0.25f)) spawnFx(FxKind::Dust, at, {}, 1.4f, am.caliberMM > 15 ? 3.0f : 1.6f);
                // (a shell that hits the bank of its own gun pit is a dud, not a disaster)
                const bool ownPit = p.owner <= -10000 && len(units[size_t(-10000 - p.owner)].pos - at) < 30.0f;
                if (am.heKg > 0.009f && !ownPit) groundBlast(at, am.heKg, p.owner, false);
                // a heavy round from the air that strikes next to a man: ricochet, stone and coral splinters
                if (p.owner >= 0 && am.caliberMM >= 7 && !unitGrid.empty()) {
                    const int cx = int(std::floor(at.x / 16.0f)), cz = int(std::floor(at.z / 16.0f));
                    const uint32_t h = (uint32_t(cx) * 73856093u ^ uint32_t(cz) * 19349663u) & 4095u;
                    for (int ui = unitGrid[h]; ui >= 0; ui = unitNext[size_t(ui)]) {
                        GroundUnit& u = units[size_t(ui)];
                        if (u.dead || !u.def().infantry || u.side == p.side) continue;
                        const float d = len(V3{u.pos.x - at.x, 0, u.pos.z - at.z});
                        const float r = am.caliberMM >= 12 ? 2.2f : 1.4f;
                        if (d < r && rng.chance((u.state == UnitState::Prone ? 0.12f : 0.3f) * (1.0f - d / r))) unitDestroyed(u, p.owner);
                    }
                }
                // strafing: the AA crews near the strikes take cover
                if (p.owner >= 0) for (GroundUnit& u : units) if (u.hasAA && !u.dead && len(u.pos - at) < 14.0f) unitAA[size_t(u.aaIndex)].suppressed = std::max(unitAA[size_t(u.aaIndex)].suppressed, 2.5f);
            } else if (c.kind != ContactQuery::None) {
                p.alive = false; spawnFx(FxKind::HitSpark, p.prev, {}, 0.2f, 0.8f);
                // which ship: strafing knocks out gun crews; a PT boat's plywood hull and petrol tanks suffer
                for (Ship& sh : ships) {
                    const V3 d = p.pos - sh.pos;
                    if (d.x * d.x + d.z * d.z > sh.length * sh.length * 0.36f) continue;
                    const V3 l = sh.toLocal(p.pos);
                    if (p.side == sh.side && p.owner < 0) break;
                    for (AAMount& m : sh.aa) {
                        const float r = len(m.local - l);
                        if (r < 4.0f && rng.chance(am.caliberMM >= 12 ? 0.22f : 0.08f)) m.health -= 0.5f;
                        if (r < 10.0f) m.suppressed = std::max(m.suppressed, 2.0f);
                    }
                    if (sh.hull == HullType::PT && !sh.sinking) {
                        sh.integrity -= 0.5f * am.mass * am.mv * am.mv / 1.6e6f + am.heKg * 6.0f;
                        if (rng.chance(0.012f * am.incendiary + am.heKg)) sh.fires.push_back({{l.x, sh.deckY, l.z}, 0.7f});
                    }
                    break;
                }
            }
        }
    }
    bullets.erase(std::remove_if(bullets.begin(), bullets.end(), [](const Projectile& p) { return !p.alive; }), bullets.end());
}

void World::bombHit(Ship& s, V3 at, float kg, int owner) {
    const V3 l = s.toLocal(at);
    stats.bombsHit++;
    spawnFx(FxKind::DeckHit, at, s.velocity(), 2.5f, 22.0f);
    spawnFx(FxKind::Fireball, at + V3{0, 4, 0}, s.velocity() + V3{0, 6, 0}, 3.0f, 14.0f);
    s.bombHits++;
    s.integrity -= 0.88f / s.def().bombHits * std::pow(kg / 250.0f, s.hull == HullType::BB ? 1.3f : 1.0f);
    if (s.carrier) {
        s.holes.push_back({l.x, l.z, 4.5f + 1.5f * kg / 250.0f, 0});
        s.fires.push_back({{l.x, s.deckY, l.z}, 0.8f});
        if (rng.chance(0.5f)) s.fires.push_back({{l.x + rng.range(-20, 20), s.deckY, clampf(l.z + rng.range(-8, 8), -14, 14)}, 0.5f});   // hangar fire venting
        if (rng.chance(0.15f)) { s.targetSpeed = std::max(8 * kKnot, s.targetSpeed - 6 * kKnot); say(s.name + ": hit in the engineering spaces, speed reduced", s.side == playerSide() ? Msg::Bad : Msg::Good); }
    }
    for (AAMount& m : s.aa) if (len(m.local - l) < 18.0f) m.health = 0;
    // anything parked nearby is wrecked
    for (auto& ap : aircraft) {
        Aircraft& a = *ap;
        if (a.status == Status::Flying || !a.alive()) continue;
        if (len(a.pos - at) < 18.0f) { a.applyBlast(at, 120.0f, 20.0f, owner, time); }
    }
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s: BOMB HIT %s", s.name.c_str(), s.carrier ? "on the flight deck" : l.x > s.length * 0.2f ? "forward" : l.x < -s.length * 0.2f ? "aft" : "amidships");
    say(buf, s.side == playerSide() ? Msg::Bad : Msg::Good);
    if (s.carrier && !s.deckUsable() && s.id == carrier) say("Flight deck holed aft: cannot recover aircraft until it is patched", Msg::Warn);
}

void World::stepBombs(float dt) {
    for (Bomb& b : bombs) {
        if (!b.alive) continue;
        b.age += dt;
        b.vel.y -= kG * dt; b.vel = b.vel * (1 - 0.004f * dt);
        const V3 prev = b.pos;
        b.pos += b.vel * dt;
        if (b.age < 0.3f) continue;   // arming / clearing the aircraft
        for (Ship& s : ships) {
            const V3 l = s.toLocal(b.pos);
            const bool overDeck = l.x > s.deckAft && l.x < s.deckFwd && std::fabs(l.z) < s.deckHalfW + 1;
            const bool island = l.x > s.island.lo.x && l.x < s.island.hi.x && l.z > s.island.lo.z && l.z < s.island.hi.z && l.y < s.island.hi.y;
            if ((overDeck && l.y < s.deckY) || island) { b.alive = false; bombHit(s, b.pos, b.kg, b.owner); break; }
        }
        if (!b.alive) continue;
        const float gh = groundHeight(b.pos.x, b.pos.z);
        if (gh > 0 && b.pos.y <= gh + 6) {
            // a direct hit on a building or vehicle, or the ground
            bool direct = false;
            for (GroundUnit& u : units) {
                const UnitDef& ud = u.def();
                if (ud.infantry || len(V3{u.pos.x - b.pos.x, 0, u.pos.z - b.pos.z}) > ud.halfL + 2 || b.pos.y > u.pos.y + ud.height) continue;
                direct = true; break;
            }
            if (direct || b.pos.y <= gh) { b.alive = false; groundBlast({b.pos.x, std::max(gh, std::min(b.pos.y, gh + 4)), b.pos.z}, b.kg * 0.45f, b.owner, true); continue; }
        }
        if (b.pos.y <= 0) {
            b.alive = false;
            spawnFx(FxKind::BigSplash, {b.pos.x, 0, b.pos.z}, {}, 4.0f, 18.0f);
            for (Ship& s : ships) {
                const V3 l = s.toLocal(b.pos);
                if (std::fabs(l.x) < s.length * 0.55f && std::fabs(l.z) < s.beam * 0.5f + 25) {
                    s.nearMisses++; s.integrity -= s.hull == HullType::PT ? 0.6f : 0.2f / s.def().bombHits;
                    say(s.name + ": near miss " + (l.z > 0 ? "to starboard" : "to port"), s.side == playerSide() ? Msg::Warn : Msg::Info);
                }
            }
        }
        (void)prev;
    }
    bombs.erase(std::remove_if(bombs.begin(), bombs.end(), [](const Bomb& b) { return !b.alive; }), bombs.end());
}

// ---------------- torpedoes ----------------
void World::torpedoHit(Ship& s, V3 at, int owner, float warhead) {
    (void)owner;
    const ShipClassDef& d = s.def();
    s.torpedoHits++; stats.torpedoHits++;
    s.integrity -= 0.88f / d.torpHits * warhead;
    s.flooding += 1.6f / d.torpHits * warhead;
    s.targetSpeed = std::max(s.carrier ? 10 * kKnot : 0.0f, s.targetSpeed - (s.hull == HullType::BB || s.carrier ? 7.0f : 20.0f) * kKnot * warhead);
    spawnFx(FxKind::TorpedoHit, {at.x, 0, at.z}, s.velocity(), 6.0f, 45.0f);
    for (AAMount& m : s.aa) if (len(m.local - s.toLocal(at)) < 14.0f) m.health = 0;
    const V3 l = s.toLocal(at);
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s: TORPEDO HIT %s side %s", s.name.c_str(), l.z > 0 ? "starboard" : "port", l.x > s.length * 0.2f ? "forward" : l.x < -s.length * 0.2f ? "aft" : "amidships");
    say(buf, s.side == playerSide() ? Msg::Bad : Msg::Good);
    if (l.x < -s.length * 0.3f && rng.chance(0.5f)) { s.targetSpeed = std::min(s.targetSpeed, 6 * kKnot); say(s.name + ": steering gear damaged", s.side == playerSide() ? Msg::Bad : Msg::Good); }
}

void World::stepTorpedoes(float dt) {
    for (Torpedo& t : torpedoes) {
        if (!t.alive) continue;
        t.age += dt;
        if (t.state == Torpedo::Falling) {
            t.vel.y -= kG * dt; t.vel = t.vel * (1 - 0.01f * dt);
            t.pos += t.vel * dt;
            const float gh = groundHeight(t.pos.x, t.pos.z);
            if (gh > 0 && t.pos.y <= gh) { t.alive = false; groundBlast({t.pos.x, gh, t.pos.z}, 100.0f, t.owner, true); continue; }
            if (t.pos.y > 0) continue;
            // water entry. The Type 91 Mod 2's wooden tail fins break away on entry; it survives drops up to about
            // 180 kt from 100 m or so. Faster, higher or steeper and it breaks up, dives into the bottom or porpoises.
            const float vh = std::sqrt(t.vel.x * t.vel.x + t.vel.z * t.vel.z);
            const float entry = std::atan2(-t.vel.y, std::max(vh, 1.0f));
            const float speedKt = len(t.vel) / kKnot;
            float ok = 0.96f;
            ok *= clampf(1.0f - (speedKt - 185.0f) / 70.0f, 0, 1);
            ok *= clampf(1.0f - (entry / kDeg - 26.0f) / 16.0f, 0, 1);
            spawnFx(FxKind::Splash, {t.pos.x, 0, t.pos.z}, {}, 2.5f, 6.0f);
            t.pos.y = -4; t.heading = std::atan2(t.vel.z, t.vel.x);
            if (!rng.chance(ok)) {
                t.state = Torpedo::Failed; t.alive = false;
                if (t.owner == player) say(speedKt > 200 ? "Your torpedo broke up on hitting the water (too fast)" : entry > 25 * kDeg ? "Your torpedo dived and did not run (too high)" : "Your torpedo ran erratically and sank", Msg::Warn);
                continue;
            }
            t.state = Torpedo::Running; t.run = 0;
            if (t.owner == player) say("Torpedo running hot, straight and normal", Msg::Info);
            continue;
        }
        // running: settle to depth, straight at 42 kt
        const V3 dir{std::cos(t.heading), 0, std::sin(t.heading)};
        t.vel = dir * t.speed;
        const V3 prev = t.pos;
        t.pos += t.vel * dt; t.pos.y = -4;
        t.run += t.speed * dt;
        if (t.run > t.maxRun) { t.alive = false; continue; }
        if (groundHeight(t.pos.x, t.pos.z) > -4.5f) {   // into the reef: it runs into the coral and breaks up or explodes
            t.alive = false; spawnFx(FxKind::Splash, {t.pos.x, 0, t.pos.z}, {}, 2.0f, 5.0f);
            if (t.run > t.armRun) spawnFx(FxKind::TorpedoHit, {t.pos.x, 0, t.pos.z}, {}, 4.0f, 25.0f);
            continue;
        }
        for (Ship& s : ships) {
            if (s.sinking && s.pos.y < -10) continue;
            if (s.id == t.ship || s.draft < 2.0f) continue;   // the firer; small craft: it runs under them
            const V3 l = s.toLocal(t.pos);
            const float half = s.length * 0.48f;
            if (l.x < -half || l.x > half) continue;
            const float taper = l.x > half * 0.55f ? 1.0f - (l.x - half * 0.55f) / (half * 0.45f) * 0.85f : l.x < -half * 0.8f ? 0.8f : 1.0f;
            if (std::fabs(l.z) > s.beam * 0.5f * taper || l.y < -s.draft) continue;
            t.alive = false;
            if (t.run < t.armRun) {   // the arming propeller had not run its turns yet
                if (t.owner == player || s.side == playerSide()) say(s.name + ": a torpedo struck but did not explode", Msg::Info);
            } else torpedoHit(s, prev, t.owner, t.warhead);
            break;
        }
    }
    torpedoes.erase(std::remove_if(torpedoes.begin(), torpedoes.end(), [](const Torpedo& t) { return !t.alive; }), torpedoes.end());
}

// ---------------- AA ----------------
void World::stepAA(AAMount* mounts, size_t n, V3 pos, Quat sr, V3 pvel, Nation side, int ownerTag, float dt) {
    struct Spec { int ammo; float rate, range, sigma, life; int fuze; };   // fuze: 0 none (self-destruct), 1 VT, 2 time
    // US: radar-directed 5in and 90mm with VT fuzes, 40mm, 20mm, .50. IJN: 12.7cm and 8cm with mechanical time fuzes
    // (a burst at the predicted range, set by hand: big errors), 25mm with poor sights and slow training, 13.2mm,
    // and the destroyers' low-angle 12.7cm firing barrage.
    static const Spec spec[10] = {{A_5IN_VT, 0.25f, 8500, 0.010f, 14.0f, 1}, {A_BOFORS, 2.0f, 3600, 0.011f, 4.5f, 0}, {A_OERLIKON, 7.5f, 1900, 0.013f, 3.0f, 0},
                                  {A_127_TIME, 0.22f, 8000, 0.024f, 14.0f, 2}, {A_25MM_HE, 3.5f, 2500, 0.030f, 4.0f, 0}, {A_50_API, 12.5f, 1500, 0.014f, 3.0f, 0},
                                  {A_132_TR, 7.5f, 1500, 0.022f, 3.0f, 0}, {A_8CM_TIME, 0.33f, 7000, 0.020f, 12.0f, 2}, {A_127_LA, 0.10f, 6000, 0.040f, 12.0f, 2},
                                  {A_90_VT, 0.40f, 9000, 0.011f, 14.0f, 1}};
    for (size_t mi = 0; mi < n; ++mi) {
        AAMount& m = mounts[mi];
        if (m.health <= 0) continue;
        m.cooldown -= dt;
        if (m.suppressed > 0) { m.suppressed -= dt; continue; }   // the crew are flat behind the splinter shield
        const V3 mp = pos + sr.rotate(m.local);
        const Spec& sp = spec[m.kind < 10 ? m.kind : 0];
        // keep the target while it stays in range, otherwise take the nearest raider
        auto valid = [&](int id) {
            if (id < 0) return false;
            const Aircraft& t = ac(id);
            if (t.side == side || !t.alive() || t.status != Status::Flying || t.parked || heightAbove(t.pos) < 8 || doomed(t)) return false;
            const V3 rel = t.pos - mp; const float d = len(rel);
            if (d > sp.range) return false;
            const V3 rl = sr.unrotate(rel);
            if (m.side != 0 && rl.z * float(m.side) < -0.2f * d) return false;   // the island / hull masks the far side
            return true;
        };
        if (!valid(m.target)) {
            m.target = -1; m.trackTime = 0; float bd = 1e9f;
            for (auto& ap : aircraft) if (valid(ap->id)) { const float d = len(ap->pos - mp); if (d < bd) { bd = d; m.target = ap->id; } }
            if (m.target < 0) continue;
        }
        m.trackTime += dt;
        if (m.cooldown > 0) continue;
        m.cooldown = 1.0f / (sp.rate * float(m.barrels));
        const Aircraft& t = ac(m.target);
        const AmmoDef& am = ammoDef(sp.ammo);
        // director solution: lead the target, lift for gravity
        V3 rel = t.pos - mp; float tf = len(rel) / (am.mv * 0.8f);
        for (int it = 0; it < 3; ++it) { rel = t.pos + (t.vel - pvel) * tf - mp; tf = len(rel) / (am.mv * std::max(0.45f, 1.0f - len(rel) * am.dragK * 0.6f)); }
        V3 aim = rel + V3{0, 0.5f * kG * tf * tf, 0};
        // low targets: the directors lose them in the sea clutter and the guns cannot depress far enough to track smoothly
        const float low = clampf((150.0f - heightAbove(t.pos)) / 120.0f, 0, 1);
        const float sig = sp.sigma * (1.0f + 2.5f * std::exp(-m.trackTime / 4.0f)) * (1.0f + len(t.vel) / 200.0f) * (1.0f + 1.2f * low);
        V3 dir = norm(norm(aim) + V3{rng.normal(), rng.normal(), rng.normal()} * sig);
        if (ownerTag <= -10000 && dir.y < 0.03f) continue;   // a gun pit cannot fire into the ground round it
        Projectile p; p.kind = uint8_t(sp.ammo); p.vel = pvel + dir * am.mv; p.pos = p.prev = mp + dir * 3.0f;
        p.owner = ownerTag; p.side = side;
        p.maxAge = sp.fuze == 1 ? tf + rng.range(0.1f, 0.6f) : sp.fuze == 2 ? tf * (1.0f + rng.normal() * 0.06f) : sp.life;
        if (sp.fuze == 1) {
            p.proximity = 21.0f;
            // a VT fuze aimed at a wave-top raider is set off early by the radar echo off the sea
            if (heightAbove(t.pos) < 60 && rng.chance(0.6f * (1.0f - heightAbove(t.pos) / 60.0f) + 0.2f)) p.maxAge = tf * rng.range(0.35f, 0.85f);
        }
        bullets.push_back(p);
        if (am.caliberMM >= 75) spawnFx(FxKind::MuzzleFlash, mp + dir * 4.0f, pvel, 0.15f, 4.0f);
    }
}

// ---------------- debris / parachutes ----------------
void World::stepDebris(float dt) {
    for (Debris& d : debris) {
        if (!d.alive) continue;
        d.age += dt;
        d.vel.y -= kG * dt;
        d.vel = d.vel * (1.0f - 0.35f * dt);   // tumbling panels have lots of drag
        d.pos += d.vel * dt;
        d.rot = d.rot.integrated(d.omega, dt);
        if (d.pos.y < 0) { d.alive = false; spawnFx(FxKind::Splash, {d.pos.x, 0, d.pos.z}, {}, 2.5f, 5.0f); }
    }
    debris.erase(std::remove_if(debris.begin(), debris.end(), [](const Debris& d) { return !d.alive; }), debris.end());
    for (Chute& c : chutes) {
        c.age += dt;
        if (c.inWater) { c.pos.y = 0.3f; continue; }
        const float open = smooth01((c.age - 1.5f) / 2.0f);
        const V3 target = wind + V3{0, -lerpf(50.0f, 5.5f, open), 0};
        c.vel = lerp(c.vel, target, clampf(dt * (0.4f + 2.0f * open), 0, 1));
        c.vel.y -= kG * dt * (1 - open);
        c.pos += c.vel * dt;
        if (c.pos.y <= 0) { c.inWater = true; spawnFx(FxKind::Splash, c.pos, {}, 2.0f, 2.0f); }
    }
    chutes.erase(std::remove_if(chutes.begin(), chutes.end(), [](const Chute& c) { return c.inWater && c.age > 600; }), chutes.end());
}

// ---------------- events -> effects, radio, kills ----------------
static const char* typeName(const Aircraft& a) { return a.def->nickname; }

void World::handleEvents(Aircraft& a) {
    const bool isPlayer = a.id == player;
    for (const DamageEvent& e : a.events) {
        switch (e.kind) {
        case EvKind::Detached: {
            bool withParent = false;
            const int par = a.def->parts[e.part].parent;
            for (const DamageEvent& o : a.events) if (o.kind == EvKind::Detached && o.part == par) withParent = true;
            if (!withParent) {
                Debris d{a.def->type, e.part, a.side, e.worldPos, e.worldVel + V3{rng.normal(), rng.normal() + 2, rng.normal()} * 3.0f,
                         a.rot, V3{rng.normal() * 3, rng.normal() * 3, rng.normal() * 3}, 0,
                         (e.part == P_WING_IN_L && a.tanks[1].fire > 0) || (e.part == P_WING_IN_R && a.tanks[2].fire > 0), true};
                debris.push_back(d);
                spawnFx(FxKind::Explosion, e.worldPos, a.vel, 0.6f, 2.5f);
            }
            if (isPlayer) say(e.text, Msg::Bad);
            break;
        }
        case EvKind::Explosion:
            spawnFx(FxKind::Fireball, e.worldPos, a.vel * 0.8f, 1.6f, 7.0f);
            if (isPlayer) say(e.text, Msg::Bad);
            break;
        case EvKind::Crash: {
            const bool water = a.pos.y < 5 && groundHeight(a.pos.x, a.pos.z) <= 0;
            if (!water && a.status == Status::Crashed) {   // on land: the wreck burns where it lies, and kills what it hits
                for (GroundUnit& u : units) if (!u.dead && len(u.pos - a.pos) < 12.0f) { u.lastAttacker = a.id; u.health -= 0.6f; if (u.health <= 0) unitDestroyed(u, a.id); }
            }
            // into a ship: burning fuel, and the bomb if it still has one
            for (Ship& sh : ships) {
                const V3 l = sh.toLocal(a.pos);
                if (std::fabs(l.x) < sh.length * 0.55f && std::fabs(l.z) < sh.beam && l.y > -2 && l.y < sh.deckY + 25) {
                    say(a.callsign + " crashed into " + sh.name, sh.side == playerSide() ? Msg::Bad : Msg::Good);
                    bombHit(sh, a.pos, a.bombAboard ? a.storeKg + 60 : 60.0f, a.id);
                    a.bombAboard = false;
                    break;
                }
            }
            spawnFx(water ? FxKind::BigSplash : FxKind::Fireball, a.pos, {}, water ? 4.0f : 3.0f, water ? 14.0f : 12.0f);
            if (!water) spawnFx(FxKind::Explosion, a.pos, {}, 1.0f, 8.0f);
            if (isPlayer) { say(std::string("You crashed: ") + e.text, Msg::Bad); stats.crashes++; }
            else if (a.side == playerSide()) say(a.callsign + " went in (" + e.text + ")", Msg::Bad);
            break;
        }
        case EvKind::Ditch:
            spawnFx(FxKind::BigSplash, a.pos, {}, 3.0f, 9.0f);
            say(isPlayer ? std::string("You ditched. A destroyer is coming for you.") : a.callsign + " ditched", isPlayer ? Msg::Warn : Msg::Info);
            chutes.push_back({a.pos + V3{0, 0.5f, 0}, {}, 100, a.side, true, a.id});   // the pilot in the water, raft out
            break;
        case EvKind::BailOut:
            chutes.push_back({a.toWorld(a.def->eye) + a.up() * 1.5f, a.vel * 0.35f + a.up() * 6.0f, 0, a.side, false, a.id});
            say(isPlayer ? std::string("You bailed out") : a.callsign + " bailed out", a.side == playerSide() ? Msg::Warn : Msg::Good);
            break;
        case EvKind::Trap:
            stats.traps += isPlayer ? 1 : 0;
            if (isPlayer) say("Trap! You " + e.text, Msg::Good);
            break;
        case EvKind::HookBroke: case EvKind::GearCollapse:
            if (isPlayer) say(e.text, Msg::Bad);
            break;
        case EvKind::Hit:
            if (isPlayer && e.text.size() && e.text.find("stopped") == std::string::npos && e.text.find("ricochet") == std::string::npos) say(e.text, Msg::Warn);
            else if (isPlayer) say(e.text, Msg::Info);
            break;
        default:
            if (isPlayer) say(e.text, (e.kind == EvKind::PilotHit || e.kind == EvKind::Fire || e.kind == EvKind::EngineFire || e.kind == EvKind::EngineSeized || e.kind == EvKind::PilotKilled || e.kind == EvKind::Overstress) ? Msg::Bad : Msg::Warn);
            else if (e.kind == EvKind::Fire || e.kind == EvKind::EngineFire) spawnFx(FxKind::Fireball, e.worldPos, a.vel, 0.8f, 3.0f);
            break;
        }
    }
    a.events.clear();
    // kill accounting
    if (!killCounted[size_t(a.id)] && doomed(a)) {
        killCounted[size_t(a.id)] = true;
        if (a.parked) {   // destroyed on the ground
            stats.groundKills[1 - int(a.side)]++;
            if (a.lastAttacker >= 0 && a.lastAttacker < int(aircraft.size())) stats.airGround[1 - int(a.side)]++;
            const bool byPlayer = a.lastAttacker == player && player >= 0;
            if (byPlayer) stats.playerGround++;
            if (a.lastAttacker >= 0 && a.lastAttacker < int(aircraft.size()) && ac(a.lastAttacker).side != a.side) ac(a.lastAttacker).kills++;
            say(std::string(a.side == Nation::USN ? "An American " : "A Japanese ") + typeName(a) + " destroyed on the ground" + (byPlayer ? " (you)" : ""), goodFor(a.side == Nation::USN ? Nation::IJN : Nation::USN));
            return;
        }
        stats.losses[int(a.side)]++;
        const bool credited = a.lastAttacker >= 0 && time - a.lastHitTime < 60 && a.lastAttacker < int(aircraft.size());
        if (credited) {
            Aircraft& k = ac(a.lastAttacker);
            if (k.side != a.side) { k.kills++; stats.kills[int(k.side)]++; }
            const std::string who = k.id == player ? std::string("you") : k.callsign;
            if (a.id == player) say("You've been shot down by a " + std::string(typeName(k)), Msg::Bad);
            else if (a.side != playerSide()) say("Splash one " + std::string(typeName(a)) + "! (" + who + ")", Msg::Good);
            else say(a.callsign + "'s " + typeName(a) + " is going down", Msg::Bad);
        } else if (a.lastAttacker <= -10000 && time - a.lastHitTime < 60) {
            if (a.side != playerSide()) say(std::string("Ground fire brings down a ") + typeName(a) + "!", Msg::Good);
            else say(a.callsign + " shot down by ground fire", Msg::Bad);
        } else if (a.lastAttacker <= -100 && time - a.lastHitTime < 60) {
            const int sid = -100 - a.lastAttacker;
            const bool friendlyFire = sid >= 0 && sid < int(ships.size()) && ships[size_t(sid)].side == a.side;
            if (friendlyFire) say(a.callsign + " hit by our own flak!", a.side == playerSide() ? Msg::Bad : Msg::Good);
            else if (a.side != playerSide()) say(std::string("Ship's AA splashes a ") + typeName(a) + "!", Msg::Good);
            else say(a.callsign + " shot down by flak", Msg::Bad);
        } else if (a.side != playerSide()) say(std::string("A ") + typeName(a) + " goes in", Msg::Good);
    }
}

// ---------------- Landing Signal Officer ----------------
void World::stepLso(float dt) {
    Aircraft* a = playerAc();
    if (!a || ships.empty()) { lso.active = false; return; }
    const int hc = homeCarrier(*a);
    if (hc < 0) { lso.active = false; return; }
    carrier = hc;
    Ship& s = ships[size_t(hc)];
    const bool lights = s.side == Nation::IJN;   // no paddles on an IJN deck
    const char* who = lights ? "Deck officer: " : "LSO: ";
    const V3 l = s.toLocal(a->toWorld(a->def->hookPoint));
    const float dist = s.deckAft - l.x;   // metres behind the ramp
    const Euler e = toEuler(a->rot);
    const float hdg = wrapPi(e.heading - s.heading);
    const bool inGroove = a->status == Status::Flying && dist > -5 && dist < 1300 && std::fabs(l.z) < 250 && std::fabs(hdg) < 60 * kDeg &&
                          l.y - s.deckY < 220 && a->gearPos > 0.9f && a->hookPos > 0.9f;
    if (!inGroove) {
        // touched down (or skipped) short of the last wire: the hook may yet catch, the pass is not over
        const bool mayCatch = a->trappedWire < 0 && !s.wires.empty() && dist < 0 && l.x < s.wires.back() + 2 &&
                              (a->status == Status::Flying || a->status == Status::OnDeck);
        if (lso.active && !lso.passOver && mayCatch) { lso.signal = Lso::None; return; }
        if (lso.active && !lso.passOver) {
            // left the groove: either trapped, boltered, or waved off
            if (a->trappedWire >= 0) {
                lso.grade = lso.cutGiven ? (lso.bigFaults ? "FAIR" : lso.faults > 6 ? "FAIR" : "OK") : "NO GRADE (no cut)";
                if (lso.bigFaults > 2) lso.grade = "NO GRADE";
                lso.lastGrade = lso.grade + ", " + std::to_string(a->trappedWire + 1) + " wire";
                say(who + lso.lastGrade, lso.grade == "OK" ? Msg::Good : Msg::Info);
            } else if ((a->status == Status::Flying || a->status == Status::OnDeck) && dist < 0) {
                lso.lastGrade = lso.waveOffGiven ? "WAVE-OFF" : "BOLTER";
                if (!lso.waveOffGiven) { stats.bolters++; say(std::string(who) + "Bolter! Go around.", Msg::Warn); }
            }
            lso.passOver = true;
        }
        lso.active = dist > -5 && dist < 1300 && a->status == Status::Flying ? lso.active : false;
        if (!inGroove && (dist > 1300 || dist < -150)) { lso.active = false; lso.passOver = false; }
        lso.signal = Lso::None;
        return;
    }
    if (!lso.active) { lso = LsoState{}; lso.active = true; lso.lastGrade = ""; }
    lso.lights = lights;
    lso.signalTime -= dt;
    lso.distance = dist;
    // WWII carrier approach: a low, flat, slow final; the LSO gives the cut over the ramp
    const float wantH = 4.0f + std::max(dist, 0.0f) * std::tan(3.0f * kDeg);
    lso.heightErr = (l.y - s.deckY) - wantH;
    lso.lineup = l.z;
    lso.speedErr = a->ias - a->approachSpeed();
    if (lso.signalTime > 0) return;
    lso.signalTime = 0.5f;
    if (lso.cutGiven || lso.waveOffGiven) return;
    Lso sig = Lso::Roger;
    const float tolH = 3.0f + dist * 0.012f, tolZ = 3.0f + dist * 0.015f;
    if (lso.speedErr < -5 * kKnot) sig = Lso::Slow;
    else if (lso.heightErr < -tolH * 2.2f) sig = Lso::TooLow;
    else if (lso.heightErr < -tolH) sig = Lso::Low;
    else if (lso.heightErr > tolH * 2.5f) sig = Lso::TooHigh;
    else if (lso.heightErr > tolH) sig = Lso::High;
    else if (lso.lineup > tolZ) sig = Lso::ComeLeft;
    else if (lso.lineup < -tolZ) sig = Lso::ComeRight;
    else if (lso.speedErr > 9 * kKnot) sig = Lso::Fast;
    if (sig != Lso::Roger) lso.faults++;
    if (sig == Lso::TooLow || sig == Lso::TooHigh || sig == Lso::Slow) lso.bigFaults++;
    // decision at the ramp
    if (dist < 220 && (sig == Lso::TooLow || sig == Lso::TooHigh || std::fabs(lso.lineup) > 14 || lso.speedErr < -9 * kKnot || !s.deckUsable() || s.wires.empty())) {
        sig = Lso::WaveOff; lso.waveOffGiven = true;
        say(lights ? (!s.deckUsable() ? "Deck officer: red flare, foul deck! Go around." : "Deck officer: red flare, go around!")
                   : (!s.deckUsable() ? "LSO: Wave off! Foul deck!" : "LSO: Wave off, wave off!"), Msg::Warn);
    } else if (dist < 22 && std::fabs(lso.heightErr) < 5 && std::fabs(lso.lineup) < 6) {
        sig = Lso::Cut; lso.cutGiven = true;   // on the IJN deck the pilot chops the power himself over the lights
    }
    lso.signal = sig;
}

} // namespace pac
