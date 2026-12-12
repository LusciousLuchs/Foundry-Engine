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

// ---------------- the task group ----------------
void World::addCarrierGroup(V3 pos, float heading, float speedKts) {
    Ship cv;
    cv.id = int(ships.size()); cv.name = "USS Coral Strait (CV)"; cv.carrier = true;
    cv.pos = pos; cv.heading = heading; cv.speed = cv.targetSpeed = speedKts * kKnot;
    cv.length = 262; cv.beam = 28; cv.deckY = 17.0f; cv.draft = 8.5f; cv.deckAft = -130; cv.deckFwd = 128; cv.deckHalfW = 15.5f;
    cv.island = {{-8, 17, 12.0f}, {32, 40, 18.5f}};
    cv.wires = {-106, -100, -94, -88, -82, -76};
    auto mount = [](Ship& s, V3 p, int kind, int barrels, int side) { AAMount m; m.local = p; m.kind = kind; m.barrels = barrels; m.side = side; s.aa.push_back(m); };
    for (float x : {38.0f, 24.0f, -12.0f, -26.0f}) mount(cv, {x, 24, 13}, 0, 2, 1);
    for (float x : {80.0f, 60.0f, -70.0f, -90.0f}) mount(cv, {x, 14.5f, -15.5f}, 0, 1, -1);
    mount(cv, {118, 15, 0}, 1, 4, 0); mount(cv, {-122, 14, 0}, 1, 4, 0);
    mount(cv, {50, 15, 15.5f}, 1, 4, 1); mount(cv, {-50, 15, 15.5f}, 1, 4, 1);
    mount(cv, {30, 15, -16}, 1, 4, -1); mount(cv, {-30, 15, -16}, 1, 4, -1); mount(cv, {12, 32, 15}, 1, 4, 1);
    for (float x = -110; x <= 110; x += 44) { mount(cv, {x, 15.5f, 16.5f}, 2, 1, 1); mount(cv, {x + 20, 15.5f, -16.5f}, 2, 1, -1); }
    ships.push_back(cv);
    carrier = cv.id;
    // destroyer screen
    const V3 fwd{std::cos(heading), 0, std::sin(heading)}, right{-std::sin(heading), 0, std::cos(heading)};
    const char* names[3] = {"USS Halvorsen (DD)", "USS Tarrant (DD)", "USS Becket (DD)"};
    V3 offs[3] = {fwd * 1800 + right * -1300, fwd * 1800 + right * 1300, fwd * -2000};
    for (int i = 0; i < 3; ++i) {
        Ship dd;
        dd.id = int(ships.size()); dd.name = names[i]; dd.carrier = false;
        dd.pos = pos + offs[i]; dd.heading = heading; dd.speed = dd.targetSpeed = speedKts * kKnot;
        dd.length = 115; dd.beam = 12; dd.deckY = 7; dd.draft = 4; dd.deckAft = -57; dd.deckFwd = 57; dd.deckHalfW = 5.5f;
        dd.island = {{8, 7, -3}, {22, 17, 3}};
        for (float x : {42.0f, 32.0f, -22.0f, -34.0f, -46.0f}) mount(dd, {x, 9, 0}, 0, 1, 0);
        for (float x : {4.0f, -10.0f}) { mount(dd, {x, 10, 4.5f}, 1, 2, 1); mount(dd, {x, 10, -4.5f}, 1, 2, -1); }
        mount(dd, {16, 11, 4}, 2, 1, 1); mount(dd, {16, 11, -4}, 2, 1, -1);
        ships.push_back(dd);
    }
}

// ---------------- contacts ----------------
float World::waterHeight(V3) const { return 0; }

