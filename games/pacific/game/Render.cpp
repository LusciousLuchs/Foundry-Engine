// 3D scene: sky, ocean, ships, aircraft (piece by piece, with damage), debris, parachutes, smoke, flak, tracers and
// clouds. Everything is drawn relative to the eye; the far plane is pushed out to 60 km with a custom frustum.
#include "Gfx.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gfx {
using namespace pac;

namespace {

constexpr float kNear = 0.4f, kFar = 60000.0f;

Material& mat() { static Material m = LoadMaterialDefault(); return m; }

Matrix fromQuatPos(const Quat& q, V3 t) {
    const V3 X = q.rotate({1, 0, 0}), Y = q.rotate({0, 1, 0}), Z = q.rotate({0, 0, 1});
    Matrix m{};
    m.m0 = X.x; m.m1 = X.y; m.m2 = X.z;
    m.m4 = Y.x; m.m5 = Y.y; m.m6 = Y.z;
    m.m8 = Z.x; m.m9 = Z.y; m.m10 = Z.z;
    m.m12 = t.x; m.m13 = t.y; m.m14 = t.z; m.m15 = 1;
    return m;
}

float hash2(int x, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFFFF) / float(0xFFFFFF);
}

// ---------------- sky dome (unlit, follows the eye) ----------------
Mesh& skyMesh() {
    static Mesh m = [] {
        MeshB b;
        const Sky& s = sky();
        const float R = 45000;
        const int SEG = 36, RINGS = 12;
        auto colAt = [&](V3 d) {
            const float el = std::asin(clampf(d.y, -1, 1));
            float t = clampf(el / (60 * kDeg), 0, 1);
            t = std::pow(t, 0.6f);
            Color c = mix(s.horizon, s.zenith, t);
            const float sunA = std::max(0.0f, dot(d, s.sunDir));
            const float glow = std::pow(sunA, 24.0f) * 0.6f + std::pow(sunA, 4.0f) * 0.12f;
            return mix(c, Color{255, 250, 235, 255}, glow);
        };
        for (int r = -2; r < RINGS; ++r) {
            const float e0 = float(r) / RINGS * kPi * 0.5f, e1 = float(r + 1) / RINGS * kPi * 0.5f;
            for (int k = 0; k < SEG; ++k) {
                const float a0 = 2 * kPi * float(k) / SEG, a1 = 2 * kPi * float(k + 1) / SEG;
                auto dir = [&](float e, float a) { return V3{std::cos(e) * std::cos(a), std::sin(e), std::cos(e) * std::sin(a)}; };
                const V3 p00 = dir(e0, a0), p01 = dir(e0, a1), p10 = dir(e1, a0), p11 = dir(e1, a1);
                b.triU(p00 * R, p10 * R, p11 * R, colAt(p00), colAt(p10), colAt(p11));
                b.triU(p00 * R, p11 * R, p01 * R, colAt(p00), colAt(p11), colAt(p01));
            }
        }
        // sun disc
        V3 u, v; const V3 n = s.sunDir;
        u = norm(cross(n, {0, 1, 0})); v = cross(u, n);
        const V3 c = n * (R * 0.98f);
        const float rad = R * 0.012f;
        for (int k = 0; k < 20; ++k) {
            const float a0 = 2 * kPi * float(k) / 20, a1 = 2 * kPi * float(k + 1) / 20;
            const Color w{255, 252, 240, 255};
            b.triU(c, c + (u * std::cos(a0) + v * std::sin(a0)) * rad, c + (u * std::cos(a1) + v * std::sin(a1)) * rad, w, w, w);
        }
        return b.build();
    }();
    return m;
}

// ---------------- ocean: world-snapped nested grids (no swimming), lit, with wave-normal glitter ----------------
struct Ocean { MeshB b; int cx = INT32_MIN, cz = INT32_MIN; };
Ocean& ocean() { static Ocean o; return o; }

void buildOcean(V3 eye) {
    Ocean& o = ocean();
    const float c0 = 20.0f;
    const int ix = int(std::floor(eye.x / (c0 * 2))), iz = int(std::floor(eye.z / (c0 * 2)));
    if (ix == o.cx && iz == o.cz) return;
    o.cx = ix; o.cz = iz;
    o.b.clear();
    const int LEVELS = 8, H = 16;
    float prevCx = 0, prevCz = 0, prevHalf = 0;
    for (int L = 0; L < LEVELS; ++L) {
        const float c = c0 * float(1 << L);
        const float ccx = std::round(eye.x / (2 * c)) * 2 * c, ccz = std::round(eye.z / (2 * c)) * 2 * c;
        // small tilts only, near the eye: the lit shader is two-sided, so a normal tilted away from a grazing view flips dark
        const float amp = L == 0 ? 0.06f : L == 1 ? 0.03f : 0.0f;
        for (int i = -H; i < H; ++i)
            for (int j = -H; j < H; ++j) {
                const float x0 = ccx + float(i) * c, z0 = ccz + float(j) * c, x1 = x0 + c, z1 = z0 + c;
                if (L > 0 && x0 >= prevCx - prevHalf - 0.1f && x1 <= prevCx + prevHalf + 0.1f && z0 >= prevCz - prevHalf - 0.1f && z1 <= prevCz + prevHalf + 0.1f)
                    continue;
                auto vtx = [&](float x, float z, V3& n, Color& k) {
                    const int gx = int(std::floor(x / c0 + 0.5f)), gz = int(std::floor(z / c0 + 0.5f));
                    const float h1 = hash2(gx, gz), h2 = hash2(gx + 7919, gz - 104729), h3 = hash2(gx * 3 + 11, gz * 5 - 3);
                    n = norm(V3{(h1 - 0.5f) * amp, 1, (h2 - 0.5f) * amp});
                    const float v = 0.85f + 0.3f * h3;
                    k = {(unsigned char)(18 * v), (unsigned char)(58 * v), (unsigned char)(92 * v), 255};
                    if (L < 3 && h3 > 0.985f) k = {150, 170, 180, 255};   // whitecaps in the 14-knot trade wind
                };
                V3 n00, n01, n10, n11; Color k00, k01, k10, k11;
                vtx(x0, z0, n00, k00); vtx(x0, z1, n01, k01); vtx(x1, z0, n10, k10); vtx(x1, z1, n11, k11);
                o.b.vert({x0, 0, z0}, n00, k00); o.b.vert({x0, 0, z1}, n01, k01); o.b.vert({x1, 0, z1}, n11, k11);
                o.b.vert({x0, 0, z0}, n00, k00); o.b.vert({x1, 0, z1}, n11, k11); o.b.vert({x1, 0, z0}, n10, k10);
            }
        prevCx = ccx; prevCz = ccz; prevHalf = float(H) * c;
    }
}

