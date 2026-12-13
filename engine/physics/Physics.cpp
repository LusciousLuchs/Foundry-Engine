#include "physics/Physics.hpp"
#include <algorithm>

namespace foundry::physics {
namespace {

constexpr float kSlop = 0.005f, kBeta = 0.2f, kMaxPush = 4.0f;
constexpr float kSleepLin = 0.12f, kSleepAng = 0.15f, kSleepTime = 0.5f;

V3 unitAxis(int i) { return i == 0 ? V3{1, 0, 0} : i == 1 ? V3{0, 1, 0} : V3{0, 0, 1}; }
V3 vmul(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
uint64_t pairKey(int a, int b) { if (a > b) std::swap(a, b); return (uint64_t(uint32_t(a)) << 32) | uint32_t(b); }

// invMass / invInertia as the solver sees them: a sleeping body is immovable.
float imOf(const Body& b) { return b.sleeping ? 0.0f : b.invMass; }
V3 iiOf(const Body& b) { return b.sleeping ? V3{} : b.invInertiaLocal; }
V3 applyInvI(const Body& b, V3 v) { V3 l = b.rotation.inverseRotate(v); return b.rotation.rotate(vmul(iiOf(b), l)); }
V3 velAt(const Body& b, V3 r) { return b.velocity + cross(b.angularVelocity, r); }

} // namespace

// ---------------------------------------------------------------- bodies
int World::add(const BodyDesc& d) {
    Body b; static_cast<BodyDesc&>(b) = d;
    b.alive = true; b.rotation = b.rotation.normalized();
    if (d.type == BodyType::Dynamic && d.shape != ShapeType::Plane && d.mass > 0) {
        b.invMass = 1.0f / d.mass;
        if (d.shape == ShapeType::Sphere) { float i = 0.4f * d.mass * d.radius * d.radius; b.invInertiaLocal = {1 / i, 1 / i, 1 / i}; }
        else {
            V3 h = d.halfExtents, m3 = {d.mass / 3.0f, d.mass / 3.0f, d.mass / 3.0f};
            b.invInertiaLocal = {1.0f / (m3.x * (h.y * h.y + h.z * h.z)), 1.0f / (m3.y * (h.x * h.x + h.z * h.z)), 1.0f / (m3.z * (h.x * h.x + h.y * h.y))};
        }
        if (d.lockRotation) b.invInertiaLocal = {};
    } else b.type = d.type == BodyType::Dynamic ? BodyType::Static : d.type;
    if (d.shape == ShapeType::Plane) { b.type = BodyType::Static; b.planeNormal = normalize(d.planeNormal); }
    int id;
    if (!freeIds_.empty()) { id = freeIds_.back(); freeIds_.pop_back(); b.id = id; bodies_[size_t(id)] = b; }
    else { id = int(bodies_.size()); b.id = id; bodies_.push_back(b); }
    return id;
}
void World::remove(int id) {
    if (!get(id)) return;
    bodies_[size_t(id)].alive = false; freeIds_.push_back(id);
    for (auto it = cache_.begin(); it != cache_.end();) { if (int(it->first >> 32) == id || int(it->first & 0xFFFFFFFFu) == id) it = cache_.erase(it); else ++it; }
    for (auto it = prevPairs_.begin(); it != prevPairs_.end();) { if (int(it->first >> 32) == id || int(it->first & 0xFFFFFFFFu) == id) it = prevPairs_.erase(it); else ++it; }
}
void World::wake(int id) { if (Body* b = get(id)) { b->sleeping = false; b->sleepTimer = 0; } }
void World::applyImpulse(int id, V3 j) { Body* b = get(id); if (!b || b->invMass == 0) return; wake(id); b->velocity += j * b->invMass; }
void World::applyImpulse(int id, V3 j, V3 p) {
    Body* b = get(id); if (!b || b->invMass == 0) return;
    wake(id); b->velocity += j * b->invMass; b->angularVelocity += applyInvI(*b, cross(p - b->position, j));
}
void World::applyForce(int id, V3 f) { Body* b = get(id); if (!b) return; wake(id); b->force += f; }
void World::setTransform(int id, V3 p, Quat r) { Body* b = get(id); if (!b) return; b->position = p; b->rotation = r.normalized(); wake(id); }

World::Aabb World::bounds(const Body& b) const {
    if (b.shape == ShapeType::Plane) return {{-1e7f, -1e7f, -1e7f}, {1e7f, 1e7f, 1e7f}};
    if (b.shape == ShapeType::Sphere) { V3 r{b.radius, b.radius, b.radius}; return {b.position - r, b.position + r}; }
    V3 e{};
    for (int i = 0; i < 3; ++i) { V3 ax = b.rotation.rotate(unitAxis(i)); e.x += std::fabs(ax.x) * b.halfExtents[i]; e.y += std::fabs(ax.y) * b.halfExtents[i]; e.z += std::fabs(ax.z) * b.halfExtents[i]; }
    return {b.position - e, b.position + e};
}

// ---------------------------------------------------------------- narrow phase (normal points from A to B)
namespace {

struct Raw { V3 point, normal; float depth; };
using Raws = std::vector<Raw>;

void sphereSphere(const Body& A, const Body& B, Raws& out) {
    V3 d = B.position - A.position; float dist = length(d), rs = A.radius + B.radius;
    if (dist >= rs) return;
    V3 n = dist > 1e-6f ? d * (1.0f / dist) : V3{0, 1, 0};
    out.push_back({A.position + n * (A.radius - (rs - dist) * 0.5f), n, rs - dist});
}

// A = sphere, B = box
void sphereBox(const Body& A, const Body& B, Raws& out) {
    V3 c = B.rotation.inverseRotate(A.position - B.position), h = B.halfExtents;
    V3 q{clampf(c.x, -h.x, h.x), clampf(c.y, -h.y, h.y), clampf(c.z, -h.z, h.z)};
    V3 dl = c - q; float dist = length(dl);
    V3 nLocal; float depth;
    if (dist > 1e-6f) {
        if (dist >= A.radius) return;
        nLocal = dl * (1.0f / dist); depth = A.radius - dist;
    } else {   // centre inside the box: leave through the nearest face
        int k = 0; float best = 1e30f;
        for (int i = 0; i < 3; ++i) { float s = h[i] - std::fabs(c[i]); if (s < best) { best = s; k = i; } }
        nLocal = {}; nLocal[k] = c[k] >= 0 ? 1.0f : -1.0f; q = c; q[k] = nLocal[k] * h[k];
        depth = A.radius + best;
    }
    V3 nWorld = B.rotation.rotate(nLocal);          // box -> sphere
    out.push_back({B.position + B.rotation.rotate(q), -nWorld, depth});
}

// Sutherland-Hodgman clip of a polygon against dot(p, n) <= d
void clipPoly(std::vector<V3>& poly, V3 n, float d) {
    std::vector<V3> res;
    for (size_t i = 0; i < poly.size(); ++i) {
        V3 a = poly[i], b = poly[(i + 1) % poly.size()];
        float da = dot(a, n) - d, db = dot(b, n) - d;
        if (da <= 0) res.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) { float t = da / (da - db); res.push_back(a + (b - a) * t); }
    }
    poly.swap(res);
}

void boxBox(const Body& A, const Body& B, Raws& out) {
    V3 ax[3], bx[3];
    for (int i = 0; i < 3; ++i) { ax[i] = A.rotation.rotate(unitAxis(i)); bx[i] = B.rotation.rotate(unitAxis(i)); }
    const V3 a = A.halfExtents, b = B.halfExtents, t = B.position - A.position;
    auto radius = [](const V3* axes, V3 h, V3 L) { return h.x * std::fabs(dot(axes[0], L)) + h.y * std::fabs(dot(axes[1], L)) + h.z * std::fabs(dot(axes[2], L)); };
    float bestFace = 1e30f, bestEdge = 1e30f; int faceIdx = -1, edgeI = -1, edgeJ = -1; V3 edgeN{};
    for (int i = 0; i < 6; ++i) {
        V3 L = i < 3 ? ax[i] : bx[i - 3];
        float pen = radius(ax, a, L) + radius(bx, b, L) - std::fabs(dot(t, L));
        if (pen < 0) return;
        if (pen < bestFace) { bestFace = pen; faceIdx = i; }
    }
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
        V3 L = cross(ax[i], bx[j]); float len = length(L);
        if (len < 1e-4f) continue;
        L = L * (1.0f / len);
        float pen = radius(ax, a, L) + radius(bx, b, L) - std::fabs(dot(t, L));
        if (pen < 0) return;
        if (pen < bestEdge) { bestEdge = pen; edgeI = i; edgeJ = j; edgeN = dot(L, t) >= 0 ? L : -L; }
    }
    if (edgeI >= 0 && bestEdge < bestFace * 0.95f - 0.002f) {   // edge-edge contact
        V3 pa = A.position, pb = B.position;
        for (int m = 0; m < 3; ++m) {
            if (m != edgeI) pa += ax[m] * (a[m] * (dot(edgeN, ax[m]) >= 0 ? 1.0f : -1.0f));
            if (m != edgeJ) pb += bx[m] * (b[m] * (dot(edgeN, bx[m]) >= 0 ? -1.0f : 1.0f));
        }
        V3 d1 = ax[edgeI], d2 = bx[edgeJ], r = pa - pb;
        float bb = dot(d1, d2), c = dot(d1, r), f = dot(d2, r), den = 1.0f - bb * bb;
        float s = den > 1e-6f ? (bb * f - c) / den : 0.0f, u = bb * s + f;
        V3 p1 = pa + d1 * s, p2 = pb + d2 * u;
        out.push_back({(p1 + p2) * 0.5f, edgeN, bestEdge});
        return;
    }
    // face contact: reference face on one box, clip the most anti-parallel face of the other against it
    const bool refIsA = faceIdx < 3; const int k = refIsA ? faceIdx : faceIdx - 3;
    const Body& R = refIsA ? A : B; const Body& I = refIsA ? B : A;
    const V3* rax = refIsA ? ax : bx; const V3* iax = refIsA ? bx : ax;
    V3 rh = R.halfExtents, ih = I.halfExtents;
    V3 toOther = refIsA ? t : -t;
    V3 n = dot(rax[k], toOther) >= 0 ? rax[k] : -rax[k];           // reference outward normal, toward the other box
    int ik = 0; float most = 1e30f; float isign = 1;
    for (int i = 0; i < 3; ++i) { float d = dot(iax[i], n); if (d < most) { most = d; ik = i; isign = 1; } if (-d < most) { most = -d; ik = i; isign = -1; } }
    V3 ic = I.position + iax[ik] * (isign * ih[ik]);
    int j1 = (ik + 1) % 3, j2 = (ik + 2) % 3;
    std::vector<V3> poly{ic + iax[j1] * ih[j1] + iax[j2] * ih[j2], ic - iax[j1] * ih[j1] + iax[j2] * ih[j2], ic - iax[j1] * ih[j1] - iax[j2] * ih[j2], ic + iax[j1] * ih[j1] - iax[j2] * ih[j2]};
    for (int m = 1; m <= 2; ++m) {
        int s = (k + m) % 3;
        clipPoly(poly, rax[s], dot(rax[s], R.position) + rh[s]);
        clipPoly(poly, -rax[s], dot(-rax[s], R.position) + rh[s]);
    }
    float planeD = dot(n, R.position) + rh[k];
    V3 cn = refIsA ? n : -n;   // A -> B
    for (V3 p : poly) {
        float depth = planeD - dot(n, p);        // > 0 when the point is below the reference face
        if (depth >= 0) out.push_back({p + n * (depth * 0.5f), cn, depth});
    }
    // keep the four most useful points
    if (out.size() > 4) {
        std::vector<Raw> v(out.begin(), out.end()); out.clear();
        size_t i0 = 0; for (size_t i = 1; i < v.size(); ++i) if (v[i].depth > v[i0].depth) i0 = i;
        size_t i1 = i0; float far = -1; for (size_t i = 0; i < v.size(); ++i) { float d = length(v[i].point - v[i0].point); if (d > far) { far = d; i1 = i; } }
        size_t i2 = i0; float mx = -1; for (size_t i = 0; i < v.size(); ++i) { V3 e = v[i1].point - v[i0].point; float d = length(cross(e, v[i].point - v[i0].point)); if (d > mx) { mx = d; i2 = i; } }
        size_t i3 = i0; float mn = 1; for (size_t i = 0; i < v.size(); ++i) { V3 e = v[i1].point - v[i0].point; float d = dot(cross(e, v[i].point - v[i0].point), cross(e, v[i2].point - v[i0].point)); if (d < mn) { mn = d; i3 = i; } }
        out.push_back(v[i0]); if (i1 != i0) out.push_back(v[i1]); if (i2 != i0 && i2 != i1) out.push_back(v[i2]); if (i3 != i0 && i3 != i1 && i3 != i2) out.push_back(v[i3]);
    }
}

// plane P (static) against a body O; normal from O to P
void planeVs(const Body& P, const Body& O, Raws& out) {
    V3 n = P.rotation.rotate(P.planeNormal);
    if (O.shape == ShapeType::Sphere) {
        float dist = dot(O.position - P.position, n);
        if (dist < O.radius) out.push_back({O.position - n * dist, -n, O.radius - dist});
    } else {
        for (int i = 0; i < 8; ++i) {
            V3 l{(i & 1 ? 1.0f : -1.0f) * O.halfExtents.x, (i & 2 ? 1.0f : -1.0f) * O.halfExtents.y, (i & 4 ? 1.0f : -1.0f) * O.halfExtents.z};
            V3 w = O.position + O.rotation.rotate(l);
            float dist = dot(w - P.position, n);
            if (dist < 0) out.push_back({w - n * dist, -n, -dist});
        }
    }
}

} // namespace

