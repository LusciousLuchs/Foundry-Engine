// Procedural models. Aircraft are built from the same Shape numbers the simulation uses, one mesh per damage
// part, so a part the damage model detaches disappears from the airframe and can be drawn tumbling away as debris,
// and the control surfaces, flaps, gear, hook and propeller are separate pieces animated about their hinges.
#include "Gfx.hpp"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>

namespace gfx {
using namespace pac;

// ================= mesh builder =================
void MeshB::tri(V3 a, V3 b, V3 c, Color k) {
    V3 n = norm(cross(b - a, c - a));
    if (dot(n, n) < 0.5f) n = {0, 1, 0};
    vert(a, n, k); vert(b, n, k); vert(c, n, k);
}
void MeshB::triN(V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, Color k) { vert(a, na, k); vert(b, nb, k); vert(c, nc, k); }
void MeshB::triU(V3 a, V3 b, V3 c, Color ka, Color kb, Color kc) { vert(a, {}, ka); vert(b, {}, kb); vert(c, {}, kc); }
void MeshB::box(V3 lo, V3 hi, Color k) {
    V3 v[8];
    for (int i = 0; i < 8; ++i) v[i] = {(i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z};
    quad(v[1], v[3], v[7], v[5], k); quad(v[0], v[4], v[6], v[2], k);
    quad(v[2], v[6], v[7], v[3], k); quad(v[0], v[1], v[5], v[4], k);
    quad(v[4], v[5], v[7], v[6], k); quad(v[0], v[2], v[3], v[1], k);
}
void MeshB::boxAt(V3 c, V3 h, V3 ax, V3 ay, V3 az, Color k) {
    V3 v[8];
    for (int i = 0; i < 8; ++i)
        v[i] = c + ax * ((i & 1) ? h.x : -h.x) + ay * ((i & 2) ? h.y : -h.y) + az * ((i & 4) ? h.z : -h.z);
    quad(v[1], v[3], v[7], v[5], k); quad(v[0], v[4], v[6], v[2], k);
    quad(v[2], v[6], v[7], v[3], k); quad(v[0], v[1], v[5], v[4], k);
    quad(v[4], v[5], v[7], v[6], k); quad(v[0], v[2], v[3], v[1], k);
}
static void basisFor(V3 n, V3& u, V3& v) {
    u = std::fabs(n.y) < 0.9f ? norm(cross(n, {0, 1, 0})) : norm(cross(n, {1, 0, 0}));
    v = cross(u, n);
}
void MeshB::cylinder(V3 a, V3 b, float ra, float rb, int seg, Color k, bool caps) {
    V3 ax = norm(b - a), u, v; basisFor(ax, u, v);
    for (int i = 0; i < seg; ++i) {
        float t0 = 2 * kPi * float(i) / float(seg), t1 = 2 * kPi * float(i + 1) / float(seg);
        V3 d0 = u * std::cos(t0) + v * std::sin(t0), d1 = u * std::cos(t1) + v * std::sin(t1);
        triN(a + d0 * ra, b + d0 * rb, b + d1 * rb, d0, d0, d1, k);
        triN(a + d0 * ra, b + d1 * rb, a + d1 * ra, d0, d1, d1, k);
        if (caps) {
            if (ra > 0) triN(a, a + d1 * ra, a + d0 * ra, -ax, -ax, -ax, k);
            if (rb > 0) triN(b, b + d0 * rb, b + d1 * rb, ax, ax, ax, k);
        }
    }
}
void MeshB::disc(V3 c, V3 n, float r, int seg, Color k, float offset) {
    V3 u, v; basisFor(n, u, v); c = c + n * offset;
    for (int i = 0; i < seg; ++i) {
        float t0 = 2 * kPi * float(i) / float(seg), t1 = 2 * kPi * float(i + 1) / float(seg);
        triN(c, c + (u * std::cos(t0) + v * std::sin(t0)) * r, c + (u * std::cos(t1) + v * std::sin(t1)) * r, n, n, n, k);
    }
}
Mesh MeshB::build() const {
    Mesh m{};
    m.vertexCount = int(pos.size() / 3); m.triangleCount = m.vertexCount / 3;
    m.vertices = (float*)std::malloc(pos.size() * sizeof(float)); std::memcpy(m.vertices, pos.data(), pos.size() * sizeof(float));
    m.normals = (float*)std::malloc(nrm.size() * sizeof(float)); std::memcpy(m.normals, nrm.data(), nrm.size() * sizeof(float));
    m.colors = (unsigned char*)std::malloc(col.size()); std::memcpy(m.colors, col.data(), col.size());
    return m;
}

// ================= aircraft =================
namespace {

// NACA 4-digit half-thickness for thickness ratio 1
float halfThick(float f) {
    f = clampf(f, 0, 1);
    return 5.0f * (0.2969f * std::sqrt(f) - 0.126f * f - 0.3516f * f * f + 0.2843f * f * f * f - 0.1015f * f * f * f * f);
}

struct Section { V3 le, chord, n; float t; float up = 1.1f, lo = 0.8f; };   // chord: LE->TE vector; t: thickness (m)
V3 secPt(const Section& s, float f, bool upper) {
    return s.le + s.chord * f + s.n * ((upper ? s.up : -s.lo) * halfThick(f) * s.t);
}

const float kFracs[] = {0.0f, 0.03f, 0.1f, 0.2f, 0.32f, 0.45f, 0.6f, 0.75f, 0.88f, 1.0f};

// A lifting-surface strip between two sections over chord fractions [f0, f1]; closes cut faces and both ends.
void strip(MeshB& m, const Section& A, const Section& B, float f0, float f1, Color top, Color bot, bool capA = true, bool capB = true) {
    std::vector<float> fs; fs.push_back(f0);
    for (float f : kFracs) if (f > f0 + 0.01f && f < f1 - 0.01f) fs.push_back(f);
    fs.push_back(f1);
    for (size_t i = 0; i + 1 < fs.size(); ++i) {
        m.quad(secPt(A, fs[i], true), secPt(B, fs[i], true), secPt(B, fs[i + 1], true), secPt(A, fs[i + 1], true), top);
        m.quad(secPt(A, fs[i], false), secPt(A, fs[i + 1], false), secPt(B, fs[i + 1], false), secPt(B, fs[i], false), bot);
    }
    if (f0 > 0.001f) m.quad(secPt(A, f0, true), secPt(A, f0, false), secPt(B, f0, false), secPt(B, f0, true), bot);
    if (f1 < 0.999f || true) m.quad(secPt(A, f1, true), secPt(B, f1, true), secPt(B, f1, false), secPt(A, f1, false), bot);
    auto cap = [&](const Section& S) {
        V3 c = S.le + S.chord * ((f0 + f1) * 0.5f);
        for (size_t i = 0; i + 1 < fs.size(); ++i) {
            m.tri(c, secPt(S, fs[i], true), secPt(S, fs[i + 1], true), top);
            m.tri(c, secPt(S, fs[i + 1], false), secPt(S, fs[i], false), bot);
        }
    };
    if (capA) cap(A);
    if (capB) cap(B);
}

struct FusStation { float x, hw, top, bot; };

struct Builder {
    const AircraftDef& d; const Shape& s;
    std::deque<std::pair<Piece, MeshB>> out;   // deque: references stay valid as pieces are added
    Color top, bot, cowl, metal{120, 122, 128, 255}, dark{28, 28, 30, 255}, rubber{22, 22, 22, 255}, glass{150, 175, 195, 90};
    Color frame;
    std::vector<FusStation> st;
    float split;

    explicit Builder(const AircraftDef& def) : d(def), s(def.shape) {
        top = rgb(s.colorTop); bot = rgb(s.colorBottom);
        cowl = d.nation == Nation::IJN ? Color{30, 32, 34, 255} : top;
        frame = d.nation == Nation::IJN ? top : Color{36, 46, 66, 255};
        split = s.cockpitX - 0.6f;
    }
    MeshB& piece(int part, Anim anim = Anim::None, V3 pivot = {}, V3 axis = {0, 0, 1}) {
        for (auto& [p, m] : out) if (p.part == part && p.anim == anim && len(p.pivot - pivot) < 1e-4f) return m;
        Piece p; p.part = part; p.anim = anim; p.pivot = pivot; p.axis = norm(axis);
        out.push_back({p, MeshB{}});
        return out.back().second;
    }
    Color paintAt(float y, bool upperSurface) const {
        if (d.nation == Nation::USN) return top;
        return upperSurface && y > -0.05f ? top : bot;
    }

    // ---- fuselage ----
    FusStation fusAt(float x) const {
        if (x >= st.front().x) return st.front();
        if (x <= st.back().x) return st.back();
        for (size_t i = 0; i + 1 < st.size(); ++i)
            if (x <= st[i].x && x >= st[i + 1].x) {
                const float t = (st[i].x - x) / std::max(1e-4f, st[i].x - st[i + 1].x);
                return {x, lerpf(st[i].hw, st[i + 1].hw, t), lerpf(st[i].top, st[i + 1].top, t), lerpf(st[i].bot, st[i + 1].bot, t)};
            }
        return st.back();
    }
    static V3 ring(const FusStation& f, float th) {
        const float c = std::cos(th), sn = std::sin(th);
        // ellipse blended toward a rounded box (radial engines and slab-sided fuselages)
        const float bc = (c >= 0 ? 1.0f : -1.0f) * std::pow(std::fabs(c), 0.75f), bs = (sn >= 0 ? 1.0f : -1.0f) * std::pow(std::fabs(sn), 0.75f);
        const float cc = lerpf(c, bc, 0.35f), ss = lerpf(sn, bs, 0.35f);
        return {f.x, ss >= 0 ? f.top * ss : -f.bot * ss, f.hw * cc};
    }
    void fuselage() {
        const float engBack = s.noseX - 0.25f - s.engineLen;
        const bool f6f = d.type == Type::F6F;
        st = {
            {s.noseX, s.cowlR * 0.86f, s.cowlR * 0.86f, -s.cowlR * 0.86f},
            {s.noseX - 0.25f, s.cowlR, s.cowlR, -s.cowlR * (f6f ? 1.15f : 1.0f)},
            {engBack + 0.2f, std::max(s.cowlR * 0.98f, s.fusHalfW), s.cowlR * 0.98f, f6f ? s.fusBot * 0.98f : -s.cowlR * 1.0f},
            {s.cockpitX + 0.7f, s.fusHalfW, std::min(s.fusTop * 0.86f, s.eyeY - 0.3f), s.fusBot},
            {split, s.fusHalfW * 0.95f, s.fusTop * 0.76f, s.fusBot * 0.95f},
            {split - 0.8f, s.fusHalfW * 0.85f, s.fusTop * 0.8f, s.fusBot * 0.82f},
            {(split + s.tailX) * 0.5f, s.fusHalfW * 0.6f, s.fusTop * 0.58f, s.fusBot * 0.5f},
            {s.tailX + 0.7f, 0.2f, 0.42f, -0.12f},
            {s.tailX, 0.05f, 0.34f, 0.12f},
        };
        const int N = 18;
        for (size_t i = 0; i + 1 < st.size(); ++i) {
            const FusStation& A = st[i]; const FusStation& B = st[i + 1];
            const float mid = (A.x + B.x) * 0.5f;
            const int part = mid > engBack + 0.2f ? P_ENGINE : mid > split ? P_FUS_FWD : P_FUS_AFT;
            MeshB& m = piece(part);
            const bool isCowl = part == P_ENGINE;
            for (int k = 0; k < N; ++k) {
                const float t0 = 2 * kPi * float(k) / float(N), t1 = 2 * kPi * float(k + 1) / float(N);
                V3 a0 = ring(A, t0), a1 = ring(A, t1), b0 = ring(B, t0), b1 = ring(B, t1);
                auto nrm = [&](V3 p) { return norm(V3{0, p.y - (A.top + A.bot) * 0.25f, p.z}); };
                const float ym = (a0.y + a1.y + b0.y + b1.y) * 0.25f;
                Color c = isCowl ? cowl : paintAt(ym, ym > 0);
                m.triN(a0, b0, b1, nrm(a0), nrm(b0), nrm(b1), c);
                m.triN(a0, b1, a1, nrm(a0), nrm(b1), nrm(a1), c);
            }
        }
        // cowl front: dark intake with the cylinder bank behind it
        MeshB& e = piece(P_ENGINE);
        e.disc({s.noseX, 0, 0}, {1, 0, 0}, s.cowlR * 0.86f, 20, dark, -0.02f);
        e.disc({s.noseX - 0.15f, 0, 0}, {1, 0, 0}, s.cowlR * 0.72f, 14, {70, 70, 74, 255}, 0.0f);
        // exhaust stubs either side
        for (int sd = -1; sd <= 1; sd += 2)
            for (int k = 0; k < 3; ++k)
                e.box({engBack + 0.3f + 0.22f * float(k), -0.15f - 0.12f * float(k), float(sd) * (s.cowlR + 0.02f) - 0.06f},
                      {engBack + 0.45f + 0.22f * float(k), -0.07f - 0.12f * float(k), float(sd) * (s.cowlR + 0.02f) + 0.06f}, dark);
        // tail cone cap
        piece(P_FUS_AFT).disc({s.tailX, 0.23f, 0}, {-1, 0, 0}, 0.06f, 6, paintAt(0.2f, true));
    }

    void canopy() {
        const bool val = d.type == Type::D3A;
        const float x0 = s.cockpitX + 0.68f, x1 = val ? s.cockpitX - 2.3f : s.cockpitX - 0.95f;
        const float sill = s.fusTop * 0.78f, peak = s.eyeY + 0.3f;
        MeshB& g = piece(P_FUS_FWD, Anim::Glass);
        MeshB& fr = piece(P_FUS_FWD);
        const int N = 10, M = 8;
        auto prof = [&](float u) {   // 0 front .. 1 rear: windscreen rises, long top, tail-off
            float h = u < 0.18f ? smooth01(u / 0.18f) : u > 0.8f ? 1.0f - smooth01((u - 0.8f) / 0.2f) * (val ? 0.35f : 0.75f) : 1.0f;
            return std::max(0.02f, h);
        };
        auto pt = [&](float u, float th, float grow) {
            const float x = lerpf(x0, x1, u), h = prof(u) * (peak - sill), w = 0.32f + 0.06f * prof(u);
            return V3{x, sill + std::sin(th) * h * grow, std::cos(th) * w * grow};
        };
        for (int i = 0; i < M; ++i)
            for (int k = 0; k < N; ++k) {
                const float u0 = float(i) / M, u1 = float(i + 1) / M, t0 = kPi * float(k) / N, t1 = kPi * float(k + 1) / N;
                g.quad(pt(u0, t0, 1), pt(u1, t0, 1), pt(u1, t1, 1), pt(u0, t1, 1), glass);
            }
        // frames: windscreen bow, sliding-hood hoops, rear frame
        std::vector<float> hoops = {0.02f, 0.18f, 0.5f, 0.82f};
        if (val) hoops = {0.02f, 0.14f, 0.32f, 0.5f, 0.68f, 0.86f};
        for (float u : hoops)
            for (int k = 0; k < N; ++k) {
                const float t0 = kPi * float(k) / N, t1 = kPi * float(k + 1) / N;
                fr.quad(pt(u, t0, 1.02f), pt(u + 0.025f, t0, 1.02f), pt(u + 0.025f, t1, 1.02f), pt(u, t1, 1.02f), frame);
            }
        // pilot: leather helmet, shoulders
        MeshB& pl = piece(P_PILOT, Anim::PilotHead);
        pl.cylinder({s.cockpitX - 0.05f, s.eyeY - 0.2f, 0}, {s.cockpitX - 0.05f, s.eyeY + 0.12f, 0}, 0.12f, 0.1f, 8, {92, 64, 40, 255});
        pl.box({s.cockpitX - 0.2f, s.eyeY - 0.5f, -0.22f}, {s.cockpitX + 0.05f, s.eyeY - 0.22f, 0.22f}, {96, 86, 60, 255});
        if (val) {
            MeshB& gn = piece(P_GUNNER, Anim::GunnerHead);
            const float gx = s.cockpitX - 1.6f;
            gn.cylinder({gx, s.eyeY - 0.25f, 0}, {gx, s.eyeY + 0.05f, 0}, 0.12f, 0.1f, 8, {92, 64, 40, 255});
            MeshB& gg = piece(P_GUNNER, Anim::GunnerGun, {gx - 0.4f, s.eyeY - 0.05f, 0}, {0, 1, 0});
            gg.cylinder({gx - 0.4f, s.eyeY - 0.05f, 0}, {gx - 1.4f, s.eyeY + 0.05f, 0}, 0.025f, 0.02f, 5, dark);
            gg.box({gx - 0.75f, s.eyeY - 0.12f, -0.05f}, {gx - 0.45f, s.eyeY, 0.05f}, dark);
        }
    }

    // ---- wings ----
    Section wingSec(float z) const {
        const float c = s.chordAt(z), a = std::fabs(z);
        const float dih = a > s.innerSpan ? s.dihedralOuter : s.dihedralInner, sg = z < 0 ? -1.0f : 1.0f;
        Section S;
        S.le = {s.leAt(z), s.wingYAt(z), z};
        S.chord = {-c, 0, 0};
        S.n = norm(V3{0, std::cos(dih), -sg * std::sin(dih)});
        S.t = c * lerpf(0.16f, 0.09f, a / s.semiSpan);
        return S;
    }
    void insigniaAt(MeshB& m, V3 c, V3 n, V3 u, V3 v, float r) {
        // u: insignia "right", v: insignia "up"; n: outward normal
        auto P = [&](float x, float y) { return c + n * 0.012f + u * x + v * y; };
        auto fan = [&](float cx, float cy, float rr, int seg, Color k, float lift) {
            for (int i = 0; i < seg; ++i) {
                float t0 = 2 * kPi * float(i) / float(seg), t1 = 2 * kPi * float(i + 1) / float(seg);
                V3 a = P(cx, cy) + n * lift, b = P(cx + std::cos(t0) * rr, cy + std::sin(t0) * rr) + n * lift,
                   e = P(cx + std::cos(t1) * rr, cy + std::sin(t1) * rr) + n * lift;
                m.triN(a, b, e, n, n, n, k);
            }
        };
        if (d.nation == Nation::IJN) {
            fan(0, 0, r * 1.12f, 22, {235, 235, 230, 255}, 0);
            fan(0, 0, r, 22, {190, 30, 32, 255}, 0.004f);
            return;
        }
        const Color blue{24, 36, 84, 255}, white{235, 235, 235, 255};
        auto rect = [&](float x0, float y0, float x1, float y1, Color k, float lift) {
            V3 a = P(x0, y0) + n * lift, b = P(x1, y0) + n * lift, e = P(x1, y1) + n * lift, f = P(x0, y1) + n * lift;
            m.triN(a, b, e, n, n, n, k); m.triN(a, e, f, n, n, n, k);
        };
        rect(-2.05f * r, -0.42f * r, 2.05f * r, 0.42f * r, blue, 0);
        rect(-1.95f * r, -0.32f * r, 1.95f * r, 0.32f * r, white, 0.002f);
        fan(0, 0, r, 20, blue, 0.004f);
        // five-pointed star
        for (int i = 0; i < 5; ++i) {
            const float a0 = kPi * 0.5f + 2 * kPi * float(i) / 5, a1 = a0 + kPi / 5, am = a0 - kPi / 5;
            const float ro = r * 0.98f, ri = r * 0.38f;
            V3 C = P(0, 0) + n * 0.006f;
            V3 tip = P(std::cos(a0) * ro, std::sin(a0) * ro) + n * 0.006f;
            V3 i1 = P(std::cos(a1) * ri, std::sin(a1) * ri) + n * 0.006f, i0 = P(std::cos(am) * ri, std::sin(am) * ri) + n * 0.006f;
            m.triN(C, i0, tip, n, n, n, white); m.triN(C, tip, i1, n, n, n, white);
        }
    }
    void wings() {
        for (int side = 0; side < 2; ++side) {
            const float sg = side == 0 ? -1.0f : 1.0f;
            const int inner = side == 0 ? P_WING_IN_L : P_WING_IN_R, outer = side == 0 ? P_WING_OUT_L : P_WING_OUT_R;
            const int ail = side == 0 ? P_AIL_L : P_AIL_R;
            const float zb = s.innerSpan, zt = s.semiSpan, za = zb + (zt - zb) * 0.35f, ze = zt - 0.25f;
            Color ut = paintAt(1, true), lb = bot;
            if (d.nation == Nation::USN) lb = top;
            // inner panel (through the fuselage)
            MeshB& mi = piece(inner);
            strip(mi, wingSec(0.0f), wingSec(sg * zb), 0, 1, ut, lb);
            if (d.nation == Nation::IJN) {   // yellow IFF strip on the inboard leading edges
                Section A = wingSec(sg * (s.fusHalfW + 0.05f)), B = wingSec(sg * (zb - 0.1f));
                A.t *= 1.04f; B.t *= 1.04f; A.up = B.up = 1.12f; A.lo = B.lo = 0.82f;
                strip(mi, A, B, 0, 0.08f, {214, 170, 40, 255}, {214, 170, 40, 255}, false, false);
            }
            // outer panel with the aileron cut-out
            MeshB& mo = piece(outer);
            strip(mo, wingSec(sg * zb), wingSec(sg * za), 0, 1, ut, lb);
            strip(mo, wingSec(sg * za), wingSec(sg * ze), 0, 0.75f, ut, lb);
            strip(mo, wingSec(sg * ze), wingSec(sg * zt), 0, 1, ut, lb);
            // rounded tip
            {
                Section T = wingSec(sg * zt), T2 = T;
                T2.le = T.le + V3{-T.chord.x * -0.12f, 0, sg * 0.18f}; T2.chord = T.chord * 0.7f; T2.t = T.t * 0.5f;
                strip(mo, T, T2, 0, 1, ut, lb);
            }
            // aileron: pivot on the hinge line, axis toward +z so a positive angle moves the trailing edge down
            {
                Section A = wingSec(sg * za), B = wingSec(sg * ze);
                const V3 ha = A.le + A.chord * 0.75f, hb = B.le + B.chord * 0.75f;
                V3 axis = side == 0 ? ha - hb : hb - ha;
                MeshB& m = piece(ail, side == 0 ? Anim::AileronL : Anim::AileronR, ha, axis);
                strip(m, A, B, 0.755f, 1.0f, ut, lb);
            }
            // split flaps under the trailing edge, inner and outer
            for (int seg = 0; seg < 2; ++seg) {
                const float z0 = seg == 0 ? s.fusHalfW : zb, z1 = seg == 0 ? zb : za - 0.05f;
                Section A = wingSec(sg * z0), B = wingSec(sg * z1);
                const V3 ha = secPt(A, 0.72f, false) + A.n * -0.01f, hb = secPt(B, 0.72f, false) + B.n * -0.01f;
                const V3 ta = secPt(A, 0.97f, false) + A.n * -0.01f, tb = secPt(B, 0.97f, false) + B.n * -0.01f;
                V3 axis = side == 0 ? ha - hb : hb - ha;
                MeshB& m = piece(seg == 0 ? inner : outer, side == 0 ? Anim::FlapL : Anim::FlapR, ha, axis);
                m.quad(ha, hb, tb, ta, {150, 150, 150, 255});
                m.quad(ha + A.n * -0.03f, ta + A.n * -0.03f, tb + B.n * -0.03f, hb + B.n * -0.03f, lb);
            }
            // insignia
            {
                const float zi = sg * (zb + (zt - zb) * 0.5f);
                Section S = wingSec(zi);
                const float r = std::min(0.62f, s.chordAt(zi) * 0.28f);
                const V3 span = norm(cross(S.n, V3{1, 0, 0}));   // outboard-ish direction on the surface
                if (d.nation == Nation::IJN || side == 0)
                    insigniaAt(mo, secPt(S, 0.38f, true), S.n, span * sg * -1.0f * -1.0f, V3{1, 0, 0}, r);
                if (d.nation == Nation::IJN || side == 1)
                    insigniaAt(mo, secPt(S, 0.38f, false), -S.n, span, V3{1, 0, 0}, r);
            }
            // wing guns: barrels proud of the leading edge
            for (const GunDef& g : d.guns)
                if (g.part == (side == 0 ? P_GUNS_L : P_GUNS_R)) {
                    const float le = s.leAt(g.pos.z);
                    piece(g.part).cylinder({le - 0.4f, g.pos.y, g.pos.z}, {std::max(le + 0.18f, g.pos.x), g.pos.y, g.pos.z},
                                           0.03f, 0.025f, 6, dark);
                }
            // dive brakes (D3A): lattice plates under the wings, hinged at their leading edge
            if (d.diveBrakeCdA > 0) {
                const float z0 = sg * 1.3f, z1 = sg * (zb + 0.8f);
                Section A = wingSec(z0), B = wingSec(z1);
                const V3 ha = secPt(A, 0.3f, false) + A.n * -0.02f, hb = secPt(B, 0.3f, false) + B.n * -0.02f;
                const V3 ta = secPt(A, 0.42f, false) + A.n * -0.02f, tb = secPt(B, 0.42f, false) + B.n * -0.02f;
                V3 axis = side == 0 ? ha - hb : hb - ha;
                MeshB& m = piece(side == 0 ? inner : outer, Anim::DiveBrake, ha, axis);
                m.quad(ha, hb, tb, ta, {60, 60, 58, 255});
            }
        }
        // cowl guns
        for (const GunDef& g : d.guns)
            if (g.part == P_GUNS_COWL)
                piece(P_GUNS_COWL).cylinder({g.pos.x - 0.6f, g.pos.y, g.pos.z}, {g.pos.x, g.pos.y, g.pos.z}, 0.025f, 0.02f, 5, dark);
    }

    // ---- tail ----
    void tail() {
        auto stabSec = [&](float z) {
            const float a = std::fabs(z), c = lerpf(s.stabRoot, s.stabTip, a / s.stabSemi);
            Section S; S.le = {s.stabLE - (s.stabRoot - c) * 0.45f, s.stabY, z}; S.chord = {-c, 0, 0}; S.n = {0, 1, 0};
            S.t = c * 0.1f; S.up = S.lo = 1.0f;
            return S;
        };
        for (int side = 0; side < 2; ++side) {
            const float sg = side == 0 ? -1.0f : 1.0f;
            const int stab = side == 0 ? P_STAB_L : P_STAB_R, elev = side == 0 ? P_ELEV_L : P_ELEV_R;
            Color ut = paintAt(1, true), lb = d.nation == Nation::USN ? top : bot;
            strip(piece(stab), stabSec(0), stabSec(sg * s.stabSemi), 0, 0.6f, ut, lb);
            Section A = stabSec(sg * 0.25f), B = stabSec(sg * (s.stabSemi - 0.05f));
            const V3 ha = A.le + A.chord * 0.6f, hb = B.le + B.chord * 0.6f;
            V3 axis = side == 0 ? ha - hb : hb - ha;
            strip(piece(elev, Anim::Elevator, ha, axis), A, B, 0.605f, 1.0f, ut, lb);
        }
        // fin + rudder
        const float xh = s.tailX + 0.1f + s.finChord * 0.4f;   // rudder hinge
        const float y0 = 0.25f, y1 = 0.3f + s.finH;
        Section F0, F1;
        F0.le = {s.tailX + 0.1f + s.finChord, y0, 0}; F0.chord = {xh - F0.le.x, 0, 0}; F0.n = {0, 0, 1}; F0.t = s.finChord * 0.11f; F0.up = F0.lo = 1.0f;
        F1.le = {xh + s.finChord * 0.22f, y1 - 0.15f, 0}; F1.chord = {xh - F1.le.x, 0, 0}; F1.n = {0, 0, 1}; F1.t = s.finChord * 0.05f; F1.up = F1.lo = 1.0f;
        Color fc = paintAt(1, true);
        strip(piece(P_FIN), F0, F1, 0, 1, fc, fc);
        Section R0, R1;
        R0.le = {xh, 0.15f, 0}; R0.chord = {(s.tailX - 0.05f) - xh, 0, 0}; R0.n = {0, 0, 1}; R0.t = 0.12f; R0.up = R0.lo = 0.6f;
        R1 = R0; R1.le.y = y1; R1.chord = R0.chord * 0.75f; R1.t = 0.06f;
        strip(piece(P_RUDDER, Anim::Rudder, {xh, 0, 0}, {0, 1, 0}), R0, R1, 0, 1, fc, fc);
        if (d.nation == Nation::IJN) {   // tail code band
            piece(P_FIN).quad({xh + 0.05f, y0 + 0.5f, 0.07f}, {xh + s.finChord * 0.5f, y0 + 0.5f, 0.07f},
                               {xh + s.finChord * 0.45f, y0 + 0.75f, 0.07f}, {xh + 0.05f, y0 + 0.75f, 0.07f}, {225, 225, 220, 255});
        }
    }

    // ---- gear, hook, prop, stores ----
    void gear() {
        const float wr = d.type == Type::F6F ? 0.42f : 0.33f;
        for (int side = 0; side < 2; ++side) {
            const float sg = side == 0 ? -1.0f : 1.0f;
            const int gp = side == 0 ? P_GEAR_L : P_GEAR_R;
            const V3 topP{s.mainGearX, s.wingYAt(sg * s.gearTrack * 0.5f), sg * s.gearTrack * 0.5f};
            const V3 hub{s.mainGearX, s.gearY + wr, sg * s.gearTrack * 0.5f};
            Anim an = d.fixedGear ? Anim::None : side == 0 ? Anim::GearL : Anim::GearR;
            V3 axis = d.type == Type::F6F ? V3{0, 0, 1} : V3{1, 0, 0};
            MeshB& m = piece(gp, an, topP, axis);
            m.cylinder(topP, hub + V3{0, 0.05f, 0}, 0.07f, 0.06f, 6, metal);
            m.cylinder(hub + V3{0, 0, -0.1f}, hub + V3{0, 0, 0.1f}, wr, wr, 14, rubber);
            m.cylinder(hub + V3{0, 0, -0.105f}, hub + V3{0, 0, 0.105f}, wr * 0.45f, wr * 0.45f, 10, metal, true);
            if (d.fixedGear) {   // Val's wheel spats
                m.cylinder(hub + V3{0.9f, 0.05f, 0}, hub + V3{0.1f, 0.1f, 0}, 0.05f, 0.24f, 10, bot, false);
                m.cylinder(hub + V3{0.1f, 0.1f, 0}, hub + V3{-0.7f, 0.15f, 0}, 0.24f, 0.05f, 10, bot, false);
                m.cylinder(topP, hub + V3{0.1f, 0.3f, 0}, 0.16f, 0.2f, 8, bot);
            } else {
                // gear door on the outboard side of the leg
                m.box(V3{s.mainGearX - 0.28f, s.gearY + wr + 0.1f, sg * (s.gearTrack * 0.5f + 0.16f)} + V3{0, 0, side == 0 ? -0.015f : 0},
                      V3{s.mainGearX + 0.28f, topP.y - 0.1f, sg * (s.gearTrack * 0.5f + 0.16f)} + V3{0, 0, side == 0 ? 0 : 0.015f}, top);
            }
        }
        MeshB& t = piece(P_FUS_AFT);
        const V3 tw{s.tailGearX, s.tailGearY + 0.14f, 0};
        t.cylinder({s.tailGearX + 0.25f, 0.0f, 0}, tw, 0.04f, 0.035f, 5, metal);
        t.cylinder(tw + V3{0, 0, -0.05f}, tw + V3{0, 0, 0.05f}, 0.14f, 0.14f, 10, rubber);
        if (d.hasHook) {
            const V3 pivot = d.hookPoint + V3{0.9f, 0.5f, 0};
            MeshB& h = piece(P_HOOK, Anim::Hook, pivot, {0, 0, 1});
            h.cylinder(pivot, d.hookPoint + V3{0.05f, 0.03f, 0}, 0.035f, 0.03f, 5, {40, 40, 40, 255});
            h.box(d.hookPoint + V3{-0.08f, -0.03f, -0.05f}, d.hookPoint + V3{0.08f, 0.07f, 0.05f}, {210, 200, 60, 255});
        }
    }
    void prop() {
        const V3 hub{s.propX, 0, 0};
        MeshB& p = piece(P_PROP, Anim::Prop, hub, {1, 0, 0});
        p.cylinder(hub + V3{-0.15f, 0, 0}, hub + V3{0.42f, 0, 0}, 0.3f, 0.02f, 12, d.nation == Nation::IJN ? Color{60, 50, 40, 255} : Color{40, 40, 44, 255});
        const Color blade{30, 30, 32, 255}, tip{220, 190, 40, 255};
        for (int b = 0; b < s.blades; ++b) {
            const float ang = 2 * kPi * float(b) / float(s.blades);
            const V3 r{0, std::cos(ang), std::sin(ang)}, t{0, -std::sin(ang), std::cos(ang)};
            const V3 pitchT = norm(t * 0.9f + V3{1, 0, 0} * 0.42f);
            const float R = s.propR;
            p.boxAt(hub + r * (0.2f + (R * 0.88f - 0.2f) * 0.5f), {0.04f, (R * 0.88f - 0.2f) * 0.5f, 0.12f}, cross(r, pitchT), r, pitchT, blade);
            p.boxAt(hub + r * (R * 0.94f), {0.035f, R * 0.06f, 0.1f}, cross(r, pitchT), r, pitchT, tip);
        }
        MeshB& disc = piece(P_PROP, Anim::PropDisc, hub, {1, 0, 0});
        const int seg = 28;
        for (int i = 0; i < seg; ++i) {   // unlit translucent disc: drawn only when the prop spins
            const float t0 = 2 * kPi * float(i) / seg, t1 = 2 * kPi * float(i + 1) / seg;
            const Color c0{90, 90, 92, 60}, c1{200, 180, 60, 45};
            disc.triU(hub + V3{0.02f, std::cos(t0) * 0.3f, std::sin(t0) * 0.3f}, hub + V3{0.02f, std::cos(t0) * s.propR, std::sin(t0) * s.propR},
                      hub + V3{0.02f, std::cos(t1) * s.propR, std::sin(t1) * s.propR}, c0, c1, c1);
            disc.triU(hub + V3{0.02f, std::cos(t0) * 0.3f, std::sin(t0) * 0.3f}, hub + V3{0.02f, std::cos(t1) * s.propR, std::sin(t1) * s.propR},
                      hub + V3{0.02f, std::cos(t1) * 0.3f, std::sin(t1) * 0.3f}, c0, c1, c0);
        }
    }
    void stores() {
        if (d.bombKg > 0) {
            const Box& b = d.parts[P_BOMB].box;
            const V3 c = center(b);
            MeshB& m = piece(P_BOMB, Anim::Bomb);
            const Color bc{60, 62, 58, 255};
            m.cylinder(c + V3{0.95f, 0, 0}, c + V3{0.55f, 0, 0}, 0.02f, 0.2f, 10, bc, false);
            m.cylinder(c + V3{0.55f, 0, 0}, c + V3{-0.5f, 0, 0}, 0.2f, 0.17f, 10, bc, false);
            m.cylinder(c + V3{-0.5f, 0, 0}, c + V3{-0.95f, 0, 0}, 0.17f, 0.05f, 10, bc, true);
            for (int k = 0; k < 4; ++k) {
                const float a = kPi * 0.25f + kPi * 0.5f * float(k);
                m.boxAt(c + V3{-0.85f, std::cos(a) * 0.17f, std::sin(a) * 0.17f}, {0.15f, 0.12f, 0.01f}, {1, 0, 0}, {0, std::cos(a), std::sin(a)},
                        {0, -std::sin(a), std::cos(a)}, bc);
            }
            m.box(c + V3{-0.2f, 0.17f, -0.05f}, c + V3{0.3f, std::max(0.2f, s.fusBot * -0.0f + 0.35f), 0.05f}, dark);   // crutch
        }
    }
    void fuselageInsignia() {
        const float x = (split + s.tailX) * 0.5f + (d.nation == Nation::IJN ? 0.3f : 0.6f);
        const FusStation f = fusAt(x);
        const float r = std::min(0.45f, (f.top - f.bot) * 0.36f);
        const int part = x > split ? P_FUS_FWD : P_FUS_AFT;
        for (int sd = -1; sd <= 1; sd += 2) {
            const V3 n{0, 0, float(sd)};
            insigniaAt(piece(part), {x, (f.top + f.bot) * 0.25f, float(sd) * (f.hw * 0.98f)}, n, V3{float(-sd) * 0.0f + 1.0f, 0, 0}, V3{0, 1, 0}, r);
        }
    }
};

std::map<int, AircraftModel>& models() { static std::map<int, AircraftModel> m; return m; }

AircraftModel buildAircraft(Type t) {
    const AircraftDef& d = aircraftDef(t);
    Builder b(d);
    b.fuselage();
    b.canopy();
    b.wings();
    b.tail();
    b.gear();
    b.prop();
    b.stores();
    b.fuselageInsignia();
    AircraftModel M;
    for (auto& [p, m] : b.out) {
        Piece q = p; q.mesh = m.build();
        M.pieces.push_back(q);
    }
    for (int p = 0; p < P_COUNT; ++p) M.partCenter[p] = center(d.parts[p].box);
    return M;
}

} // namespace

const AircraftModel& aircraftModel(Type t) {
    auto& m = models();
    auto it = m.find(int(t));
    if (it == m.end()) it = m.emplace(int(t), buildAircraft(t)).first;
    return it->second;
}

// ================= ships =================
namespace {

// Hull half-beam at the waterline and at the main deck, as fractions of the full half-beam, by fraction along the hull
// (0 stern .. 1 bow).
float wlFrac(float u, bool carrier) {
    if (u > 0.62f) return std::pow(std::max(0.0f, 1.0f - (u - 0.62f) / 0.38f), carrier ? 1.25f : 1.1f);
    if (u < 0.12f) return carrier ? 0.55f + 0.45f * u / 0.12f : 0.5f + 0.5f * u / 0.12f;
    return 1.0f;
}
float deckFrac(float u, bool carrier) {
    if (u > 0.7f) return std::max(0.08f, std::pow(std::max(0.0f, 1.0f - (u - 0.7f) / 0.3f), 0.8f));
    if (u < 0.08f) return carrier ? 0.8f + 0.2f * u / 0.08f : 0.75f + 0.25f * u / 0.08f;
    return 1.0f;
}

void hull(MeshB& m, float length, float beam, float draft, float deckY, bool carrier, Color side, Color deck) {
    const int N = 40;
    const float half = length * 0.5f, hb = beam * 0.5f;
    const Color boot{24, 24, 26, 255}, red{110, 40, 36, 255};
    auto sheer = [&](float u) { return deckY + (u > 0.75f ? (u - 0.75f) * (carrier ? 6.0f : 7.0f) : 0.0f); };
    for (int i = 0; i < N; ++i) {
        const float u0 = float(i) / N, u1 = float(i + 1) / N;
        const float x0 = -half + length * u0, x1 = -half + length * u1;
        for (int sd = -1; sd <= 1; sd += 2) {
            const float s = float(sd);
            const V3 k0{x0, -draft, 0}, k1{x1, -draft, 0};
            const V3 b0{x0, -draft * 0.85f, s * hb * 0.7f * wlFrac(u0, carrier)}, b1{x1, -draft * 0.85f, s * hb * 0.7f * wlFrac(u1, carrier)};
            const V3 w0{x0, 0.0f, s * hb * wlFrac(u0, carrier)}, w1{x1, 0.0f, s * hb * wlFrac(u1, carrier)};
            const V3 bt0{x0, 0.9f, s * hb * lerpf(wlFrac(u0, carrier), deckFrac(u0, carrier), 0.1f) * 1.01f},
                     bt1{x1, 0.9f, s * hb * lerpf(wlFrac(u1, carrier), deckFrac(u1, carrier), 0.1f) * 1.01f};
            const V3 d0{x0, sheer(u0), s * hb * deckFrac(u0, carrier) * 1.03f}, d1{x1, sheer(u1), s * hb * deckFrac(u1, carrier) * 1.03f};
            m.quad(k0, k1, b1, b0, red);
            m.quad(b0, b1, w1, w0, red);
            m.quad(w0, w1, bt1, bt0, boot);
            m.quad(bt0, bt1, d1, d0, side);
            if (sd == 1) m.quad({x0, sheer(u0), -hb * deckFrac(u0, carrier) * 1.03f}, d0, d1, {x1, sheer(u1), -hb * deckFrac(u1, carrier) * 1.03f}, deck);
        }
    }
    // transom
    const float u = 0;
    m.quad({-half, -draft * 0.6f, -hb * 0.55f * wlFrac(u, carrier)}, {-half, -draft * 0.6f, hb * 0.55f * wlFrac(u, carrier)},
           {-half, sheer(u), hb * deckFrac(u, carrier)}, {-half, sheer(u), -hb * deckFrac(u, carrier)}, side);
}

ShipModel buildCarrier(const Ship& s) {
    MeshB m;
    const Color side{52, 60, 76, 255}, upper{70, 78, 92, 255}, deck{64, 66, 70, 255}, dark{20, 22, 26, 255};
    const Color wood0{66, 68, 72, 255}, wood1{62, 65, 69, 255}, white{215, 215, 205, 255}, yellow{210, 180, 60, 255};
    hull(m, s.length, s.beam, s.draft, 11.0f, true, side, deck);
    // hangar walls with the roller-curtain openings
    m.box({-112, 11, -13.6f}, {108, 16.4f, 13.6f}, upper);
    for (float x = -100; x < 100; x += 24) {
        m.box({x, 12.2f, -13.65f}, {x + 14, 15.6f, -13.6f}, dark);
        m.box({x + 6, 12.2f, 13.6f}, {x + 18, 15.6f, 13.65f}, dark);
    }
    // deck supports at the overhangs
    for (float x : {-125.0f, -118.0f, 112.0f, 120.0f}) m.box({x - 0.4f, 11, -10}, {x + 0.4f, 16.4f, 10}, dark);
    // flight deck slab: tapered ends
    const float y0 = 16.4f, y1 = s.deckY;
    auto halfW = [&](float x) {
        if (x > 100) return lerpf(s.deckHalfW, 8.5f, (x - 100) / (s.deckFwd - 100));
        if (x < -120) return lerpf(s.deckHalfW, 11.0f, (-120 - x) / (-120 - s.deckAft));
        return s.deckHalfW;
    };
    const int N = 60;
    for (int i = 0; i < N; ++i) {
        const float xa = lerpf(s.deckAft, s.deckFwd, float(i) / N), xb = lerpf(s.deckAft, s.deckFwd, float(i + 1) / N);
        const float wa = halfW(xa), wb = halfW(xb);
        // planking in strips along the deck
        const int P = 12;
        for (int k = 0; k < P; ++k) {
            const float za0 = lerpf(-wa, wa, float(k) / P), za1 = lerpf(-wa, wa, float(k + 1) / P);
            const float zb0 = lerpf(-wb, wb, float(k) / P), zb1 = lerpf(-wb, wb, float(k + 1) / P);
            m.quad({xa, y1, za0}, {xa, y1, za1}, {xb, y1, zb1}, {xb, y1, zb0}, (i & 1) ? wood0 : wood1);
        }
        m.quad({xa, y0, -wa}, {xb, y0, -wb}, {xb, y1, -wb}, {xa, y1, -wa}, deck);
        m.quad({xa, y0, wa}, {xa, y1, wa}, {xb, y1, wb}, {xb, y0, wb}, deck);
        m.quad({xa, y0, -wa}, {xa, y0, wa}, {xb, y0, wb}, {xb, y0, -wb}, dark);
    }
    m.quad({s.deckAft, y0, -halfW(s.deckAft)}, {s.deckAft, y1, -halfW(s.deckAft)}, {s.deckAft, y1, halfW(s.deckAft)}, {s.deckAft, y0, halfW(s.deckAft)}, deck);
    m.quad({s.deckFwd, y0, -halfW(s.deckFwd)}, {s.deckFwd, y0, halfW(s.deckFwd)}, {s.deckFwd, y1, halfW(s.deckFwd)}, {s.deckFwd, y1, -halfW(s.deckFwd)}, deck);
    // markings (raised a few cm): centreline dashes, deck edges, elevators, the landing area's foul lines, ramp stripes
    const float ym = y1 + 0.03f;
    auto mark = [&](float x0, float z0, float x1, float z1, Color c) { m.quad({x0, ym, z0}, {x0, ym, z1}, {x1, ym, z1}, {x1, ym, z0}, c); };
    for (float x = s.deckAft + 6; x < s.deckFwd - 8; x += 9) mark(x, -0.25f, x + 4.5f, 0.25f, white);
    mark(s.deckAft + 2, -halfW(0) + 0.4f, s.deckFwd - 30, -halfW(0) + 0.7f, white);
    mark(s.deckAft + 2, halfW(0) - 0.7f, s.deckFwd - 30, halfW(0) - 0.4f, white);
    for (float ex : {62.0f, -8.0f}) {
        mark(ex - 7.5f, -7.0f, ex + 7.5f, -6.6f, yellow); mark(ex - 7.5f, 6.6f, ex + 7.5f, 7.0f, yellow);
        mark(ex - 7.5f, -7.0f, ex - 7.1f, 7.0f, yellow); mark(ex + 7.1f, -7.0f, ex + 7.5f, 7.0f, yellow);
    }
    for (int k = 0; k < 7; ++k) mark(s.deckAft + 0.3f, -halfW(s.deckAft) + 3.0f * float(k), s.deckAft + 2.0f, -halfW(s.deckAft) + 3.0f * float(k) + 1.5f, white);
    for (float x : s.wires) {   // pendants: steel cable across the landing area and their deck sheaves
        m.box({x - 0.04f, y1, -s.wireHalfW}, {x + 0.04f, y1 + 0.09f, s.wireHalfW}, {30, 30, 30, 255});
        m.box({x - 0.4f, y1, -s.wireHalfW - 0.6f}, {x + 0.4f, y1 + 0.35f, -s.wireHalfW}, {90, 90, 90, 255});
        m.box({x - 0.4f, y1, s.wireHalfW}, {x + 0.4f, y1 + 0.35f, s.wireHalfW + 0.6f}, {90, 90, 90, 255});
    }
    // barrier stanchions (the cable is drawn when the barrier is up)
    for (float z : {-13.0f, 13.0f}) m.box({s.barrierX - 0.15f, y1, z - 0.15f}, {s.barrierX + 0.15f, y1 + 1.6f, z + 0.15f}, yellow);
    // island
    const Box& is = s.island;
    m.box({is.lo.x, is.lo.y, is.lo.z + 0.5f}, {is.hi.x, 30, is.hi.z}, upper);
    m.box({is.lo.x + 6, 30, is.lo.z + 1}, {is.hi.x - 2, 34, is.hi.z - 0.5f}, upper);
    m.box({is.lo.x + 6.1f, 31.8f, is.lo.z + 0.95f}, {is.hi.x - 2.1f, 32.6f, is.hi.z - 0.45f}, dark);   // bridge windows
    m.box({is.lo.x + 2, 30, is.lo.z + 1.5f}, {is.lo.x + 13, 40.5f, is.hi.z - 1}, upper);           // funnel
    m.box({is.lo.x + 2.3f, 40.5f, is.lo.z + 1.8f}, {is.lo.x + 12.7f, 41.0f, is.hi.z - 1.3f}, dark);
    m.cylinder({is.lo.x + 22, 34, (is.lo.z + is.hi.z) * 0.5f}, {is.lo.x + 22, 50, (is.lo.z + is.hi.z) * 0.5f}, 0.35f, 0.2f, 6, upper);
    m.box({is.lo.x + 19.5f, 46, (is.lo.z + is.hi.z) * 0.5f - 2.5f}, {is.lo.x + 24.5f, 49, (is.lo.z + is.hi.z) * 0.5f + 2.5f}, {85, 90, 100, 255});
    m.box({is.lo.x + 21.6f, 50, (is.lo.z + is.hi.z) * 0.5f - 0.1f}, {is.lo.x + 22.4f, 52, (is.lo.z + is.hi.z) * 0.5f + 0.1f}, upper);
    // gun tubs and their sponsons for the deck-edge mounts
    for (const AAMount& a : s.aa) {
        if (std::fabs(a.local.z) < 14.5f) continue;
        const float r = a.kind == 0 ? 3.2f : a.kind == 1 ? 2.6f : 1.2f;
        m.cylinder(a.local + V3{0, -2.2f, 0}, a.local + V3{0, -0.2f, 0}, r * 0.7f, r, 10, upper);
    }
    // LSO platform on the port quarter, with its windscreen
    m.box({-120, 15.8f, -s.deckHalfW - 3.0f}, {-114, 16.2f, -s.deckHalfW}, upper);
    m.box({-120, 16.2f, -s.deckHalfW - 3.0f}, {-114, 17.6f, -s.deckHalfW - 2.9f}, {120, 120, 110, 255});
    ShipModel M; M.hull = m.build();
    return M;
}

ShipModel buildDestroyer(const Ship& s) {
    MeshB m;
    const Color side{52, 60, 76, 255}, upper{92, 98, 108, 255}, deck{58, 60, 64, 255}, dark{20, 22, 26, 255};
    hull(m, s.length, s.beam, s.draft, s.deckY, false, side, deck);
    // forecastle break and superstructure
    m.box({12, s.deckY, -4.2f}, {30, s.deckY + 2.6f, 4.2f}, upper);
    m.box(s.island.lo, s.island.hi, upper);
    m.box({s.island.lo.x + 4, s.island.hi.y - 2.8f, s.island.lo.z - 0.05f}, {s.island.hi.x - 0.5f, s.island.hi.y - 2.0f, s.island.hi.z + 0.05f}, dark);
    m.cylinder({16, s.island.hi.y, 0}, {15, s.island.hi.y + 12, 0}, 0.3f, 0.15f, 6, upper);
    m.box({14.0f, s.island.hi.y + 8, -2.2f}, {16.0f, s.island.hi.y + 8.4f, 2.2f}, upper);
    for (float x : {-2.0f, -14.0f}) {   // raked funnels
        m.cylinder({x, s.deckY, 0}, {x - 1.2f, s.deckY + 9.5f, 0}, 1.6f, 1.4f, 10, upper);
        m.disc({x - 1.2f, s.deckY + 9.52f, 0}, {0, 1, 0}, 1.35f, 10, dark);
    }
    m.box({-30, s.deckY, -1.5f}, {-20, s.deckY + 1.4f, 1.5f}, upper);    // torpedo tubes
    m.box({-52, s.deckY, -2.5f}, {-47, s.deckY + 0.9f, 2.5f}, dark);     // depth charge racks
    ShipModel M; M.hull = m.build();
    return M;
}

std::map<int, ShipModel>& shipModels() { static std::map<int, ShipModel> m; return m; }

} // namespace

const ShipModel& shipModel(bool carrier) {
    auto& m = shipModels();
    auto it = m.find(carrier ? 1 : 0);
    if (it == m.end()) {
        World tmp; tmp.addCarrierGroup({}, 0, 0);
        it = m.emplace(carrier ? 1 : 0, carrier ? buildCarrier(tmp.ships[0]) : buildDestroyer(tmp.ships[1])).first;
    }
    return it->second;
}

// ================= sky and clouds =================
Sky& sky() {
    static Sky s = [] {
        Sky k;
        const float az = 125 * kDeg, el = 48 * kDeg;
        k.sunDir = norm(V3{std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az)});
        k.zenith = {58, 104, 168, 255};
        k.horizon = {176, 198, 214, 255};
        k.fog = k.horizon;
        k.fogDensity = 1.0e-4f;
        return k;
    }();
    return s;
}

const std::vector<CloudPuff>& clouds() {
    static std::vector<CloudPuff> c = [] {
        std::vector<CloudPuff> v;
        Rng r(4242);
        for (int i = 0; i < 170; ++i) {   // scattered trade-wind cumulus, bases ~ 1,100 m
            const V3 base{r.range(-38000, 38000), r.range(1050, 1250), r.range(-38000, 38000)};
            const float size = r.range(0.6f, 1.6f);
            const int puffs = 5 + int(size * 6);
            for (int k = 0; k < puffs; ++k) {
                const float h = r.uniform();
                V3 p = base + V3{r.normal() * 220 * size, h * 420 * size, r.normal() * 220 * size};
                const float rad = r.range(110, 210) * size * (1.0f - h * 0.45f);
                p.y = std::max(p.y, base.y + rad * 0.35f);
                v.push_back({p, rad, 0.72f + 0.28f * h});
            }
        }
        return v;
    }();
    return c;
}

void buildModels() {
    aircraftModel(Type::F6F); aircraftModel(Type::A6M); aircraftModel(Type::D3A);
    shipModel(true); shipModel(false);
    clouds();
}

} // namespace gfx