// ---------------- translucent sprites ----------------
struct Sprite {
    float d;
    uint8_t kind;      // 0 soft puff, 1 streak, 2 soft vertical column
    V3 a, b; float r; Color c; bool glow;
};

struct Frame {
    V3 O, fwd, up, right; float aspect, tanHalf;
    std::vector<Sprite> spr;
    float inCloud = 0;
    bool visible(V3 rel, float r) const {
        const float z = dot(rel, fwd);
        if (z < -r) return false;
        const float lim = (z + r) * tanHalf * 1.5f + r;
        return std::fabs(dot(rel, right)) < lim * aspect && std::fabs(dot(rel, up)) < lim;
    }
};

Color fogged(Color c, float dist, bool glow) {
    const Sky& s = sky();
    float f = 1.0f - std::exp(-dist * s.fogDensity * (glow ? 0.5f : 1.0f));
    Color o = mix(c, s.fog, f);
    o.a = c.a;
    return o;
}

void emitSprites(MeshB& b, Frame& F) {
    std::sort(F.spr.begin(), F.spr.end(), [](const Sprite& x, const Sprite& y) { return x.d > y.d; });
    const V3 R = F.right, U = F.up;
    for (const Sprite& s : F.spr) {
        const Color c = fogged(s.c, s.d, s.glow);
        Color rim = c; rim.a = 0;
        if (s.kind == 0) {
            const int seg = s.r > 50 ? 12 : 9;
            for (int k = 0; k < seg; ++k) {
                const float a0 = 2 * kPi * float(k) / seg, a1 = 2 * kPi * float(k + 1) / seg;
                b.triU(s.a, s.a + (R * std::cos(a0) + U * std::sin(a0)) * s.r, s.a + (R * std::cos(a1) + U * std::sin(a1)) * s.r, c, rim, rim);
            }
        } else if (s.kind == 1) {
            const V3 dir = s.b - s.a;
            V3 side = cross(dir, s.a);   // relative coords: the eye is the origin
            side = norm(side) * s.r;
            Color tail = c; tail.a = (unsigned char)(c.a / 4);
            b.triU(s.a - side, s.a + side, s.b + side, c, c, tail);
            b.triU(s.a - side, s.b + side, s.b - side, c, tail, tail);
        } else {
            // vertical column (splashes): an ellipse stretched along world up, soft edge
            const V3 Wup{0, 1, 0};
            const V3 side = norm(cross(Wup, s.a)) * s.r * 0.45f;
            const float h = len(s.b - s.a);
            const int seg = 10;
            const V3 mid = s.a + Wup * (h * 0.5f);
            for (int k = 0; k < seg; ++k) {
                const float a0 = 2 * kPi * float(k) / seg, a1 = 2 * kPi * float(k + 1) / seg;
                b.triU(mid, mid + side * std::cos(a0) + Wup * (std::sin(a0) * h * 0.5f), mid + side * std::cos(a1) + Wup * (std::sin(a1) * h * 0.5f), c, rim, rim);
            }
        }
    }
}

void addPuff(Frame& F, V3 world, float r, Color c, bool glow = false) {
    const V3 rel = world - F.O;
    if (!F.visible(rel, r)) return;
    const float d = len(rel);
    if (d < r * 0.6f) {   // the eye is inside the puff: fade it out instead of filling the screen
        c.a = (unsigned char)(float(c.a) * clampf(d / (r * 0.6f), 0, 1));
        if (c.a < 3) return;
    }
    F.spr.push_back({d, 0, rel, {}, r, c, glow});
}

// ---------------- aircraft drawing ----------------
bool partVisible(const Aircraft& a, int p) { return p < 0 || !a.parts[p].detached; }

float pieceAngle(const Aircraft& a, const Piece& pc) {
    switch (pc.anim) {
    case Anim::AileronL: return a.parts[P_AIL_L].jammed ? a.parts[P_AIL_L].jamAngle : a.defl[0];
    case Anim::AileronR: return a.parts[P_AIL_R].jammed ? -a.parts[P_AIL_R].jamAngle : -a.defl[0];
    case Anim::Elevator: return -a.defl[1];
    case Anim::Rudder: return a.defl[2];
    case Anim::FlapL: case Anim::FlapR: return a.flapPos * 50 * kDeg;
    case Anim::DiveBrake: return a.diveBrakePos * 80 * kDeg;
    case Anim::GearL: return a.def->type == Type::F6F ? -(1 - a.gearPos) * 90 * kDeg : -(1 - a.gearPos) * 88 * kDeg;
    case Anim::GearR: return a.def->type == Type::F6F ? -(1 - a.gearPos) * 90 * kDeg : (1 - a.gearPos) * 88 * kDeg;
    case Anim::Hook: return -(1 - a.hookPos) * 29 * kDeg;
    case Anim::Prop: return a.eng.propAngle;
    default: return 0;
    }
}

Color partTint(const Aircraft& a, int p) {
    if (p < 0) return WHITE;
    float dark = 0;
    const PartState& ps = a.parts[p];
    dark += std::min(0.45f, ps.holes * 2.5f);
    if (a.def->parts[p].kind == PartKind::Panel) dark += (1 - ps.spar) * 0.25f;
    for (const Tank& t : a.tanks) {
        if (t.fire <= 0) continue;
        if ((t.part == P_FUEL_L && p == P_WING_IN_L) || (t.part == P_FUEL_R && p == P_WING_IN_R) || (t.part == P_FUEL_FUS && p == P_FUS_FWD))
            dark += 0.3f + 0.3f * t.fire;
    }
    if (p == P_ENGINE) dark += a.eng.fire * 0.4f + (a.smokeOil ? 0.12f : 0);
    if (a.status == Status::Crashed || a.status == Status::Sunk) dark += 0.35f;
    const unsigned char v = (unsigned char)(255 * (1 - clampf(dark, 0, 0.8f)));
    return {v, v, v, 255};
}