bool World::collide(const Body& a, const Body& b, std::vector<Contact>& out) const {
    Raws raws; bool flip = false;
    if (a.shape == ShapeType::Plane && b.shape == ShapeType::Plane) return false;
    if (a.shape == ShapeType::Plane) { planeVs(a, b, raws); flip = true; }
    else if (b.shape == ShapeType::Plane) planeVs(b, a, raws);
    else if (a.shape == ShapeType::Sphere && b.shape == ShapeType::Sphere) sphereSphere(a, b, raws);
    else if (a.shape == ShapeType::Sphere) sphereBox(a, b, raws);
    else if (b.shape == ShapeType::Sphere) { sphereBox(b, a, raws); flip = true; }
    else boxBox(a, b, raws);
    for (Raw& r : raws) {
        Contact c; c.point = r.point; c.normal = flip ? -r.normal : r.normal; c.depth = r.depth;
        c.localA = a.rotation.inverseRotate(r.point - a.position);
        out.push_back(c);
    }
    return !raws.empty();
}

// ---------------------------------------------------------------- solver
void World::solve(std::vector<Manifold>& ms, float dt) {
    for (Manifold& m : ms) {
        Body& A = bodies_[size_t(m.a)]; Body& B = bodies_[size_t(m.b)];
        float e = std::max(A.restitution, B.restitution);
        for (Contact& c : m.c) {
            c.rA = c.point - A.position; c.rB = c.point - B.position;
            V3 n = c.normal;
            V3 ref = std::fabs(n.x) > 0.57f ? V3{0, 1, 0} : V3{1, 0, 0};
            c.t1 = normalize(cross(n, ref)); c.t2 = cross(n, c.t1);
            auto eff = [&](V3 d) { return imOf(A) + imOf(B) + dot(d, cross(applyInvI(A, cross(c.rA, d)), c.rA) + cross(applyInvI(B, cross(c.rB, d)), c.rB)); };
            float kn = eff(n), k1 = eff(c.t1), k2 = eff(c.t2);
            c.massN = kn > 0 ? 1.0f / kn : 0; c.massT1 = k1 > 0 ? 1.0f / k1 : 0; c.massT2 = k2 > 0 ? 1.0f / k2 : 0;
            c.vn0 = dot(velAt(B, c.rB) - velAt(A, c.rA), n);
            c.bias = std::min(kMaxPush, kBeta / dt * std::max(c.depth - kSlop, 0.0f));
            if (c.vn0 < -1.0f) c.bias = std::max(c.bias, -e * c.vn0);
            // warm start
            V3 P = n * c.jn + c.t1 * c.jt1 + c.t2 * c.jt2;
            A.velocity -= P * imOf(A); A.angularVelocity -= applyInvI(A, cross(c.rA, P));
            B.velocity += P * imOf(B); B.angularVelocity += applyInvI(B, cross(c.rB, P));
        }
    }
    for (int it = 0; it < iterations; ++it) {
        for (Manifold& m : ms) {
            Body& A = bodies_[size_t(m.a)]; Body& B = bodies_[size_t(m.b)];
            float mu = std::sqrt(A.friction * B.friction);
            auto apply = [&](Contact& c, V3 P) {
                A.velocity -= P * imOf(A); A.angularVelocity -= applyInvI(A, cross(c.rA, P));
                B.velocity += P * imOf(B); B.angularVelocity += applyInvI(B, cross(c.rB, P));
            };
            for (Contact& c : m.c) {
                V3 dv = velAt(B, c.rB) - velAt(A, c.rA);
                float l1 = -dot(dv, c.t1) * c.massT1, l2 = -dot(dv, c.t2) * c.massT2;
                float lim = mu * c.jn;
                float n1 = clampf(c.jt1 + l1, -lim, lim), n2 = clampf(c.jt2 + l2, -lim, lim);
                V3 P = c.t1 * (n1 - c.jt1) + c.t2 * (n2 - c.jt2);
                c.jt1 = n1; c.jt2 = n2; apply(c, P);
            }
            for (Contact& c : m.c) {
                float vn = dot(velAt(B, c.rB) - velAt(A, c.rA), c.normal);
                float l = c.massN * (-vn + c.bias);
                float nj = std::max(c.jn + l, 0.0f);
                l = nj - c.jn; c.jn = nj; apply(c, c.normal * l);
            }
        }
    }
}