ContactQuery World::contact(V3 p) const {
    ContactQuery q;
    for (const Ship& s : ships) {
        const V3 d = p - s.pos;
        if (d.x * d.x + d.z * d.z > (s.length * 0.6f) * (s.length * 0.6f) || p.y > s.deckY + 30) continue;
        const V3 l = s.toLocal(p);
        if (l.x > s.island.lo.x && l.x < s.island.hi.x && l.z > s.island.lo.z && l.z < s.island.hi.z && l.y > s.island.lo.y && l.y < s.island.hi.y) {
            q.kind = ContactQuery::Obstacle; q.depth = 1; return q;
        }
        const bool overDeck = l.x > s.deckAft && l.x < s.deckFwd && std::fabs(l.z) < s.deckHalfW;
        if (overDeck && l.y < s.deckY && l.y > s.deckY - 3.0f) {
            for (const DeckHole& h : s.holes)
                if (h.repair < 1 && (l.x - h.x) * (l.x - h.x) + (l.z - h.z) * (l.z - h.z) < h.r * h.r * (1 - h.repair)) { q.kind = ContactQuery::Obstacle; q.depth = 1; return q; }
            q.kind = ContactQuery::Deck; q.depth = s.deckY - l.y; q.normal = s.rot().rotate({0, 1, 0});
            q.surfaceVel = s.velAt(p); q.carrier = s.id;
            return q;
        }
        if (s.carrier && s.barrierUp && std::fabs(l.x - s.barrierX) < 0.6f && l.y < s.deckY + 1.4f && l.y > s.deckY && std::fabs(l.z) < 13) {
            q.kind = ContactQuery::Obstacle; q.depth = 1; return q;
        }
        // hull (tapered at the bow)
        const float half = s.length * 0.48f;
        if (l.x > -half && l.x < half && l.y > -s.draft && l.y < s.deckY - 0.5f) {
            const float taper = l.x > half * 0.55f ? 1.0f - (l.x - half * 0.55f) / (half * 0.45f) * 0.85f : 1.0f;
            if (std::fabs(l.z) < s.beam * 0.5f * taper) { q.kind = ContactQuery::Obstacle; q.depth = 1; return q; }
        }
    }
    if (p.y < waterHeight(p)) { q.kind = ContactQuery::Water; q.depth = waterHeight(p) - p.y; }
    return q;
}