void drawAircraft(const Aircraft& a, V3 O, bool fromCockpit) {
    const AircraftModel& M = aircraftModel(a.def->type);
    const Quat qb = a.rot;
    const V3 T = a.pos - O - qb.rotate(a.cgOffset);
    Material& m = mat();
    const bool spinning = a.eng.rpm > 450;
    const float rpmF = clampf((a.eng.rpm - 450) / 1200.0f, 0, 1);
    for (const Piece& pc : M.pieces) {
        if (!partVisible(a, pc.part)) continue;
        Color tint = partTint(a, pc.part);
        switch (pc.anim) {
        case Anim::Bomb: if (!a.bombAboard) continue; break;
        case Anim::PilotHead: if (fromCockpit || a.pilot.bailedOut) continue; break;
        case Anim::GunnerHead: case Anim::GunnerGun: if (a.parts[P_GUNNER].health <= 0) continue; break;
        case Anim::Glass: if (fromCockpit) continue; break;
        case Anim::FlapL: case Anim::FlapR: if (a.flapPos < 0.02f) continue; break;
        case Anim::DiveBrake: if (a.diveBrakePos < 0.02f) continue; break;
        case Anim::Prop:
            if (spinning && rpmF > 0.6f && fromCockpit) continue;   // a blur from the cockpit: the disc stands in
            if (spinning && rpmF > 0.8f) tint.a = 110;
            break;
        case Anim::PropDisc: if (!spinning) continue; tint.a = (unsigned char)(255 * rpmF * (fromCockpit ? 0.3f : 1.0f)); break;
        default: break;
        }
        float ang = pieceAngle(a, pc);
        if (pc.anim == Anim::GunnerGun) ang = std::sin(a.timeAlive * 0.7f) * 0.5f;
        Matrix X;
        if (ang != 0) {
            const Quat qr = Quat::axisAngle(pc.axis, ang);
            X = fromQuatPos(qb * qr, T + qb.rotate(pc.pivot - qr.rotate(pc.pivot)));
        } else {
            X = fromQuatPos(qb, T);
        }
        m.maps[MATERIAL_MAP_ALBEDO].color = tint;
        DrawMesh(pc.mesh, m, X);
    }
    m.maps[MATERIAL_MAP_ALBEDO].color = WHITE;
}

bool descendsFrom(const AircraftDef& d, int p, int root) {
    for (int k = 0; p >= 0 && k < 6; ++k) { if (p == root) return true; p = d.parts[p].parent; }
    return false;
}

void drawDebris(const Debris& db, V3 O) {
    const AircraftModel& M = aircraftModel(db.type);
    const AircraftDef& d = aircraftDef(db.type);
    const V3 c = center(d.parts[db.part].box);
    const V3 T = db.pos - O - db.rot.rotate(c);
    Material& m = mat();
    m.maps[MATERIAL_MAP_ALBEDO].color = db.burning ? Color{120, 110, 100, 255} : Color{215, 215, 215, 255};
    for (const Piece& pc : M.pieces) {
        if (pc.part < 0 || !descendsFrom(d, pc.part, db.part)) continue;
        if (pc.anim == Anim::FlapL || pc.anim == Anim::FlapR || pc.anim == Anim::DiveBrake || pc.anim == Anim::PropDisc || pc.anim == Anim::Glass) continue;
        DrawMesh(pc.mesh, m, fromQuatPos(db.rot, T));
    }
    m.maps[MATERIAL_MAP_ALBEDO].color = WHITE;
}

// ---------------- ships ----------------
void lsoArms(Lso s, float t, float& left, float& right) {   // arm angles from horizontal, radians (+ up)
    left = right = 0;
    const float wave = std::sin(t * 9) * 0.35f;
    switch (s) {
    case Lso::High: case Lso::TooHigh: left = right = 0.75f; break;
    case Lso::Low: case Lso::TooLow: left = right = -0.75f; break;
    case Lso::Fast: left = right = -0.5f + wave; break;
    case Lso::Slow: left = right = 0.0f + wave * 0.6f; break;
    case Lso::ComeLeft: left = 0.6f; right = -0.6f; break;
    case Lso::ComeRight: left = -0.6f; right = 0.6f; break;
    case Lso::Cut: left = -1.2f; right = 1.0f; break;
    case Lso::WaveOff: left = right = 1.3f + wave; break;
    default: break;
    }
}