// ---------------------------------------------------------------- stepping
int World::update(float frameDt) {
    acc_ += std::min(frameDt, fixedDt * float(maxSteps));
    int n = 0;
    while (acc_ >= fixedDt && n < maxSteps) { step(fixedDt); acc_ -= fixedDt; ++n; }
    return n;
}

void World::step(float dt) {
    events_.clear(); stats_ = {};
    for (Body& b : bodies_) {
        if (!b.alive) continue;
        ++stats_.bodies;
        if (b.type != BodyType::Dynamic || b.sleeping) continue;
        ++stats_.awake;
        b.velocity += (gravity + b.force * b.invMass) * dt;
        b.angularVelocity += applyInvI(b, b.torque) * dt;
        b.force = {}; b.torque = {};
        b.velocity = b.velocity * std::max(0.0f, 1.0f - b.linearDamping * dt);
        b.angularVelocity = b.angularVelocity * std::max(0.0f, 1.0f - b.angularDamping * dt);
    }
    // broadphase: sweep and prune on x
    std::vector<int> order; std::vector<Aabb> bb(bodies_.size());
    for (size_t i = 0; i < bodies_.size(); ++i) if (bodies_[i].alive) { order.push_back(int(i)); bb[i] = bounds(bodies_[i]); const float m = 0.02f; bb[i].lo = bb[i].lo - V3{m, m, m}; bb[i].hi = bb[i].hi + V3{m, m, m}; }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return bb[size_t(a)].lo.x < bb[size_t(b)].lo.x; });
    std::vector<Manifold> ms; std::map<uint64_t, bool> nowPairs;
    auto speedy = [&](const Body& b) { return length(b.velocity) > kSleepLin * 2 || length(b.angularVelocity) > kSleepAng * 2 || b.type == BodyType::Kinematic; };
    for (size_t i = 0; i < order.size(); ++i) {
        Body& A = bodies_[size_t(order[i])];
        for (size_t j = i + 1; j < order.size(); ++j) {
            Body& B = bodies_[size_t(order[j])];
            if (bb[size_t(order[j])].lo.x > bb[size_t(order[i])].hi.x) break;
            const Aabb &p = bb[size_t(order[i])], &q = bb[size_t(order[j])];
            if (p.lo.y > q.hi.y || q.lo.y > p.hi.y || p.lo.z > q.hi.z || q.lo.z > p.hi.z) continue;
            if (!((A.layer & B.mask) && (B.layer & A.mask))) continue;
            bool aMov = A.type != BodyType::Static, bMov = B.type != BodyType::Static;
            if (!aMov && !bMov) continue;
            // sleeping logic: sleepers only wake for a body that is really moving
            bool aAsleep = A.sleeping || !aMov, bAsleep = B.sleeping || !bMov;
            if (aAsleep && bAsleep) continue;
            if (A.sleeping && speedy(B)) { A.sleeping = false; A.sleepTimer = 0; }
            if (B.sleeping && speedy(A)) { B.sleeping = false; B.sleepTimer = 0; }
            Body& X = A.id < B.id ? A : B; Body& Y = A.id < B.id ? B : A;   // canonical order keeps cached impulses valid
            std::vector<Contact> cs;
            if (!collide(X, Y, cs)) continue;
            uint64_t key = pairKey(X.id, Y.id);
            nowPairs[key] = true; ++stats_.pairs;
            if (!prevPairs_.count(key)) events_.push_back({X.id, Y.id, true});
            if (X.isTrigger || Y.isTrigger) continue;
            // warm start from the previous step
            if (auto it = cache_.find(key); it != cache_.end())
                for (Contact& c : cs) { float bestD = 0.0025f; for (const Contact& o : it->second) { float d = length(o.localA - c.localA); if (d < bestD) { bestD = d; c.jn = o.jn; c.jt1 = o.jt1; c.jt2 = o.jt2; } } }
            stats_.contacts += int(cs.size());
            ms.push_back({X.id, Y.id, std::move(cs)});
        }
    }
    for (auto& kv : prevPairs_) if (!nowPairs.count(kv.first)) events_.push_back({int(kv.first >> 32), int(kv.first & 0xFFFFFFFFu), false});
    prevPairs_ = std::move(nowPairs);
    solve(ms, dt);
    cache_.clear();
    for (Manifold& m : ms) cache_[pairKey(m.a, m.b)] = m.c;
    integrateAndSleep(dt);
}