V3 World::hookForce(Aircraft& a, V3 hw, V3 hv, float dt) {
    (void)dt;
    Ship& s = carrierShip();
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
    if (!a.alive() || a.pilot.dead || a.pilot.bailedOut) return true;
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
        if (ai[i] && (int(i) != player || playerAutopilot) && a.controllable()) aiThink(*this, *ai[i], dt);
        if (!a.controllable() && a.alive()) { a.ctl.fire = false; if (a.pilot.dead || a.pilot.bailedOut) { a.ctl.pitch *= 0.99f; } }
        a.step(dt, *this);
        if (a.alive()) { fireGuns(a, dt); rearGunner(a, dt); }
        if (a.ctl.release && a.bombAboard && a.status == Status::Flying) {
            a.bombAboard = false; a.ctl.release = false;
            Bomb b; b.pos = a.toWorld(center(a.def->parts[P_BOMB].box)) + a.up() * -0.3f; b.vel = a.vel + a.up() * -1.5f; b.kg = a.def->bombKg; b.owner = a.id;
            bombs.push_back(b); stats.bombsDropped++;
        }
        handleEvents(a);
    }
    stepBullets(dt);
    stepBombs(dt);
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
    int best = -1; float bd = 650;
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
    const AmmoDef& am = ammoDef(A_77_BALL);
    const V3 gun = a.toWorld(a.def->gunnerPos);
    const V3 rel = t.pos - gun;
    const float tf = len(rel) / am.mv;
    V3 aim = rel + (t.vel - a.vel) * tf + V3{0, 0.5f * kG * tf * tf, 0};
    const float spread = 0.014f * (0.4f + a.parts[P_GUNNER].health) + 0.02f * std::fabs(a.gLoad - 1) * 0.3f;
    V3 dir = norm(norm(aim) + V3{a.rng.normal(), a.rng.normal(), a.rng.normal()} * spread);
    Projectile p; p.kind = (a.gunnerAmmo % 3 == 0) ? A_77_TR : A_77_BALL;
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
            if (p.proximity > 0 && miss < p.proximity && a.side != Nation::USN) {   // VT fuze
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
        // ships and sea
        if (p.pos.y < 45) {
            ContactQuery c = contact(p.pos);
            if (c.kind == ContactQuery::Water) {
                p.alive = false;
                if (rng.chance(0.35f)) spawnFx(FxKind::Splash, {p.pos.x, 0, p.pos.z}, {}, 1.2f, am.caliberMM > 15 ? 2.0f : 1.0f);
                if (am.heKg > 0.03f) flakBurst({p.pos.x, 0.5f, p.pos.z}, am.heKg, p.owner);
            } else if (c.kind != ContactQuery::None) {
                p.alive = false; spawnFx(FxKind::HitSpark, p.prev, {}, 0.2f, 0.8f);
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
    s.integrity -= (s.carrier ? 0.085f : 0.35f) * kg / 250.0f;
    if (s.carrier) {
        s.holes.push_back({l.x, l.z, 4.5f + 1.5f * kg / 250.0f, 0});
        s.fires.push_back({{l.x, s.deckY, l.z}, 0.8f});
        if (rng.chance(0.5f)) s.fires.push_back({{l.x + rng.range(-20, 20), s.deckY, clampf(l.z + rng.range(-8, 8), -14, 14)}, 0.5f});   // hangar fire venting
        if (rng.chance(0.15f)) { s.targetSpeed = std::max(8 * kKnot, s.targetSpeed - 6 * kKnot); say(s.name + ": hit in the engineering spaces, speed reduced", Msg::Bad); }
    }
    for (AAMount& m : s.aa) if (len(m.local - l) < 18.0f) m.health = 0;
    // anything parked nearby is wrecked
    for (auto& ap : aircraft) {
        Aircraft& a = *ap;
        if (a.status == Status::Flying || !a.alive()) continue;
        if (len(a.pos - at) < 18.0f) { a.applyBlast(at, 120.0f, 20.0f, owner, time); }
    }
    char buf[160];
    std::snprintf(buf, sizeof buf, "%s: BOMB HIT %s, frame %d", s.name.c_str(), s.carrier ? "on the flight deck" : "amidships", int(l.x / 1.2f + 110));
    say(buf, Msg::Bad);
    if (s.carrier && !s.deckUsable()) say("Flight deck holed aft: cannot recover aircraft until it is patched", Msg::Warn);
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
        if (b.pos.y <= 0) {
            b.alive = false;
            spawnFx(FxKind::BigSplash, {b.pos.x, 0, b.pos.z}, {}, 4.0f, 18.0f);
            for (Ship& s : ships) {
                const V3 l = s.toLocal(b.pos);
                if (std::fabs(l.x) < s.length * 0.55f && std::fabs(l.z) < s.beam * 0.5f + 25) {
                    s.nearMisses++; s.integrity -= s.carrier ? 0.02f : 0.08f;
                    say(s.name + ": near miss " + (l.z > 0 ? "to starboard" : "to port"), Msg::Warn);
                }
            }
        }
        (void)prev;
    }
    bombs.erase(std::remove_if(bombs.begin(), bombs.end(), [](const Bomb& b) { return !b.alive; }), bombs.end());
}

// ---------------- ships and their guns ----------------
void World::stepShips(float dt) {
    for (Ship& s : ships) {
        s.phase += dt;
        s.pitch = 0.35f * kDeg * std::sin(2 * kPi * s.phase / 8.5f);
        s.roll = 0.6f * kDeg * std::sin(2 * kPi * s.phase / 11.0f + 1.0f) + (s.integrity < 0.6f ? (0.6f - s.integrity) * 0.12f : 0);
        s.heave = 0.25f * std::sin(2 * kPi * s.phase / 7.0f);
        if (s.integrity < 0.5f) s.targetSpeed = std::min(s.targetSpeed, 12 * kKnot);
        if (s.integrity <= 0.12f && !s.sinking) { s.sinking = true; s.targetSpeed = 0; say(s.name + " is dead in the water and settling", Msg::Bad); }
        s.speed = approach(s.speed, s.targetSpeed, 0.08f * dt);
        s.pos += s.forward() * (s.speed * dt);
        s.pos.y = s.heave - (s.sinking ? std::min(20.0f, (0.12f - s.integrity) * 40.0f + 2.0f) : 0);
        for (ShipFire& f : s.fires) f.intensity -= dt * (f.intensity > 0.9f ? -0.002f : 0.006f);   // damage control parties
        s.fires.erase(std::remove_if(s.fires.begin(), s.fires.end(), [](const ShipFire& f) { return f.intensity <= 0; }), s.fires.end());
        for (DeckHole& h : s.holes) h.repair = std::min(1.0f, h.repair + dt / 200.0f);   // plating over the hole
        stepAA(s, dt);
    }
}

void World::stepAA(Ship& s, float dt) {
    struct Spec { int ammo; float rate, range, sigma, life; };
    static const Spec spec[3] = {{A_5IN_VT, 0.25f, 8500, 0.010f, 14.0f}, {A_BOFORS, 2.0f, 3600, 0.011f, 4.5f}, {A_OERLIKON, 7.5f, 1900, 0.013f, 3.0f}};
    const Quat sr = s.rot();
    for (AAMount& m : s.aa) {
        if (m.health <= 0) continue;
        m.cooldown -= dt;
        const V3 mp = s.pos + sr.rotate(m.local);
        const Spec& sp = spec[m.kind];
        // keep the target while it stays in range, otherwise take the nearest raider
        auto valid = [&](int id) {
            if (id < 0) return false;
            const Aircraft& t = ac(id);
            if (t.side != Nation::IJN || !t.alive() || t.status != Status::Flying || t.pos.y < 25 || doomed(t)) return false;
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
        for (int it = 0; it < 3; ++it) { rel = t.pos + (t.vel - s.velocity()) * tf - mp; tf = len(rel) / (am.mv * std::max(0.45f, 1.0f - len(rel) * am.dragK * 0.6f)); }
        V3 aim = rel + V3{0, 0.5f * kG * tf * tf, 0};
        const float sig = sp.sigma * (1.0f + 2.5f * std::exp(-m.trackTime / 4.0f)) * (1.0f + len(t.vel) / 200.0f);
        V3 dir = norm(norm(aim) + V3{rng.normal(), rng.normal(), rng.normal()} * sig);
        Projectile p; p.kind = uint8_t(sp.ammo); p.vel = s.velocity() + dir * am.mv; p.pos = p.prev = mp + dir * 3.0f;
        p.owner = -100 - s.id; p.side = Nation::USN;
        p.maxAge = m.kind == 0 ? tf + rng.range(0.1f, 0.6f) : sp.life;
        if (m.kind == 0) p.proximity = 21.0f;
        bullets.push_back(p);
        if (m.kind == 0) spawnFx(FxKind::MuzzleFlash, mp + dir * 4.0f, s.velocity(), 0.15f, 4.0f);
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
            const bool water = a.pos.y < 5;
            // into a ship: burning fuel, and the bomb if it still has one
            for (Ship& sh : ships) {
                const V3 l = sh.toLocal(a.pos);
                if (std::fabs(l.x) < sh.length * 0.55f && std::fabs(l.z) < sh.beam && l.y > -2 && l.y < sh.deckY + 25) {
                    say(a.callsign + " crashed into " + sh.name, a.side == Nation::IJN ? Msg::Bad : Msg::Bad);
                    bombHit(sh, a.pos, a.bombAboard ? a.def->bombKg + 60 : 60.0f, a.id);
                    a.bombAboard = false;
                    break;
                }
            }
            spawnFx(water ? FxKind::BigSplash : FxKind::Fireball, a.pos, {}, water ? 4.0f : 3.0f, water ? 14.0f : 12.0f);
            if (!water) spawnFx(FxKind::Explosion, a.pos, {}, 1.0f, 8.0f);
            if (isPlayer) { say(std::string("You crashed: ") + e.text, Msg::Bad); stats.crashes++; }
            else if (a.side == Nation::USN) say(a.callsign + " went in (" + e.text + ")", Msg::Bad);
            break;
        }
        case EvKind::Ditch:
            spawnFx(FxKind::BigSplash, a.pos, {}, 3.0f, 9.0f);
            say(isPlayer ? std::string("You ditched. A destroyer is coming for you.") : a.callsign + " ditched", isPlayer ? Msg::Warn : Msg::Info);
            chutes.push_back({a.pos + V3{0, 0.5f, 0}, {}, 100, a.side, true, a.id});   // the pilot in the water, raft out
            break;
        case EvKind::BailOut:
            chutes.push_back({a.toWorld(a.def->eye) + a.up() * 1.5f, a.vel * 0.35f + a.up() * 6.0f, 0, a.side, false, a.id});
            say(isPlayer ? std::string("You bailed out") : a.callsign + " bailed out", a.side == Nation::USN ? Msg::Warn : Msg::Good);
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
        stats.losses[int(a.side)]++;
        const bool credited = a.lastAttacker >= 0 && time - a.lastHitTime < 60 && a.lastAttacker < int(aircraft.size());
        if (credited) {
            Aircraft& k = ac(a.lastAttacker);
            if (k.side != a.side) { k.kills++; stats.kills[int(k.side)]++; }
            const std::string who = k.id == player ? std::string("you") : k.callsign;
            if (a.side == Nation::IJN) say("Splash one " + std::string(typeName(a)) + "! (" + who + ")", Msg::Good);
            else if (a.id == player) say("You've been shot down by a " + std::string(typeName(k)), Msg::Bad);
            else say(a.callsign + "'s Hellcat is going down", Msg::Bad);
        } else if (a.lastAttacker <= -100 && time - a.lastHitTime < 60) {
            if (a.side == Nation::IJN) say(std::string("Ship's AA splashes a ") + typeName(a) + "!", Msg::Good);
            else say(a.callsign + " hit by our own flak!", Msg::Bad);
        } else if (a.side == Nation::IJN) say(std::string("A ") + typeName(a) + " goes in", Msg::Good);
    }
}

// ---------------- Landing Signal Officer ----------------
void World::stepLso(float dt) {
    Aircraft* a = playerAc();
    if (!a || ships.empty()) { lso.active = false; return; }
    Ship& s = carrierShip();
    const V3 l = s.toLocal(a->toWorld(a->def->hookPoint));
    const float dist = s.deckAft - l.x;   // metres behind the ramp
    const Euler e = toEuler(a->rot);
    const float hdg = wrapPi(e.heading - s.heading);
    const bool inGroove = a->status == Status::Flying && dist > -5 && dist < 1300 && std::fabs(l.z) < 250 && std::fabs(hdg) < 60 * kDeg &&
                          l.y - s.deckY < 220 && a->gearPos > 0.9f && a->hookPos > 0.9f;
    if (!inGroove) {
        if (lso.active && !lso.passOver) {
            // left the groove: either trapped, boltered, or waved off
            if (a->trappedWire >= 0) {
                lso.grade = lso.cutGiven ? (lso.bigFaults ? "FAIR" : lso.faults > 6 ? "FAIR" : "OK") : "NO GRADE (no cut)";
                if (lso.bigFaults > 2) lso.grade = "NO GRADE";
                lso.lastGrade = lso.grade + ", " + std::to_string(a->trappedWire + 1) + " wire";
                say("LSO: " + lso.lastGrade, lso.grade == "OK" ? Msg::Good : Msg::Info);
            } else if (a->status == Status::Flying && dist < 0) {
                lso.lastGrade = lso.waveOffGiven ? "WAVE-OFF" : "BOLTER";
                if (!lso.waveOffGiven) { stats.bolters++; say("LSO: Bolter, bolter! Go around.", Msg::Warn); }
            }
            lso.passOver = true;
        }
        lso.active = dist > -5 && dist < 1300 && a->status == Status::Flying ? lso.active : false;
        if (!inGroove && (dist > 1300 || dist < -150)) { lso.active = false; lso.passOver = false; }
        lso.signal = Lso::None;
        return;
    }
    if (!lso.active) { lso = LsoState{}; lso.active = true; lso.lastGrade = ""; }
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
        say(!s.deckUsable() ? "LSO: Wave off! Foul deck!" : "LSO: Wave off, wave off!", Msg::Warn);
    } else if (dist < 22 && std::fabs(lso.heightErr) < 5 && std::fabs(lso.lineup) < 6) {
        sig = Lso::Cut; lso.cutGiven = true;
    }
    lso.signal = sig;
}

} // namespace pac