void drawShip(const World& w, const Ship& s, V3 O) {
    const ShipModel& sm = shipModel(s.carrier);
    const Quat q = s.rot();
    const Matrix X = fromQuatPos(q, s.pos - O);
    Material& m = mat();
    m.maps[MATERIAL_MAP_ALBEDO].color = s.sinking ? Color{150, 150, 150, 255} : WHITE;
    DrawMesh(sm.hull, m, X);
    m.maps[MATERIAL_MAP_ALBEDO].color = WHITE;

    // dynamic parts in ship coordinates: AA mounts trained on their targets, deck holes, barrier, engaged pendant, LSO
    static MeshB b; b.clear();
    const Color gun{78, 84, 96, 255}, dead{30, 28, 26, 255}, steel{40, 40, 42, 255};
    for (const AAMount& a : s.aa) {
        const bool alive = a.health > 0;
        V3 aim{std::cos(0.2f), std::sin(0.2f), 0};
        if (alive && a.target >= 0 && a.target < int(w.aircraft.size())) aim = norm(s.toLocal(w.ac(a.target).pos) - a.local);
        if (!alive) aim = norm(V3{aim.x, -0.3f, aim.z});
        const V3 flat = norm(V3{aim.x, 0, aim.z}), side = norm(cross(flat, V3{0, 1, 0}));
        const Color c = alive ? gun : dead;
        if (a.kind == 0) {
            b.boxAt(a.local + V3{0, 1.2f, 0}, {2.2f, 1.2f, a.barrels > 1 ? 1.9f : 1.3f}, flat, {0, 1, 0}, side, c);
            for (int k = 0; k < a.barrels; ++k) {
                const V3 base = a.local + V3{0, 1.4f, 0} + side * (a.barrels > 1 ? (k ? 0.7f : -0.7f) : 0.0f);
                b.cylinder(base, base + aim * 6.0f, 0.13f, 0.11f, 5, steel, false);
            }
        } else if (a.kind == 1) {
            b.boxAt(a.local + V3{0, 0.6f, 0}, {1.0f, 0.5f, 1.2f}, flat, {0, 1, 0}, side, c);
            for (int k = 0; k < a.barrels; ++k) {
                const V3 base = a.local + V3{0, 0.9f, 0} + side * (-0.6f + 1.2f * float(k) / std::max(1, a.barrels - 1)) + flat * 0.5f;
                b.cylinder(base, base + aim * 3.6f, 0.07f, 0.06f, 4, steel, false);
            }
        } else {
            b.cylinder(a.local, a.local + V3{0, 0.9f, 0}, 0.15f, 0.12f, 5, c, false);
            b.boxAt(a.local + V3{0, 1.1f, 0} - flat * 0.1f, {0.05f, 0.45f, 0.6f}, flat, {0, 1, 0}, side, c);
            b.cylinder(a.local + V3{0, 1.0f, 0}, a.local + V3{0, 1.0f, 0} + aim * 2.2f, 0.05f, 0.04f, 4, steel, false);
        }
    }
    for (const DeckHole& h : s.holes) {
        const float rr = h.r * (1 - h.repair);
        b.disc({h.x, s.deckY + 0.04f, h.z}, {0, 1, 0}, h.r * 1.8f, 14, {34, 30, 26, 255});
        if (rr > 0.1f) b.disc({h.x, s.deckY + 0.06f, h.z}, {0, 1, 0}, rr, 12, {6, 6, 6, 255});
        if (h.repair > 0 && h.repair < 1) b.disc({h.x + h.r * 0.3f, s.deckY + 0.07f, h.z}, {0, 1, 0}, h.r * h.repair * 0.9f, 8, {120, 110, 90, 255});
    }
    if (s.carrier) {
        if (s.barrierUp) {
            for (float y : {0.7f, 1.4f})
                b.box({s.barrierX - 0.03f, s.deckY + y, -13}, {s.barrierX + 0.03f, s.deckY + y + 0.05f, 13}, steel);
        }
        for (const auto& ap : w.aircraft) {
            const Aircraft& a = *ap;
            if (a.trappedWire < 0 || a.trappedWire >= int(s.wires.size())) continue;
            const V3 hook = s.toLocal(a.toWorld(a.def->hookPoint));
            const float x = s.wires[size_t(a.trappedWire)];
            for (float z : {-s.wireHalfW, s.wireHalfW}) {
                const V3 e{x, s.deckY + 0.08f, z};
                const V3 d = hook - e, mid = (hook + e) * 0.5f;
                const V3 ax = norm(d), ay = norm(cross(ax, V3{1, 0, 0})), az = cross(ax, ay);
                b.boxAt(mid, {len(d) * 0.5f, 0.03f, 0.03f}, ax, ay, az, steel);
            }
        }
        // LSO on his platform: arms and paddles give the signal
        float la, ra; lsoArms(w.lso.signal, w.time, la, ra);
        const V3 base{-117, 16.2f, -s.deckHalfW - 1.4f};
        const Color khaki{150, 140, 100, 255}, paddle{240, 120, 40, 255};
        b.box(base + V3{-0.2f, 0, -0.25f}, base + V3{0.2f, 1.0f, 0.25f}, khaki);
        b.box(base + V3{-0.2f, 1.0f, -0.3f}, base + V3{0.2f, 1.6f, 0.3f}, {200, 190, 140, 255});
        b.box(base + V3{-0.12f, 1.6f, -0.12f}, base + V3{0.12f, 1.85f, 0.12f}, {190, 150, 120, 255});
        for (int sd = -1; sd <= 1; sd += 2) {
            const float ang = sd < 0 ? la : ra;
            const V3 sh = base + V3{0, 1.5f, float(sd) * 0.3f};
            const V3 dir{0, std::sin(ang), float(sd) * std::cos(ang)};
            b.cylinder(sh, sh + dir * 0.7f, 0.05f, 0.05f, 4, khaki, false);
            b.boxAt(sh + dir * 0.85f, {0.03f, 0.22f, 0.22f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, paddle);
        }
    }
    if (!b.empty()) DrawMesh(b.view(), m, X);
}

void wake(MeshB& b, const Ship& s, V3 O) {
    const V3 f = s.forward(), r{-f.z, 0, f.x};
    const float spd = clampf(s.speed / 14.0f, 0, 1.2f);
    if (spd < 0.05f) return;
    const V3 stern = s.pos - f * (s.length * 0.48f);
    const int N = 14;
    for (int i = 0; i < N; ++i) {
        const float t0 = float(i) / N, t1 = float(i + 1) / N;
        const float L = 900 * spd;
        const V3 p0 = stern - f * (t0 * L), p1 = stern - f * (t1 * L);
        const float w0 = s.beam * (0.35f + t0 * 2.2f), w1 = s.beam * (0.35f + t1 * 2.2f);
        const Color c0{235, 240, 245, (unsigned char)(170 * (1 - t0) * spd)}, c1{235, 240, 245, (unsigned char)(170 * (1 - t1) * spd)};
        Color e0 = c0, e1 = c1; e0.a = 0; e1.a = 0;
        auto P = [&](V3 p) { V3 q = p - O; q.y = 0.12f - O.y; return q; };
        b.triU(P(p0), P(p0 + r * w0), P(p1 + r * w1), c0, e0, e1);
        b.triU(P(p0), P(p1 + r * w1), P(p1), c0, e1, c1);
        b.triU(P(p0), P(p1), P(p1 - r * w1), c0, c1, e1);
        b.triU(P(p0), P(p1 - r * w1), P(p0 - r * w0), c0, e1, e0);
    }
    // bow wave
    const V3 bow = s.pos + f * (s.length * 0.47f);
    for (int sd = -1; sd <= 1; sd += 2) {
        const V3 a = bow - O, bb = bow - f * (s.length * 0.35f) + r * (float(sd) * s.beam * 0.9f) - O;
        const V3 c = bow - f * (s.length * 0.15f) + r * (float(sd) * s.beam * 0.5f) - O;
        Color w{245, 248, 250, (unsigned char)(200 * std::min(spd, 1.0f))}, e = w; e.a = 0;
        V3 A = a, B = bb, C = c; A.y = B.y = C.y = 0.15f - O.y;
        b.triU(A, B, C, w, e, w);
    }
}

void chute(MeshB& b, const Chute& c, V3 O) {
    const V3 p = c.pos - O;
    if (c.inWater) {
        b.disc(p + V3{0, 0.05f, 0}, {0, 1, 0}, 0.9f, 10, {230, 200, 40, 255});
        b.box(p + V3{-0.15f, 0.1f, -0.15f}, p + V3{0.15f, 0.45f, 0.15f}, {110, 90, 60, 255});
        return;
    }
    const float open = clampf((c.age - 1.5f) / 1.5f, 0, 1);
    b.box(p + V3{-0.2f, 0, -0.2f}, p + V3{0.2f, 1.7f, 0.2f}, {110, 100, 70, 255});
    if (open <= 0) return;
    const Color silk = c.side == Nation::USN ? Color{235, 235, 225, 255} : Color{215, 210, 190, 255};
    const V3 top = p + V3{0, 8.5f * open, 0};
    const float R = 3.6f * open;
    const int seg = 12;
    for (int k = 0; k < seg; ++k) {
        const float a0 = 2 * kPi * float(k) / seg, a1 = 2 * kPi * float(k + 1) / seg;
        const V3 e0 = top + V3{std::cos(a0) * R, -1.6f, std::sin(a0) * R}, e1 = top + V3{std::cos(a1) * R, -1.6f, std::sin(a1) * R};
        b.tri(top + V3{0, 0.6f, 0}, e0, e1, (k & 1) ? silk : mix(silk, Color{200, 80, 60, 255}, c.side == Nation::USN ? 0.0f : 0.0f));
        if (k % 3 == 0) b.cylinder(p + V3{0, 1.6f, 0}, e0, 0.015f, 0.015f, 3, {200, 200, 200, 255}, false);
    }
}

} // namespace