void World::integrateAndSleep(float dt) {
    for (Body& b : bodies_) {
        if (!b.alive || b.type == BodyType::Static || b.sleeping) continue;
        if (b.lockRotation) b.angularVelocity = {};
        b.position += b.velocity * dt;
        V3 w = b.angularVelocity;
        Quat dq{0, w.x, w.y, w.z};
        Quat q = dq * b.rotation;
        b.rotation = Quat{b.rotation.w + 0.5f * dt * q.w, b.rotation.x + 0.5f * dt * q.x, b.rotation.y + 0.5f * dt * q.y, b.rotation.z + 0.5f * dt * q.z}.normalized();
        if (b.type == BodyType::Dynamic && b.allowSleep) {
            if (length(b.velocity) < kSleepLin && length(b.angularVelocity) < kSleepAng) {
                b.sleepTimer += dt;
                if (b.sleepTimer > kSleepTime) { b.sleeping = true; b.velocity = {}; b.angularVelocity = {}; }
            } else b.sleepTimer = 0;
        }
    }
}

// ---------------------------------------------------------------- queries
bool World::raycast(V3 o, V3 dir, float maxDist, RayHit& out, uint32_t mask) const {
    dir = normalize(dir); bool hit = false; float best = maxDist;
    for (const Body& b : bodies_) {
        if (!b.alive || !(b.layer & mask)) continue;
        float t = 0; V3 n{};
        if (b.shape == ShapeType::Sphere) {
            V3 oc = o - b.position; float bb = dot(oc, dir), c = dot(oc, oc) - b.radius * b.radius;
            if (c > 0 && bb > 0) continue;
            float d = bb * bb - c; if (d < 0) continue;
            t = std::max(0.0f, -bb - std::sqrt(d)); n = normalize(o + dir * t - b.position);
        } else if (b.shape == ShapeType::Plane) {
            V3 pn = b.rotation.rotate(b.planeNormal); float den = dot(dir, pn);
            if (den >= -1e-6f) continue;
            t = dot(b.position - o, pn) / den; if (t < 0) continue; n = pn;
        } else {
            V3 lo = b.rotation.inverseRotate(o - b.position), ld = b.rotation.inverseRotate(dir);
            float t0 = 0, t1 = 1e30f; int axis = -1; float sgn = 1;
            bool miss = false;
            for (int i = 0; i < 3; ++i) {
                if (std::fabs(ld[i]) < 1e-9f) { if (lo[i] < -b.halfExtents[i] || lo[i] > b.halfExtents[i]) { miss = true; break; } continue; }
                float a = (-b.halfExtents[i] - lo[i]) / ld[i], c = (b.halfExtents[i] - lo[i]) / ld[i], s = -1;
                if (a > c) { std::swap(a, c); s = 1; }
                if (a > t0) { t0 = a; axis = i; sgn = s; }
                t1 = std::min(t1, c);
                if (t0 > t1) { miss = true; break; }
            }
            if (miss) continue;
            t = t0; V3 ln{}; if (axis >= 0) ln[axis] = sgn; n = b.rotation.rotate(ln);
        }
        if (t <= best) { best = t; hit = true; out = {b.id, t, o + dir * t, n}; }
    }
    return hit;
}

std::vector<int> World::overlapSphere(V3 c, float r, uint32_t mask) const {
    std::vector<int> res;
    for (const Body& b : bodies_) {
        if (!b.alive || !(b.layer & mask)) continue;
        bool in = false;
        if (b.shape == ShapeType::Sphere) in = length(c - b.position) < r + b.radius;
        else if (b.shape == ShapeType::Plane) in = dot(c - b.position, b.rotation.rotate(b.planeNormal)) < r;
        else {
            V3 l = b.rotation.inverseRotate(c - b.position);
            V3 q{clampf(l.x, -b.halfExtents.x, b.halfExtents.x), clampf(l.y, -b.halfExtents.y, b.halfExtents.y), clampf(l.z, -b.halfExtents.z, b.halfExtents.z)};
            in = length(l - q) < r;
        }
        if (in) res.push_back(b.id);
    }
    return res;
}

} // namespace foundry::physics
