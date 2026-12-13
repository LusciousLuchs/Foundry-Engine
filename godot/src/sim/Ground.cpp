// Islands (terrain, airfields, roads) and the ground war: garrisons, landing forces, trucks and tanks on the roads,
// AA emplacements, buildings, and what bullets, bombs and shells do to all of them.
#include "World.hpp"
#include <cstdlib>
#include <cstdio>
#include "AI.hpp"

namespace pac {

// ---------------- unit data ----------------
// Sizes are the real vehicles' (length, width, height); speeds are road speeds as driven on island tracks.
const UnitDef& unitDef(UnitType t) {
    using N = Nation;
    static const UnitDef d[] = {
        // type                    side    key            name                         halfL  halfW  hgt    armor hp    speed weapon       range  rof    aa  brl  inf    veh    struct
        {UnitType::Marine,      N::USN, "marine",      "Marine rifleman",            0.30f, 0.25f, 1.75f, 0,    1.0f, 1.4f, A_30_BALL,  450,  0.08f, -1, 0, true,  false, false},
        {UnitType::IJASoldier,  N::IJN, "ija",         "Japanese infantryman",       0.30f, 0.25f, 1.62f, 0,    1.0f, 1.3f, A_77_BALL,  450,  0.08f, -1, 0, true,  false, false},
        {UnitType::TruckCCKW,   N::USN, "cckw",        "GMC CCKW 2\xC2\xBD-ton truck",  3.45f, 1.12f, 2.80f, 0,    1.0f, 9.0f, -1,         0,    0,     -1, 0, false, true,  false},
        {UnitType::TruckType94, N::IJN, "type94",      "Isuzu Type 94 truck",        2.70f, 0.95f, 2.40f, 0,    0.9f, 8.0f, -1,         0,    0,     -1, 0, false, true,  false},
        {UnitType::TankM4A2,    N::USN, "m4a2",        "M4A2 Sherman tank",          2.96f, 1.31f, 2.74f, 30,   2.5f, 5.5f, A_75_HE,    1200, 0.12f, 5,  1, false, true,  false},
        {UnitType::TankHaGo,    N::IJN, "hago",        "Type 95 Ha-Go tank",         2.19f, 1.03f, 2.13f, 12,   1.4f, 6.0f, A_37_HE,    800,  0.15f, -1, 0, false, true,  false},
        {UnitType::AABofors,    N::USN, "aa_bofors",   "40 mm Bofors gun",           2.50f, 2.00f, 2.20f, 0,    1.0f, 0,    -1,         0,    0,     1,  1, false, false, false},
        {UnitType::AAM45,       N::USN, "aa_m45",      "M45 quad .50 mount",         1.50f, 1.10f, 1.60f, 0,    0.8f, 0,    -1,         0,    0,     5,  4, false, false, false},
        {UnitType::AA90mm,      N::USN, "aa_90mm",     "90 mm M1 gun",               3.00f, 1.30f, 2.80f, 0,    1.2f, 0,    -1,         0,    0,     9,  1, false, false, false},
        {UnitType::AAType96,    N::IJN, "aa_type96",   "25 mm Type 96 triple mount", 1.60f, 1.60f, 1.80f, 0,    0.9f, 0,    -1,         0,    0,     4,  3, false, false, false},
        {UnitType::AAType89,    N::IJN, "aa_type89",   "12.7 cm Type 89 twin mount", 2.50f, 2.20f, 3.00f, 0,    1.4f, 0,    -1,         0,    0,     3,  2, false, false, false},
        {UnitType::Quonset,     N::USN, "quonset",     "Quonset hut",                7.30f, 3.05f, 4.30f, 0,    1.5f, 0,    -1,         0,    0,     -1, 0, false, false, true},
        {UnitType::Tent,        N::USN, "tent",        "pyramidal tent",             2.45f, 2.45f, 3.50f, 0,    0.3f, 0,    -1,         0,    0,     -1, 0, false, false, true},
        {UnitType::TowerUS,     N::USN, "tower_us",    "control tower",              2.00f, 2.00f, 12.0f, 0,    1.0f, 0,    -1,         0,    0,     -1, 0, false, false, true},
        {UnitType::HangarIJN,   N::IJN, "hangar_ijn",  "hangar",                     20.0f, 12.5f, 9.00f, 0,    5.0f, 0,    -1,         0,    0,     -1, 0, false, false, true},
        {UnitType::BarracksIJN, N::IJN, "barracks_ijn","barracks",                   15.0f, 4.00f, 5.00f, 0,    2.0f, 0,    -1,         0,    0,     -1, 0, false, false, true},
        {UnitType::BunkerIJN,   N::IJN, "bunker_ijn",  "coconut-log bunker",         3.00f, 2.50f, 2.00f, 60,   3.0f, 0,    A_77_BALL,  800,  0.8f,  -1, 0, false, false, true},
        {UnitType::FuelDump,    N::IJN, "fuel",        "fuel dump",                  5.00f, 5.00f, 1.80f, 0,    0.5f, 0,    -1,         0,    0,     -1, 0, false, false, true},
    };
    return d[int(t) < int(UnitType::COUNT) ? int(t) : 0];
}

// ---------------- noise ----------------
namespace {
uint32_t hash3(int x, int z, uint32_t seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float vnoise(float x, float z, uint32_t seed) {
    const int xi = int(std::floor(x)), zi = int(std::floor(z));
    const float fx = x - float(xi), fz = z - float(zi);
    auto v = [&](int a, int b) { return float(hash3(xi + a, zi + b, seed) & 0xFFFFFF) / float(0xFFFFFF); };
    const float u = fx * fx * (3 - 2 * fx), w = fz * fz * (3 - 2 * fz);
    return lerpf(lerpf(v(0, 0), v(1, 0), u), lerpf(v(0, 1), v(1, 1), u), w);
}
float fbm(float x, float z, uint32_t seed, int oct = 4) {
    float a = 0, amp = 0.5f, tot = 0;
    for (int i = 0; i < oct; ++i) { a += amp * vnoise(x, z, seed + uint32_t(i) * 101u); tot += amp; x *= 2.03f; z *= 2.03f; amp *= 0.5f; }
    return a / tot;
}
}  // namespace

// ---------------- island queries ----------------
int Island::index(float x, float z) const {
    if (!inside(x, z) || n == 0) return -1;
    const int ix = int(std::lround((x - (center.x - half)) / cell)), iz = int(std::lround((z - (center.z - half)) / cell));
    if (ix < 0 || iz < 0 || ix >= n || iz >= n) return -1;
    return iz * n + ix;
}
float Island::heightAt(float x, float z) const {
    if (!inside(x, z) || n == 0) return -50.0f;
    const float gx = clampf((x - (center.x - half)) / cell, 0, float(n - 1) - 1e-3f), gz = clampf((z - (center.z - half)) / cell, 0, float(n - 1) - 1e-3f);
    const int ix = int(gx), iz = int(gz);
    const float fx = gx - float(ix), fz = gz - float(iz);
    const float* r0 = &h[size_t(iz * n + ix)]; const float* r1 = r0 + n;
    return lerpf(lerpf(r0[0], r0[1], fx), lerpf(r1[0], r1[1], fx), fz);
}
Surface Island::surfaceAt(float x, float z) const { const int i = index(x, z); return i < 0 ? Surface::Water : Surface(surf[size_t(i)]); }
float Island::canopyAt(float x, float z) const { const int i = index(x, z); return i < 0 ? 0.0f : float(canopy[size_t(i)]); }
V3 Island::normalAt(float x, float z) const {
    const float e = cell * 0.5f;
    const float hx = heightAt(x + e, z) - heightAt(x - e, z), hz = heightAt(x, z + e) - heightAt(x, z - e);
    return norm(V3{-hx, 2 * e, -hz});
}

// ---------------- generation ----------------
// A volcanic island (a jungle ridge, a coastal plain, a fringing reef) or a low coral island (flat, palms). With an
// airfield: a coral runway on the plain into the trade wind, a parallel taxiway with revetments, and the camp.
void generateIsland(Island& isl, uint64_t seed, bool airfield) {
    const uint32_t sd = uint32_t(seed ^ (seed >> 32));
    isl.n = int(2 * isl.half / isl.cell) + 1;
    const int n = isl.n;
    isl.h.assign(size_t(n * n), 0); isl.surf.assign(size_t(n * n), 0); isl.canopy.assign(size_t(n * n), 0);
    const bool coral = isl.style == 1;
    const float R = isl.half * (coral ? 0.55f : 0.72f);
    const V3 C = isl.center;
    // the airfield frame: the runway along the wind (take-off toward +x), on the plain to one side of the ridge
    const V3 f{1, 0, 0}, r{0, 0, 1};
    const float side = (sd & 1) ? 1.0f : -1.0f;
    const V3 rwC = C + r * (-side * R * (coral ? 0.05f : 0.25f));
    const float rwL = coral ? 1100.0f : 1250.0f, rwElev = coral ? 3.0f : 5.0f;
    const V3 campC = rwC + r * (side * 380.0f);
    const V3 ridgeC = C + r * (side * R * 0.42f) + f * (R * 0.1f);
    auto flatW = [&](float x, float z) {   // 1 inside the airfield and camp area, falling off over 120 m
        if (!airfield) return 0.0f;
        const V3 p{x - rwC.x, 0, z - rwC.z};
        const float al = std::fabs(dot(p, f)) - (rwL * 0.5f + 90.0f);
        const float ac0 = dot(p, r) * side;
        const float acOut = std::max(-ac0 - 60.0f, ac0 - 540.0f);
        const float d = std::max(al, acOut);
        return 1.0f - smooth01(d / 120.0f);
    };
    for (int iz = 0; iz < n; ++iz)
        for (int ix = 0; ix < n; ++ix) {
            const float x = C.x - isl.half + float(ix) * isl.cell, z = C.z - isl.half + float(iz) * isl.cell;
            const float dx = x - C.x, dz = z - C.z;
            const float d = std::sqrt(dx * dx + dz * dz) / R + 0.24f * (fbm(x * 0.0006f, z * 0.0006f, sd) - 0.5f) + 0.08f * (fbm(x * 0.003f, z * 0.003f, sd + 7) - 0.5f);
            const float t = 1.0f - d;
            float hgt;
            if (t < -0.075f) hgt = std::max(-60.0f, -6.0f - 160.0f * (-t - 0.075f));
            else if (t < 0) hgt = t > -0.045f ? -0.9f - 0.6f * fbm(x * 0.01f, z * 0.01f, sd + 3) : lerpf(-1.2f, -6.0f, (-t - 0.045f) / 0.03f);
            else {
                hgt = 1.0f + (coral ? 2.5f : 4.0f) * smooth01(t / 0.06f);
                if (!coral) {
                    const float m = std::max(0.0f, 1.0f - len(V3{x - ridgeC.x, 0, z - ridgeC.z}) / (R * 0.68f));
                    hgt += std::pow(m, 1.6f) * 420.0f * (0.5f + 0.9f * fbm(x * 0.0014f, z * 0.0014f, sd + 11));
                    hgt += 22.0f * fbm(x * 0.004f, z * 0.004f, sd + 13) * smooth01(t / 0.18f);
                } else hgt += 1.5f * fbm(x * 0.006f, z * 0.006f, sd + 13);
                const float w = flatW(x, z);
                hgt = lerpf(hgt, rwElev, w);
            }
            isl.h[size_t(iz * n + ix)] = hgt;
        }
    // surfaces and trees
    for (int iz = 0; iz < n; ++iz)
        for (int ix = 0; ix < n; ++ix) {
            const size_t i = size_t(iz * n + ix);
            const float x = C.x - isl.half + float(ix) * isl.cell, z = C.z - isl.half + float(iz) * isl.cell;
            const float hgt = isl.h[i];
            Surface s; uint8_t can = 0;
            const float gx = ix > 0 && ix < n - 1 ? (isl.h[i + 1] - isl.h[i - 1]) / (2 * isl.cell) : 0;
            const float gz = iz > 0 && iz < n - 1 ? (isl.h[i + size_t(n)] - isl.h[i - size_t(n)]) / (2 * isl.cell) : 0;
            const float slope = std::sqrt(gx * gx + gz * gz);
            if (hgt <= -3.0f) s = Surface::Water;
            else if (hgt <= 0) s = Surface::Reef;
            else if (hgt < 2.4f) s = Surface::Sand;
            else if (slope > 0.75f || hgt > 330) s = Surface::Rock;
            else {
                const float g = fbm(x * 0.0025f, z * 0.0025f, sd + 21);
                s = coral ? Surface::Jungle : (g > 0.6f || (hgt < 30 && g > 0.52f) ? Surface::Grass : Surface::Jungle);
                if (s == Surface::Jungle) can = uint8_t(coral ? 16 + int(4 * vnoise(x * 0.05f, z * 0.05f, sd)) : 20 + int(10 * fbm(x * 0.01f, z * 0.01f, sd + 5)));
            }
            if (s == Surface::Sand && hgt > 1.4f && vnoise(x * 0.04f, z * 0.04f, sd + 9) > 0.45f) can = uint8_t(15 + int(4 * vnoise(x * 0.1f, z * 0.1f, sd)));   // palms along the beach
            if (airfield && flatW(x, z) > 0.4f) {
                const V3 p{x - rwC.x, 0, z - rwC.z};
                const float al = dot(p, f), ac = dot(p, r) * side;
                if (std::fabs(al) < rwL * 0.5f + 15 && std::fabs(ac) < 40) s = Surface::Runway;
                else if (ac > 60 && ac < 520) s = Surface::Camp;
                else s = Surface::Grass;
                can = 0;
            }
            isl.surf[i] = uint8_t(s); isl.canopy[i] = can;
        }
    // the airfield
    isl.camp = {campC.x, 0, campC.z};
    if (airfield) {
        Runway rw; rw.a = rwC - f * (rwL * 0.5f); rw.b = rwC + f * (rwL * 0.5f); rw.a.y = rw.b.y = rwElev; rw.halfWidth = 30; rw.heading = 0; rw.elev = rwElev;
        isl.runways.push_back(rw);
        // revetments along the taxiway (aircraft parked nose toward the runway), staggered both sides of it
        for (int k = 0; k < 14; ++k) {
            const float al = -rwL * 0.42f + float(k) * rwL * 0.84f / 13.0f;
            const float ac = (k % 2 ? 175.0f : 235.0f);
            const V3 p = rwC + f * al + r * (side * ac);
            isl.revetments.push_back({{p.x, rwElev, p.z}, std::atan2(-r.z * side, -r.x * side)});
        }
    }
    // the beach on the runway side, and the roads: beach - camp, and along the taxiway
    {
        V3 p = rwC;
        for (int k = 0; k < 400; ++k) { const V3 q = p - r * (side * 20.0f); if (isl.heightAt(q.x, q.z) < 0.6f) break; p = q; }
        isl.beach = {p.x, std::max(0.5f, isl.heightAt(p.x, p.z)), p.z};
        isl.beachHeading = std::atan2(r.z * side, r.x * side);
        std::vector<V3> road;
        const V3 b0 = p + r * (side * 40.0f) + f * 300.0f;
        for (int k = 0; k <= 12; ++k) {
            const float u = float(k) / 12.0f;
            V3 q = lerp(b0, campC + f * 200.0f, u) + f * (std::sin(u * 3.0f) * 80.0f);
            q.y = isl.heightAt(q.x, q.z);
            road.push_back(q);
        }
        isl.roads.push_back(road);
        if (airfield) {
            std::vector<V3> loop;
            for (int k = 0; k <= 10; ++k) { V3 q = rwC + f * (-rwL * 0.5f + rwL * float(k) / 10.0f) + r * (side * 120.0f); q.y = rwElev; loop.push_back(q); }
            for (int k = 0; k <= 6; ++k) { V3 q = campC + f * (rwL * 0.5f - rwL * float(k) / 6.0f) + r * (side * 110.0f); q.y = rwElev; loop.push_back(q); }
            loop.push_back(loop.front());
            isl.roads.push_back(loop);
        }
        for (const auto& rd : isl.roads)
            for (size_t k = 0; k + 1 < rd.size(); ++k)
                for (float u = 0; u <= 1; u += 0.1f) {
                    const V3 q = lerp(rd[k], rd[k + 1], u);
                    const int i = isl.index(q.x, q.z);
                    if (i >= 0 && isl.h[size_t(i)] > 0 && Surface(isl.surf[size_t(i)]) != Surface::Runway) { isl.surf[size_t(i)] = uint8_t(Surface::Road); isl.canopy[size_t(i)] = 0; }
                }
    }
}

int World::addIsland(const std::string& name, Nation owner, V3 center, float half, uint64_t seed, bool airfield, int style) {
    Island isl;
    isl.id = int(islands.size()); isl.name = name; isl.owner = owner; isl.center = {center.x, 0, center.z}; isl.half = half; isl.style = style;
    isl.cell = 25;
    generateIsland(isl, seed, airfield);
    islands.push_back(std::move(isl));
    return int(islands.size()) - 1;
}

int World::addUnit(UnitType t, V3 pos, float heading, int island) {
    GroundUnit u;
    u.id = int(units.size()); u.type = t; u.side = unitDef(t).side; u.island = island;
    u.pos = {pos.x, std::max(0.3f, groundHeight(pos.x, pos.z)), pos.z}; u.heading = heading; u.turret = 0;
    u.health = 1; u.cooldown = rng.range(0, 3); u.anim = rng.range(0, 6);
    const UnitDef& d = u.def();
    if (d.aaKind >= 0) {
        AAMount m; m.local = {0, d.height * 0.7f, 0}; m.kind = d.aaKind; m.barrels = d.aaBarrels; m.side = 0; m.cooldown = rng.range(0, 2);
        unitAA.push_back(m); u.hasAA = true; u.aaIndex = int(unitAA.size()) - 1;
    }
    units.push_back(std::move(u));
    return int(units.size()) - 1;
}

int World::unitAlive(UnitType t, Nation side) const {
    int c = 0;
    for (const GroundUnit& u : units) if (u.type == t && u.side == side && !u.dead) ++c;
    return c;
}

// A squad: a leader on the path, the rest in a loose wedge behind.
static void squad(World& w, UnitType t, V3 at, float heading, int island, int size, const std::vector<V3>& path, bool loop) {
    const int lead = w.addUnit(t, at, heading, island);
    w.units[size_t(lead)].path = path; w.units[size_t(lead)].loop = loop;
    for (int k = 1; k < size; ++k) {
        const float row = float((k + 1) / 2), sideZ = (k % 2 ? -1.0f : 1.0f) * (4.0f * row + w.rng.range(-1, 1));
        const V3 off{-5.0f * row + w.rng.range(-1.5f, 1.5f), 0, sideZ};
        const float c = std::cos(heading), s = std::sin(heading);
        const V3 wp = at + V3{off.x * c - off.z * s, 0, off.x * s + off.z * c};
        const int id = w.addUnit(t, wp, heading, island);
        w.units[size_t(id)].leader = lead; w.units[size_t(id)].formation = off;
    }
}

// The island's garrison: AA around the airfield, aircraft in the revetments, buildings in the camp, trucks on the
// roads, tanks, and infantry in the camp and dug in behind the beach.
void World::garrison(int il, uint64_t seed, int infantry, int trucks, int tanks, int parked, bool aa) {
    Island& isl = islands[size_t(il)];
    Rng r(seed);
    const bool us = isl.owner == Nation::USN;
    const V3 f{1, 0, 0};
    const V3 rr{0, 0, 1};
    const V3 campC = isl.camp;
    const float side = isl.runways.empty() ? 1.0f : (dot(campC - (isl.runways[0].a + isl.runways[0].b) * 0.5f, rr) > 0 ? 1.0f : -1.0f);
    // buildings
    if (us) {
        for (int k = 0; k < 4; ++k) addUnit(UnitType::Quonset, campC + f * (-180.0f + 70.0f * float(k)) + rr * (side * 60.0f), 0, il);
        for (int k = 0; k < 10; ++k) addUnit(UnitType::Tent, campC + f * (-150.0f + 32.0f * float(k)) + rr * (side * (120.0f + 18.0f * float(k % 2))), 0, il);
        addUnit(UnitType::TowerUS, campC + f * 120.0f + rr * (side * -40.0f), 0, il);
        for (int k = 0; k < 2; ++k) { const int id = addUnit(UnitType::FuelDump, campC + f * (200.0f + 40.0f * float(k)) + rr * (side * 80.0f), 0, il); units[size_t(id)].side = Nation::USN; }
    } else {
        for (int k = 0; k < 2; ++k) addUnit(UnitType::HangarIJN, campC + f * (-140.0f + 120.0f * float(k)) + rr * (side * -10.0f), 0, il);
        for (int k = 0; k < 3; ++k) addUnit(UnitType::BarracksIJN, campC + f * (-120.0f + 70.0f * float(k)) + rr * (side * 90.0f), 0, il);
        for (int k = 0; k < 2; ++k) addUnit(UnitType::FuelDump, campC + f * (160.0f + 40.0f * float(k)) + rr * (side * 70.0f), 0, il);
    }
    // AA: Bofors, quad .50s and 90mm round a US field; 25mm triples and 12.7cm twins round a Japanese one
    if (aa && !isl.runways.empty()) {
        const Runway& rw = isl.runways[0];
        const V3 ends[6] = {rw.a + rr * 80.0f, rw.a - rr * 80.0f, rw.b + rr * 80.0f, rw.b - rr * 80.0f, campC + f * 260.0f, campC - f * 260.0f};
        for (int k = 0; k < 6; ++k) addUnit(us ? (k < 3 ? UnitType::AABofors : UnitType::AAM45) : UnitType::AAType96, ends[k], 0, il);
        for (int k = 0; k < 2; ++k) addUnit(us ? UnitType::AA90mm : UnitType::AAType89, campC + rr * (side * 260.0f) + f * (k ? 150.0f : -150.0f), 0, il);
        addUnit(us ? UnitType::AAM45 : UnitType::AAType96, isl.beach + rr * (side * 120.0f), 0, il);
    }
    // aircraft in the revetments
    for (int k = 0; k < parked && k < int(isl.revetments.size()); ++k) {
        const Revetment& rv = isl.revetments[size_t(k)];
        const Type t = us ? (k % 3 == 2 ? Type::SBD : Type::F4U) : (k % 3 == 2 ? Type::B5N : Type::A6M);
        const int id = spawn(t, isl.owner, us ? "parked" : "parked");
        Aircraft& a = ac(id);
        a.placeOnDeck({rv.pos.x, groundHeight(rv.pos.x, rv.pos.z), rv.pos.z}, rv.heading, {});
        a.parked = true; a.eng.running = false; a.eng.rpm = 0; a.ctl.throttle = 0; a.bombAboard = false;
        a.pilot.dead = false;
    }
    // trucks on the airfield loop road and the beach road; tanks by the camp
    for (int k = 0; k < trucks && !isl.roads.empty(); ++k) {
        const auto& road = isl.roads[size_t(k % int(isl.roads.size()))];
        const size_t at = size_t(r.uniform() * float(road.size() - 1));
        const int id = addUnit(us ? UnitType::TruckCCKW : UnitType::TruckType94, road[at], 0, il);
        GroundUnit& u = units[size_t(id)];
        u.path = road; u.pathIdx = int((at + 1) % road.size()); u.loop = true;
        if (k % int(isl.roads.size()) == 0) { u.path.insert(u.path.end(), road.rbegin() + 1, road.rend()); }   // out and back on the beach road
    }
    for (int k = 0; k < tanks; ++k) addUnit(us ? UnitType::TankM4A2 : UnitType::TankHaGo, campC + f * (-60.0f + 25.0f * float(k)) + rr * (side * -70.0f), 0, il);
    // infantry: a third in the camp, the rest dug in behind the beach (with bunkers on a Japanese island)
    const int squads = std::max(1, infantry / 8);
    const float inland = isl.beachHeading;
    const V3 inl{std::cos(inland), 0, std::sin(inland)}, along{-inl.z, 0, inl.x};
    for (int q = 0; q < squads; ++q) {
        const bool camp = q % 3 == 0;
        const V3 at = camp ? campC + f * r.range(-200, 200) + rr * (side * r.range(150, 260))
                           : isl.beach + inl * r.range(90, 160) + along * r.range(-420, 420);
        std::vector<V3> path;
        if (camp) for (int k = 0; k < 4; ++k) path.push_back(campC + f * r.range(-250, 250) + rr * (side * r.range(100, 300)));
        squad(*this, us ? UnitType::Marine : UnitType::IJASoldier, at, inland + kPi, il, 8, path, true);
    }
    if (!us) for (int k = 0; k < 6; ++k) addUnit(UnitType::BunkerIJN, isl.beach + inl * r.range(60, 110) + along * (-450.0f + 180.0f * float(k)), inland + kPi, il);
}

// A landing force coming ashore over the beach and pushing inland toward the airfield.
void World::landingForce(int il, Nation side, uint64_t seed, int infantry, int tanks, int trucks) {
    Island& isl = islands[size_t(il)];
    Rng r(seed);
    const bool us = side == Nation::USN;
    const V3 inl{std::cos(isl.beachHeading), 0, std::sin(isl.beachHeading)}, along{-inl.z, 0, inl.x};
    const V3 goal = isl.camp;
    const int squads = std::max(1, infantry / 8);
    for (int q = 0; q < squads; ++q) {
        const V3 at = isl.beach + inl * r.range(5, 40) + along * r.range(-480, 480);
        std::vector<V3> path;
        for (int k = 1; k <= 4; ++k) path.push_back(lerp(at, goal + along * r.range(-200, 200), float(k) / 4.0f));
        squad(*this, us ? UnitType::Marine : UnitType::IJASoldier, at, isl.beachHeading, il, 8, path, false);
    }
    for (int k = 0; k < tanks; ++k) {
        const V3 at = isl.beach + inl * 20.0f + along * (-300.0f + 600.0f * float(k) / std::max(1, tanks - 1));
        const int id = addUnit(us ? UnitType::TankM4A2 : UnitType::TankHaGo, at, isl.beachHeading, il);
        units[size_t(id)].path = {at + inl * 400.0f, lerp(at, goal, 0.6f), goal};
    }
    for (int k = 0; k < trucks; ++k) {
        const V3 at = isl.beach + inl * 10.0f + along * r.range(-200, 200);
        const int id = addUnit(us ? UnitType::TruckCCKW : UnitType::TruckType94, at, isl.beachHeading, il);
        units[size_t(id)].path = {at + inl * 150.0f, at + inl * 150.0f + along * 200.0f, at + inl * 20.0f + along * 200.0f, at};
        units[size_t(id)].loop = true;
    }
}

// ---------------- the ground war ----------------
void World::buildUnitGrid() {
    unitGrid.assign(4096, -1);
    unitNext.assign(units.size(), -1);
    for (size_t i = 0; i < units.size(); ++i) {
        const GroundUnit& u = units[i];
        const int cx = int(std::floor(u.pos.x / 16.0f)), cz = int(std::floor(u.pos.z / 16.0f));
        const uint32_t h = (uint32_t(cx) * 73856093u ^ uint32_t(cz) * 19349663u) & 4095u;
        unitNext[i] = unitGrid[h]; unitGrid[h] = int(i);
    }
    // the big ones (hangars, barracks) span cells: enter them in their neighbours too is not needed for bullets
    // at 16 m cells with a 3x3 search, except for hangars, which are tested against the box directly below
}

void World::stepUnits(float dt) {
    if (units.empty()) return;
    buildUnitGrid();
    for (GroundUnit& u : units) {
        const UnitDef& d = u.def();
        if (u.dead) {
            u.deadTime += dt;
            if (u.burn > 0) {
                u.burn -= dt;
                if (rng.chance(dt * (d.structure ? 3.0f : 2.0f))) spawnFx(FxKind::Smoke, u.pos + V3{rng.range(-d.halfL, d.halfL) * 0.5f, d.height * 0.6f, rng.range(-d.halfW, d.halfW) * 0.5f}, wind * 0.3f + V3{0, 3, 0}, 9.0f, 4.0f + d.halfL);
                if (rng.chance(dt * 1.2f)) spawnFx(FxKind::Fireball, u.pos + V3{0, d.height * 0.4f, 0}, V3{0, 2, 0}, 0.9f, 1.5f + d.halfW);
            }
            continue;
        }
        u.cooldown -= dt; u.stateTimer -= dt;
        if (u.hasAA) {
            AAMount& m = unitAA[size_t(u.aaIndex)];
            m.health = u.health;
            const float c = std::cos(u.heading), s = std::sin(u.heading);
            stepAA(&m, 1, u.pos, Quat::axisAngle({0, 1, 0}, -u.heading), {}, u.side, -10000 - u.id, dt);
            (void)c; (void)s;
        }
        if (d.structure && d.weapon < 0) continue;
        // air threat: low enemy aircraft coming at them, or bombs and bullets landing close: troops go flat
        bool airThreat = false;
        for (auto& ap : aircraft) {
            const Aircraft& a = *ap;
            if (a.side == u.side || a.status != Status::Flying || !a.alive()) continue;
            const V3 rel = u.pos - a.pos;
            const float dd = len(rel);
            if (dd < 900 && heightAbove(a.pos) < 450 && dot(rel, a.vel) > 0.6f * dd * len(a.vel)) { airThreat = true; break; }
        }
        if (d.infantry) {
            if (airThreat && u.state != UnitState::Prone && rng.chance(dt * 2.0f)) { u.state = UnitState::Prone; u.stateTimer = rng.range(4, 9); }
            if (u.state == UnitState::Prone && u.stateTimer <= 0) u.state = UnitState::Idle;
        }
        // movement: the squad leader along the path, the others on him
        V3 goal = u.pos; bool moving = false; float spd = d.speed;
        if (u.leader >= 0 && !units[size_t(u.leader)].dead) {
            const GroundUnit& l = units[size_t(u.leader)];
            const float c = std::cos(l.heading), s = std::sin(l.heading);
            goal = l.pos + V3{u.formation.x * c - u.formation.z * s, 0, u.formation.x * s + u.formation.z * c};
            moving = len(V3{goal.x - u.pos.x, 0, goal.z - u.pos.z}) > 1.5f;
            spd = d.speed * (len(goal - u.pos) > 8 ? 2.2f : 1.1f);
        } else if (!u.path.empty() && u.pathIdx < int(u.path.size())) {
            goal = u.path[size_t(u.pathIdx)];
            if (len(V3{goal.x - u.pos.x, 0, goal.z - u.pos.z}) < (d.infantry ? 3.0f : 6.0f)) {
                ++u.pathIdx;
                if (u.pathIdx >= int(u.path.size())) { if (u.loop) u.pathIdx = 0; }
                if (u.pathIdx < int(u.path.size())) goal = u.path[size_t(u.pathIdx)];
            }
            moving = u.pathIdx < int(u.path.size());
        } else if (u.leader >= 0) u.leader = -1;   // the leader is down: this one stops where he is
        // stop to fight: an enemy within range
        u.retarget -= dt;
        if (u.target >= 0 && (units[size_t(u.target)].dead || len(units[size_t(u.target)].pos - u.pos) > d.weaponRange)) u.target = -1;
        if (d.weapon >= 0 && u.retarget <= 0) {
            u.retarget = rng.range(0.8f, 1.4f);
            u.target = -1; float bd = d.weaponRange;
            for (const GroundUnit& o : units) {
                if (o.side == u.side || o.dead) continue;
                if (d.infantry && o.def().armorMm > 20) continue;   // rifles don't shoot at tanks
                const float dd = len(o.pos - u.pos);
                if (dd < bd) { bd = dd; u.target = o.id; }
            }
        }
        const bool fighting = u.target >= 0;
        if (u.state == UnitState::Prone || (fighting && (d.infantry || u.type == UnitType::TankM4A2 || u.type == UnitType::TankHaGo) && rng.chance(0.995f))) moving = moving && !fighting && u.state != UnitState::Prone;
        if (airThreat && d.vehicle && !d.armorMm) spd *= 1.3f;   // trucks put their foot down
        if (moving && d.speed > 0) {
            const V3 to{goal.x - u.pos.x, 0, goal.z - u.pos.z};
            const float want = std::atan2(to.z, to.x);
            const float turn = (d.infantry ? 4.0f : 0.6f) * dt;
            u.heading = wrapPi(u.heading + clampf(wrapPi(want - u.heading), -turn, turn));
            const float slope = std::max(0.3f, 1.0f - std::fabs(wrapPi(want - u.heading)));
            u.speed = approach(u.speed, spd * slope, (d.infantry ? 3.0f : 1.5f) * dt);
        } else u.speed = approach(u.speed, 0, 4.0f * dt);
        u.pos += V3{std::cos(u.heading), 0, std::sin(u.heading)} * (u.speed * dt);
        const float gh = groundHeight(u.pos.x, u.pos.z);
        if (gh < 0.2f && d.speed > 0) { u.pos -= V3{std::cos(u.heading), 0, std::sin(u.heading)} * (u.speed * dt); u.speed = 0; }   // not into the sea
        u.pos.y = std::max(0.2f, groundHeight(u.pos.x, u.pos.z));
        u.anim += u.speed * dt * 1.7f;
        if (d.infantry && u.state != UnitState::Prone) u.state = u.speed > 0.3f ? UnitState::Move : fighting ? UnitState::Fire : UnitState::Idle;
        unitFire(u, dt);
    }
}

// Ground weapons: rifles and machine guns at the enemy's troops (and at low aircraft), tank guns at anything.
void World::unitFire(GroundUnit& u, float dt) {
    (void)dt;
    const UnitDef& d = u.def();
    if (d.weapon < 0 || u.cooldown > 0) return;
    const bool lmg = d.infantry && u.id % 5 == 0;   // a BAR or a Type 96/99 light machine gun in each squad
    // low aircraft first: riflemen and machine gunners fire at a strafing aircraft
    int acT = -1;
    // (the squad's machine gun always; a rifleman only now and then: leading a 300-knot aircraft with a rifle is
    // mostly a gesture)
    if ((d.infantry && (lmg || rng.chance(0.25f))) || u.type == UnitType::BunkerIJN) {
        float bd = 380;
        for (auto& ap : aircraft) {
            const Aircraft& a = *ap;
            if (a.side == u.side || a.status != Status::Flying || !a.alive() || a.parked) continue;
            const float dd = len(a.pos - u.pos);
            if (dd < bd && heightAbove(a.pos) < 300) { bd = dd; acT = a.id; }
        }
    }
    const AmmoDef& am = ammoDef(d.weapon);
    V3 muzzle = u.pos + V3{0, u.state == UnitState::Prone ? 0.3f : d.height * 0.8f, 0};
    V3 aim; float sigma;
    if (acT >= 0) {
        const Aircraft& a = ac(acT);
        const float tf = len(a.pos - muzzle) / am.mv;
        aim = a.pos + a.vel * tf + V3{0, 0.5f * kG * tf * tf, 0} - muzzle;
        sigma = lmg || u.type == UnitType::BunkerIJN ? 0.045f : 0.06f;
    } else if (u.target >= 0) {
        const GroundUnit& t = units[size_t(u.target)];
        const float tf = len(t.pos - muzzle) / am.mv;
        aim = t.pos + V3{0, t.def().height * 0.5f, 0} - muzzle + V3{0, 0.5f * kG * tf * tf, 0};
        // fire at men in cover and vehicles in the scrub: combat accuracy, not the rifle range
        sigma = d.infantry ? (lmg ? 0.045f : 0.035f) : u.type == UnitType::BunkerIJN ? 0.035f : 0.014f;
        // men under fire go to ground (and stay there a while): the attack stalls in front of the bunkers
        GroundUnit& tu = units[size_t(u.target)];
        if (tu.def().infantry && tu.state != UnitState::Prone && rng.chance(0.4f)) { tu.state = UnitState::Prone; tu.stateTimer = rng.range(6, 16); }
        if (t.state == UnitState::Prone) aim.y -= t.def().height * 0.3f;
        u.turret = wrapPi(std::atan2(aim.z, aim.x) - u.heading);
    } else return;
    const float rof = lmg ? 1.6f : d.rof;
    u.cooldown = 1.0f / rof * rng.range(0.7f, 1.4f);
    const int burst = lmg || u.type == UnitType::BunkerIJN ? 3 : 1;
    for (int k = 0; k < burst; ++k) {
        const V3 dir = norm(norm(aim) + V3{rng.normal(), rng.normal(), rng.normal()} * sigma);
        Projectile p; p.kind = uint8_t(d.weapon); p.pos = p.prev = muzzle + dir * 1.0f; p.vel = dir * am.mv;
        p.owner = -10000 - u.id; p.side = u.side; p.maxAge = 3.0f;
        bullets.push_back(p);
    }
    if (!d.infantry) spawnFx(FxKind::GunFlash, muzzle + norm(aim) * (d.halfL + 1.0f), {}, 0.2f, am.caliberMM > 30 ? 3.0f : 0.8f);
}

bool World::unitHitByBullet(GroundUnit& u, const Projectile& p, V3 at) {
    const AmmoDef& am = ammoDef(p.kind);
    const UnitDef& d = u.def();
    u.lastAttacker = p.owner;
    if (d.infantry) {
        spawnFx(FxKind::Dust, at, {}, 0.6f, 0.6f);
        if (am.heKg > 0.01f) { groundBlast(at, am.heKg, p.owner, false); return true; }
        // a round that reaches a man from the ground has usually come through the cover he is lying behind
        const bool groundFire = p.owner <= -10000;
        const float kill = groundFire ? (u.state == UnitState::Prone ? 0.07f : 0.2f) : 0.75f;
        if (rng.chance(kill) || u.health < 0.6f) unitDestroyed(u, p.owner); else u.health -= groundFire ? 0.25f : 0.5f;
        return true;
    }
    spawnFx(FxKind::HitSpark, at, {}, 0.15f, 0.6f);
    if (am.heKg > 0.009f) groundBlast(at, am.heKg, p.owner, false);
    const float pen = am.pen0 * 0.85f;
    if (d.armorMm > 0 && pen < d.armorMm) { if (rng.chance(0.02f)) u.health -= 0.05f; }   // tracks, vision blocks
    else {
        const float e = 0.5f * am.mass * am.mv * am.mv;
        u.health -= (e / (d.structure ? 400e3f : 150e3f) + am.heKg * 20.0f) / d.hp;
        // incendiaries in a fuel dump, a truck's tank, a parked bowser
        const float ign = u.type == UnitType::FuelDump ? 0.3f : d.vehicle ? 0.04f : d.structure ? 0.01f : 0.0f;
        if (rng.chance(ign * am.incendiary) && u.burn <= 0) { u.burn = 40; u.health = std::min(u.health, 0.0f); }
    }
    if (u.hasAA) {   // the gun crew behind their sandbags
        AAMount& m = unitAA[size_t(u.aaIndex)];
        m.suppressed = std::max(m.suppressed, 3.0f);
        u.health -= am.caliberMM >= 12 ? 0.12f : 0.05f;
    }
    if (u.health <= 0) unitDestroyed(u, p.owner);
    return true;
}

void World::unitDestroyed(GroundUnit& u, int by) {
    if (u.dead) return;
    const UnitDef& d = u.def();
    u.dead = true; u.state = UnitState::Dead; u.speed = 0; u.health = 0;
    u.burn = d.infantry ? 0.0f : d.structure ? rng.range(60, 140) : rng.range(40, 90);
    if (u.type == UnitType::FuelDump) u.burn = 240;
    const bool fromAir = by >= 0 && by < int(aircraft.size());
    if (d.infantry) { stats.troopLosses[int(u.side)]++; if (fromAir) stats.airTroops[1 - int(u.side)]++; return; }
    stats.groundKills[1 - int(u.side)]++;
    if (fromAir) stats.airGround[1 - int(u.side)]++;
    if (by == player && player >= 0) stats.playerGround++;
    spawnFx(FxKind::Explosion, u.pos + V3{0, d.height * 0.5f, 0}, {}, 1.0f, 3.0f + d.halfL);
    spawnFx(FxKind::Fireball, u.pos + V3{0, d.height * 0.6f, 0}, V3{0, 4, 0}, 2.0f, 2.0f + d.halfL * (u.type == UnitType::FuelDump ? 3.0f : 1.0f));
    const bool mine = by == player && player >= 0;
    if (mine || u.side == playerSide() || u.type == UnitType::FuelDump) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s %s destroyed%s", u.side == Nation::USN ? "American" : "Japanese", d.name, mine ? " (you)" : "");
        say(buf, goodFor(u.side == Nation::USN ? Nation::IJN : Nation::USN));
    }
}

// HE on the ground: blast and fragments against troops (prone ones are much harder to hit), vehicles, buildings,
// gun pits and parked aircraft; a crater; and the low aircraft that dropped it, if it was too low.
void World::groundBlast(V3 at, float heKg, int owner, bool bomb) {
    const float k = std::cbrt(std::max(heKg, 0.001f));
    spawnFx(bomb ? FxKind::GroundBlast : FxKind::Explosion, at, {}, bomb ? 3.5f : 0.6f, bomb ? 6.0f * k + 6.0f : 1.0f + 2.5f * k);
    if (bomb) craters.push_back({{at.x, at.y, at.z}, 1.2f + 1.6f * k});
    const float reach = 7.0f * k + 6.0f;
    for (GroundUnit& u : units) {
        if (u.dead && !u.def().structure) continue;
        const UnitDef& d = u.def();
        const float dd = std::max(0.0f, len(V3{u.pos.x - at.x, (u.pos.y + d.height * 0.5f) - at.y, u.pos.z - at.z}) - std::max(d.halfL, d.halfW) * 0.6f);
        if (dd > reach) continue;
        float lethal;
        if (d.infantry) lethal = 6.0f * k * (u.state == UnitState::Prone ? 0.55f : 1.0f);
        else if (d.structure) lethal = (2.0f * k + 1.0f) * (d.armorMm > 0 ? 0.6f : 1.0f);
        else if (d.armorMm > 0) lethal = 1.6f * k + 1.0f;
        else lethal = 4.0f * k + 1.5f;
        if (u.hasAA && !d.structure) lethal = std::max(lethal, 3.5f * k);
        if (dd < lethal) {
            u.lastAttacker = owner;
            if (d.infantry) { if (rng.chance(1.0f - 0.6f * dd / lethal)) unitDestroyed(u, owner); }
            else { u.health -= (1.0f - dd / lethal) * 2.5f / d.hp + 0.3f; if (u.health <= 0) unitDestroyed(u, owner); }
        } else if (d.infantry && u.state != UnitState::Prone) { u.state = UnitState::Prone; u.stateTimer = rng.range(5, 10); }
        if (u.hasAA && !u.dead) unitAA[size_t(u.aaIndex)].suppressed = std::max(unitAA[size_t(u.aaIndex)].suppressed, 5.0f);
    }
    // aircraft on the ground, and low ones overhead
    for (auto& ap : aircraft) {
        Aircraft& a = *ap;
        if (!a.alive()) continue;
        const float dd = len(a.pos - at);
        const float lethal = (a.status == Status::Flying ? 2.5f : 4.0f) * k + 3.0f;
        if (dd < lethal * 2.0f) a.applyBlast(at, heKg, lethal, owner, time);
        // a parked aircraft is thin skin full of petrol: bomb fragments set it alight well outside the blast itself
        // (the revetment's walls stop the low ones; the bomb that bursts inside it gets it anyway)
        if (a.parked && bomb && !doomed(a) && dd < lethal * 2.0f) {
            const float pk = clampf(1.3f - dd / (lethal * 1.6f), 0, 1) * (dd > lethal * 0.6f ? 0.7f : 1.0f);
            if (rng.chance(pk)) { a.wreck = true; a.tanks[0].fire = 1; a.lastAttacker = owner; }
        }
    }
}

}  // namespace pac