// ================= particles =================
void updateParticles(RenderState& rs, const World& w, float dt) {
    if (dt <= 0) return;
    for (Puff& p : rs.puffs) { p.age += dt; p.pos += p.vel * dt; }
    rs.puffs.erase(std::remove_if(rs.puffs.begin(), rs.puffs.end(), [](const Puff& p) { return p.age >= p.life; }), rs.puffs.end());
    if (rs.emitTimer.size() < w.aircraft.size()) rs.emitTimer.resize(w.aircraft.size(), 0);
    static Rng rng(99);
    const V3 wind = w.wind;
    auto smoke = [&](V3 p, V3 v, float life, float s0, float s1, Color c0, Color c1, bool glow = false) {
        if (rs.puffs.size() > 7000) return;
        rs.puffs.push_back({p, v, 0, life, s0, s1, c0, c1, glow});
    };
    for (size_t i = 0; i < w.aircraft.size(); ++i) {
        const Aircraft& a = *w.aircraft[i];
        if (a.status == Status::Sunk || a.pos.y < -5) continue;
        float& t = rs.emitTimer[i];
        t -= dt;
        if (t > 0) continue;
        t = 0.045f;
        const AircraftModel& M = aircraftModel(a.def->type);
        const V3 drift = wind + V3{rng.normal(), rng.normal() + 0.5f, rng.normal()} * 0.6f;
        const bool wreck = !a.alive();
        const float spdF = clampf(a.tas / 60.0f, 0.3f, 1.0f);
        // tank fires and the engine fire: flame tongue + heavy black smoke
        for (const Tank& tk : a.tanks) {
            if (tk.fire <= 0 || a.parts[tk.part].detached) continue;
            const V3 c = M.partCenter[tk.part] + V3{-0.8f, 0, 0};
            const V3 wp = a.toWorld(c);
            smoke(wp, a.vel * 0.55f + drift, 0.35f, 1.2f + tk.fire, 2.2f + tk.fire * 2, {255, 200, 80, 230}, {255, 90, 20, 0}, true);
            smoke(wp - a.vel * 0.02f, drift, 9.0f * spdF + 2, 1.5f, 10.0f + tk.fire * 6, {30, 28, 26, 210}, {70, 70, 70, 0});
        }
        if (a.eng.fire > 0) {
            const V3 wp = a.toWorld(M.partCenter[P_ENGINE] + V3{-0.6f, -0.3f, 0});
            smoke(wp, a.vel * 0.55f + drift, 0.3f, 1.0f, 2.0f, {255, 190, 70, 220}, {255, 80, 20, 0}, true);
            smoke(wp, drift, 8.0f, 1.4f, 9.0f, {25, 24, 22, 200}, {60, 60, 60, 0});
        }
        if (a.smokeOil && !wreck) {
            const V3 wp = a.toWorld(M.partCenter[P_OILCOOLER] + V3{-0.5f, -0.2f, 0});
            smoke(wp, drift, 4.0f, 0.5f, 3.5f, {44, 40, 36, 105}, {90, 88, 84, 0});
        }
        if (a.smokeEngine && !wreck) {
            const V3 wp = a.toWorld(M.partCenter[P_ENGINE] + V3{-0.7f, 0, 0});
            smoke(wp, drift, 4.0f, 0.7f, 4.0f, {120, 118, 114, 130}, {160, 160, 160, 0});
        }
        for (int k = 0; k < 3; ++k) {
            if (!a.smokeFuel[k] || a.parts[a.tanks[k].part].detached || a.tanks[k].fuel <= 0) continue;
            const V3 c = M.partCenter[a.tanks[k].part];
            const V3 wp = a.toWorld(V3{a.def->shape.wingLE - a.def->shape.rootChord, c.y, c.z});
            smoke(wp, drift, 1.6f, 0.3f, 2.4f, {235, 238, 240, 110}, {240, 240, 240, 0});
        }
        if (wreck && a.status != Status::Sunk && a.onFire() && a.pos.y < 30) {
            smoke(a.pos + V3{0, 1, 0}, V3{0, 2.5f, 0} + wind, 14.0f, 3.0f, 18.0f, {28, 26, 24, 200}, {90, 90, 90, 0});
            smoke(a.pos + V3{0, 1, 0}, V3{0, 2, 0}, 0.5f, 2.0f, 3.5f, {255, 180, 60, 220}, {255, 80, 20, 0}, true);
        }
        // wingtip vapour in hard pulls through humid air
        if (!wreck && a.gLoad > 5.0f && a.altitude < 2500) {
            for (int sd = -1; sd <= 1; sd += 2) {
                const Shape& s = a.def->shape;
                const V3 wp = a.toWorld({s.leAt(float(sd) * s.semiSpan) - s.tipChord, s.wingYAt(s.semiSpan), float(sd) * s.semiSpan});
                smoke(wp, a.vel * 0.2f, 0.5f, 0.15f, 0.5f, {245, 245, 250, 90}, {255, 255, 255, 0});
            }
        }
    }
    for (const Debris& d : w.debris)
        if (d.burning) smoke(d.pos, wind, 3.5f, 0.8f, 5.0f, {35, 32, 30, 180}, {70, 70, 70, 0});
    for (const Ship& s : w.ships)
        for (const ShipFire& f : s.fires) {
            if (f.intensity <= 0 || rng.uniform() > dt * 25.0f) continue;
            const V3 wp = s.toWorld(f.local);
            smoke(wp, s.velocity() + wind + V3{0, 6, 0}, 16.0f, 4.0f, 30.0f * f.intensity + 8, {30, 28, 26, 200}, {95, 95, 95, 0});
            smoke(wp + V3{0, 2, 0}, s.velocity() + V3{0, 4, 0}, 0.7f, 3.0f, 5.0f * f.intensity + 2, {255, 170, 60, 230}, {255, 70, 20, 0}, true);
        }
}

// ================= camera =================
const char* viewName(View v) {
    static const char* n[] = {"Cockpit", "Chase", "Orbit", "Padlock", "Tower", "Fly-by", "Other aircraft"};
    return n[int(v) < int(View::COUNT) ? int(v) : 0];
}

static int pickPadlock(const World& w, const Aircraft& me) {
    int best = -1; float bd = 1e9f;
    for (size_t i = 0; i < w.aircraft.size(); ++i) {
        const Aircraft& o = *w.aircraft[i];
        if (int(i) == me.id || o.side == me.side || !o.alive() || w.doomed(o)) continue;
        const V3 d = o.pos - me.pos;
        const float dist = len(d) * (1.5f - 0.5f * dot(norm(d), me.forward()));
        if (dist < bd) { bd = dist; best = int(i); }
    }
    return best;
}

void updateCamera(CameraState& cam, const World& w, float dt) {
    const Aircraft* pl = w.player >= 0 ? &w.ac(w.player) : nullptr;
    if (!pl) return;
    const Aircraft* focus = pl;
    if (cam.view == View::Other) {
        const int n = int(w.aircraft.size());
        if (cam.otherIdx < 0 || cam.otherIdx >= n) cam.otherIdx = (w.player + 1) % n;
        // a wreck that has gone under has nothing left to watch: move on to the next aircraft still above water
        if (w.ac(cam.otherIdx).status == Status::Sunk) {
            for (int k = 1; k < n; ++k) {
                const int j = (cam.otherIdx + k) % n;
                if (j != w.player && w.ac(j).status != Status::Sunk) { cam.otherIdx = j; cam.smoothInit = false; break; }
            }
        }
        focus = &w.ac(cam.otherIdx);
    }
    // mouse look / orbit while the right button is held, wheel zoom
    const Vector2 md = GetMouseDelta();
    const bool rmb = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
    const float wheel = GetMouseWheelMove();
    const Euler e = toEuler(focus->rot);
    const V3 worldUp{0, 1, 0};

    auto chase = [&](const Aircraft& a) {
        if (rmb) { cam.yaw += md.x * 0.006f; cam.pitch = clampf(cam.pitch - md.y * 0.006f, -1.3f, 1.3f); }
        else { cam.yaw *= std::exp(-dt * 1.5f); cam.pitch *= std::exp(-dt * 1.5f); }
        cam.dist = clampf(cam.dist * (1 - wheel * 0.1f), 6, 400);
        const V3 vdir = len(a.vel) > 20 ? norm(a.vel) : a.forward();
        V3 back = norm(lerp(a.forward(), vdir, 0.5f));
        if (!a.alive() || a.status != Status::Flying || a.altitude < 30) back = norm(V3{std::cos(e.heading), 0, std::sin(e.heading)});
        const V3 side = norm(cross(back, worldUp));
        V3 dir = norm(back * std::cos(cam.yaw) + side * std::sin(cam.yaw));
        dir = norm(dir * std::cos(cam.pitch + 0.16f) + worldUp * -std::sin(cam.pitch + 0.16f));
        V3 want = a.pos - dir * cam.dist;
        if (want.y < 2) want.y = 2;
        if (!cam.smoothInit) { cam.smoothEye = want; cam.smoothInit = true; }
        const V3 rel = cam.smoothEye - a.pos, relWant = want - a.pos;
        cam.smoothEye = a.pos + lerp(rel, relWant, 1 - std::exp(-dt * 6.0f));
        cam.eye = cam.smoothEye;
        cam.fwd = norm(a.pos + a.forward() * 4.0f - cam.eye);
        cam.up = norm(lerp(worldUp, a.up(), 0.35f));
        cam.fovy = 55;
    };

    switch (cam.view) {
    case View::Cockpit: case View::Padlock: {
        const Aircraft& a = *pl;
        if (cam.view == View::Padlock) {
            if (cam.padlockTarget < 0 || cam.padlockTarget >= int(w.aircraft.size()) || !w.ac(cam.padlockTarget).alive() || w.doomed(w.ac(cam.padlockTarget)))
                cam.padlockTarget = pickPadlock(w, a);
            if (cam.padlockTarget >= 0) {
                const V3 d = a.rot.unrotate(norm(w.ac(cam.padlockTarget).pos - a.toWorld(a.def->eye)));
                const float ty = std::atan2(d.z, d.x), tp = std::asin(clampf(d.y, -1, 1));
                cam.headYaw = lerpf(cam.headYaw, clampf(ty, -2.6f, 2.6f), 1 - std::exp(-dt * 8));
                cam.headPitch = lerpf(cam.headPitch, clampf(tp, -0.5f, 1.45f), 1 - std::exp(-dt * 8));
            }
        } else if (rmb) {
            cam.headYaw = clampf(cam.headYaw + md.x * 0.005f, -2.7f, 2.7f);
            cam.headPitch = clampf(cam.headPitch - md.y * 0.005f, -0.6f, 1.5f);
        } else {
            cam.headYaw *= std::exp(-dt * 3); cam.headPitch *= std::exp(-dt * 3);
        }
        const V3 lb{std::cos(cam.headPitch) * std::cos(cam.headYaw), std::sin(cam.headPitch), std::cos(cam.headPitch) * std::sin(cam.headYaw)};
        const float sh = a.buffet * 0.012f + a.vibration * 0.006f + cam.shake;
        static Rng r(7);
        V3 eyeB = a.def->eye + V3{0, -std::max(0.0f, a.gLoad - 1) * 0.008f, 0} + V3{r.normal(), r.normal(), r.normal()} * sh;
        eyeB.y = std::max(eyeB.y, a.def->eye.y - 0.15f);
        cam.eye = a.toWorld(eyeB);
        cam.fwd = a.rot.rotate(lb);
        cam.up = a.rot.rotate(norm(V3{-lb.x * lb.y, 1 - lb.y * lb.y, -lb.z * lb.y}));
        if (wheel != 0) cam.fovy = clampf(cam.fovy - wheel * 4, 30, 85);
        if (cam.fovy < 30 || cam.fovy > 85) cam.fovy = 68;
        break;
    }
    case View::Chase: chase(*pl); break;
    case View::Other: chase(*focus); break;
    case View::Orbit: {
        if (rmb || IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { cam.yaw += md.x * 0.006f; cam.pitch = clampf(cam.pitch - md.y * 0.006f, -1.4f, 1.4f); }
        cam.dist = clampf(cam.dist * (1 - wheel * 0.1f), 6, 600);
        const V3 d{std::cos(cam.pitch) * std::cos(cam.yaw), std::sin(cam.pitch), std::cos(cam.pitch) * std::sin(cam.yaw)};
        cam.eye = pl->pos + d * cam.dist;
        if (cam.eye.y < 1.5f) cam.eye.y = 1.5f;
        cam.fwd = norm(pl->pos - cam.eye); cam.up = worldUp; cam.fovy = 55;
        break;
    }
    case View::Tower: {
        const Ship& cv = w.ships[size_t(w.carrier)];
        const bool near = len(pl->pos - cv.pos) < 3500;
        cam.eye = cv.toWorld(near ? V3{-117, 18.2f, -cv.deckHalfW - 1.0f} : V3{cv.island.lo.x + 14, 36, cv.island.lo.z});
        cam.fwd = norm(pl->pos - cam.eye); cam.up = worldUp;
        const float dist = len(pl->pos - cam.eye);
        cam.fovy = clampf(2 * std::atan(30.0f / std::max(dist, 1.0f)) / kDeg, 6, 60);
        break;
    }
    case View::FlyBy: {
        const V3 ahead = pl->pos + norm(pl->vel.y * pl->vel.y + pl->vel.x * pl->vel.x > 1 ? pl->vel : pl->forward()) * 350.0f;
        if (!cam.flyByValid || dot(pl->pos - cam.flyByPoint, pl->forward()) > 180 || len(pl->pos - cam.flyByPoint) > 900) {
            cam.flyByPoint = ahead + pl->right() * 25.0f + V3{0, -8, 0};
            if (cam.flyByPoint.y < 3) cam.flyByPoint.y = 3;
            cam.flyByValid = true;
        }
        cam.eye = cam.flyByPoint; cam.fwd = norm(pl->pos - cam.eye); cam.up = worldUp;
        cam.fovy = clampf(2 * std::atan(25.0f / std::max(len(pl->pos - cam.eye), 1.0f)) / kDeg, 8, 60);
        break;
    }
    default: break;
    }
    // keep external eyes out of the water and out of the ships
    if (cam.eye.y < 0.8f) cam.eye.y = 0.8f;
    if (cam.view != View::Cockpit && cam.view != View::Padlock)
        for (const Ship& s : w.ships) {
            V3 l = s.toLocal(cam.eye);
            if (std::fabs(l.x) < s.length * 0.5f + 2 && std::fabs(l.z) < s.beam * 0.5f + 4 && l.y < s.deckY + 1.5f) {
                l.y = s.deckY + 1.5f;
                cam.eye = s.toWorld(l);
                if (cam.view == View::Chase || cam.view == View::Other) cam.smoothEye = cam.eye;
                cam.fwd = norm(focus->pos - cam.eye);
            }
        }
    cam.shake *= std::exp(-dt * 6);
    // orthonormal basis
    const V3 r = norm(cross(cam.fwd, cam.up));
    cam.up = norm(cross(r, cam.fwd));
}

bool project(const CameraState& cam, V3 world, Vector2& out) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    const V3 rel = world - cam.eye;
    const V3 right = norm(cross(cam.fwd, cam.up));
    const float z = dot(rel, cam.fwd);
    if (z < kNear) return false;
    const float th = std::tan(cam.fovy * 0.5f * kDeg), aspect = W / H;
    out.x = W * 0.5f + dot(rel, right) / (z * th * aspect) * W * 0.5f;
    out.y = H * 0.5f - dot(rel, cam.up) / (z * th) * H * 0.5f;
    return true;
}

// ================= scene =================
float renderScene(const World& w, const CameraState& cam, const RenderState& rs) {
    const Sky& sk = sky();
    const V3 O = cam.eye;
    Frame F;
    F.O = O; F.fwd = cam.fwd; F.up = cam.up; F.right = norm(cross(cam.fwd, cam.up));
    F.aspect = float(GetScreenWidth()) / float(GetScreenHeight());
    F.tanHalf = std::tan(cam.fovy * 0.5f * kDeg);

    SetSunLight(vv(-sk.sunDir), {255, 246, 228, 255}, 2.7f);
    SetAmbientLight({150, 175, 215, 255}, {95, 118, 140, 255});   // sky above, sun-lit sea below
    SetFog(sk.fog, sk.fogDensity);
    const Aircraft* pl = w.player >= 0 ? &w.ac(w.player) : nullptr;
    V3 shadowC = pl ? pl->pos - O : V3{};
    if (len(shadowC) > 200) shadowC = cam.fwd * 30.0f;
    SetShadowBounds(vv(shadowC), 32);

    Camera3D c3{{0, 0, 0}, vv(cam.fwd), vv(cam.up), cam.fovy, CAMERA_PERSPECTIVE};
    BeginMode3D(c3);
    rlMatrixMode(RL_PROJECTION);
    rlLoadIdentity();
    const double top = kNear * F.tanHalf, right = top * F.aspect;
    rlFrustum(-right, right, -top, top, kNear, kFar);
    rlMatrixMode(RL_MODELVIEW);
    rlDisableBackfaceCulling();
    Material& m = mat();
    // sky
    DrawMesh(skyMesh(), m, MatrixIdentity());
    // ocean
    buildOcean(O);
    {
        Ocean& o = ocean();
        Matrix T = MatrixIdentity(); T.m12 = -O.x; T.m13 = -O.y; T.m14 = -O.z;
        DrawMesh(o.b.view(), m, T);
    }
    // wakes on the water (translucent, under everything else)
    {
        static MeshB wk; wk.clear();
        for (const Ship& s : w.ships) if (len(s.pos - O) < 30000) wake(wk, s, O);
        rlDisableDepthMask();
        if (!wk.empty()) DrawMesh(wk.view(), m, MatrixIdentity());
        rlEnableDepthMask();
    }
    // ships
    for (const Ship& s : w.ships) {
        const V3 rel = s.pos - O;
        if (len(rel) > 40000 || !F.visible(rel, s.length)) continue;
        drawShip(w, s, O);
    }
    // aircraft
    const bool cockpit = cam.view == View::Cockpit || cam.view == View::Padlock;
    for (const auto& ap : w.aircraft) {
        const Aircraft& a = *ap;
        if (a.status == Status::Sunk || a.pos.y < -4) continue;
        const V3 rel = a.pos - O;
        if (len(rel) > 7000 || !F.visible(rel, 15)) continue;
        drawAircraft(a, O, cockpit && a.id == w.player);
    }
    for (const Debris& d : w.debris) if (len(d.pos - O) < 3000) drawDebris(d, O);
    // bombs and parachutes
    {
        static MeshB b; b.clear();
        for (const Bomb& bm : w.bombs) {
            if (!bm.alive) continue;
            const V3 p = bm.pos - O, dir = norm(bm.vel);
            b.cylinder(p + dir * 0.9f, p - dir * 0.9f, 0.18f, 0.12f, 8, {58, 60, 56, 255});
        }
        for (const Chute& c : w.chutes) if (len(c.pos - O) < 4000) chute(b, c, O);
        if (!b.empty()) DrawMesh(b.view(), m, MatrixIdentity());
    }
    // ---------------- translucent pass: clouds, smoke, flak, splashes, tracers, muzzle flashes, hit marks ----------------
    for (const CloudPuff& c : clouds()) {
        const V3 rel = c.pos - O;
        if (std::fabs(rel.x) > 32000 || std::fabs(rel.z) > 32000) continue;
        const float d = len(rel);
        if (d < c.r) F.inCloud = std::max(F.inCloud, 1 - d / c.r);
        const unsigned char v = (unsigned char)(255 * c.shade);
        addPuff(F, c.pos, c.r, {v, v, (unsigned char)std::min(255, int(v) + 8), 150});
    }
    for (const Puff& p : rs.puffs) {
        const float t = p.age / p.life;
        Color c = mix(p.c0, p.c1, t);
        addPuff(F, p.pos, lerpf(p.size0, p.size1, std::sqrt(t)), c, p.glow);
    }
    for (const Effect& e : w.effects) {
        const float t = clampf(e.age / std::max(e.life, 1e-3f), 0, 1);
        switch (e.kind) {
        case FxKind::Flak: {
            const float grow = std::sqrt(std::min(1.0f, e.age / 0.4f));
            if (e.age < 0.12f) addPuff(F, e.pos, e.size * 0.6f, {255, 200, 120, 255}, true);
            addPuff(F, e.pos + w.wind * e.age, e.size * (0.4f + 0.8f * grow) + e.age * 0.6f, {22, 20, 20, (unsigned char)(230 * (1 - t * t))});
            break;
        }
        case FxKind::Explosion: case FxKind::DeckHit:
            addPuff(F, e.pos, e.size * (0.5f + t), {255, 190, 90, (unsigned char)(255 * (1 - t))}, true);
            addPuff(F, e.pos + V3{0, e.size * t, 0}, e.size * (0.8f + 1.5f * t), {40, 36, 34, (unsigned char)(200 * (1 - t))});
            break;
        case FxKind::Fireball:
            addPuff(F, e.pos, e.size * (0.6f + 0.6f * t), mix(Color{255, 220, 120, 255}, Color{200, 60, 20, 0}, t), true);
            addPuff(F, e.pos + V3{0, e.size * t * 1.5f, 0}, e.size * (0.7f + 1.8f * t), {30, 28, 26, (unsigned char)(210 * (1 - t))});
            break;
        case FxKind::HitSpark: case FxKind::MuzzleFlash:
            addPuff(F, e.pos, e.size * (1 - t * 0.5f), {255, 230, 150, (unsigned char)(255 * (1 - t))}, true);
            break;
        case FxKind::Smoke:
            addPuff(F, e.pos, e.size * (0.5f + t), {90, 90, 90, (unsigned char)(160 * (1 - t))});
            break;
        case FxKind::Splash: case FxKind::BigSplash: case FxKind::WaterImpact: {
            const float h = e.size * (e.kind == FxKind::BigSplash ? 3.5f : 2.0f) * std::sin(std::min(1.0f, t * 1.6f) * kPi * 0.5f) * (1 - t * 0.4f);
            const V3 base = V3{e.pos.x, 0, e.pos.z} - O;
            if (!F.visible(base, h + e.size)) break;
            Color c{236, 240, 244, (unsigned char)(220 * (1 - t))};
            F.spr.push_back({len(base), 2, base, base + V3{0, std::max(h, 0.5f), 0}, e.size, c, false});
            break;
        }
        }
    }
    // tracers
    for (const Projectile& p : w.bullets) {
        if (!p.alive) continue;
        const AmmoDef& ad = ammoDef(p.kind);
        if (!ad.tracer) continue;
        const V3 a = p.pos - O, b = a - norm(p.vel) * std::min(len(p.vel) * 0.03f, 24.0f);
        const float d = len(a);
        if (d > 6000 || !F.visible(a, 30)) continue;
        Color c = p.side == Nation::USN ? Color{255, 120, 60, 235} : Color{255, 235, 170, 235};
        if (p.kind == A_BOFORS || p.kind == A_OERLIKON) c = {255, 95, 70, 235};
        F.spr.push_back({d, 1, a, b, std::max(0.07f, d * 0.0011f), c, true});
    }
    // muzzle flashes of aircraft guns and bullet holes on nearby aircraft
    for (const auto& ap : w.aircraft) {
        const Aircraft& a = *ap;
        const V3 rel = a.pos - O;
        if (len(rel) > 1500 || !a.alive()) continue;
        if (a.ctl.fire && a.status == Status::Flying)
            for (size_t g = 0; g < a.def->guns.size(); ++g)
                if (a.gunUsable(int(g)) && a.gunCooldown[g] > 0 && (int(w.time * 60) + int(g)) % 2 == 0)
                    addPuff(F, a.toWorld(a.def->guns[g].pos + V3{0.3f, 0, 0}), a.def->guns[g].rof > 14 ? 0.35f : 0.5f, {255, 210, 120, 220}, true);
        if (len(rel) > 160) continue;
        const AircraftModel& M = aircraftModel(a.def->type);
        const V3 camB = a.toBody(O);
        const size_t first = a.marks.size() > 160 ? a.marks.size() - 160 : 0;
        for (size_t k = first; k < a.marks.size(); ++k) {
            const HitMark& hm = a.marks[k];
            if (hm.part >= 0 && a.parts[hm.part].detached) continue;
            V3 bp = hm.pos;
            // lift the mark to the skin on the side facing the eye
            const PartKind kind = hm.part >= 0 ? a.def->parts[hm.part].kind : PartKind::Fuselage;
            if (kind == PartKind::Panel || kind == PartKind::ControlSurface || kind == PartKind::FuelTank) {
                const float side = camB.y > bp.y ? 1.0f : -1.0f;
                bp.y += side * 0.16f;
            } else {
                const V3 radial = norm(V3{0, camB.y - bp.y, camB.z - bp.z});
                const Box& bx = hm.part >= 0 ? a.def->parts[hm.part].box : a.def->parts[P_FUS_FWD].box;
                bp = V3{bp.x, 0, 0} + radial * (std::max(bx.hi.y - bx.lo.y, bx.hi.z - bx.lo.z) * 0.5f + 0.03f);
            }
            (void)M;
            const float sz = std::max(hm.size, 0.05f) * (hm.burn ? 1.0f : 0.8f);
            addPuff(F, a.toWorld(bp), sz, hm.burn ? Color{20, 16, 14, 230} : Color{12, 12, 12, 255});
        }
    }
    {
        static MeshB tb; tb.clear();
        emitSprites(tb, F);
        rlDisableDepthMask();
        if (!tb.empty()) DrawMesh(tb.view(), m, MatrixIdentity());
        rlEnableDepthMask();
    }
    EndMode3D();
    return F.inCloud;
}

} // namespace gfx
