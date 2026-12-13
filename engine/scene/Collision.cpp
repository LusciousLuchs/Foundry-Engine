#include "scene/Collision.hpp"
#include <algorithm>
#include <cmath>

namespace foundry::scene {
using namespace foundry::compat;

bool entityBounds(const Scene& scene, const Entity& e, AABB& out) {
    if (!isBrush(e.kind)) return false;
    float lo[3] = {-0.5f, -0.5f, -0.5f}, hi[3] = {0.5f, 0.5f, 0.5f};
    if (e.kind == Kind::Plane) { lo[1] = -1.0f / std::max(e.scale.y, 1e-3f); hi[1] = 0.0f; }   // a slab one unit thick below the surface
    if (e.kind == Kind::Mesh) {
        const ObjMesh* m = scene.model(e.file);
        if (!m) return false;
        for (int i = 0; i < 3; ++i) { lo[i] = m->lo[i]; hi[i] = m->hi[i]; }
    }
    Matrix M = Scene::modelMatrix(e);
    Vector3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < 8; ++i) {
        Vector3 p = Vector3Transform({(i & 1) ? hi[0] : lo[0], (i & 2) ? hi[1] : lo[1], (i & 4) ? hi[2] : lo[2]}, M);
        mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
        mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
    }
    out = {mn, mx};
    return true;
}

std::vector<AABB> solidBoxes(const Scene& scene) {
    std::vector<AABB> v;
    for (const Entity& e : scene.entities) {
        AABB b;
        if (e.visible && e.solid && e.body != "dynamic" && e.body != "kinematic" && entityBounds(scene, e, b)) v.push_back(b);
    }
    return v;
}

std::vector<int> triggersAt(const Scene& scene, Vector3 p) {
    std::vector<int> hit;
    for (size_t i = 0; i < scene.entities.size(); ++i) {
        const Entity& e = scene.entities[i];
        if (e.kind != Kind::Trigger || !e.visible) continue;
        Vector3 l = Vector3Transform(p, MatrixInvert(Scene::modelMatrix(e)));
        if (std::fabs(l.x) <= 0.5f && std::fabs(l.y) <= 0.5f && std::fabs(l.z) <= 0.5f) hit.push_back(int(i));
    }
    return hit;
}

const Entity* findSpawn(const Scene& scene) {
    for (const Entity& e : scene.entities) if (e.kind == Kind::Spawn && e.visible) return &e;
    return nullptr;
}

namespace {
constexpr float kEps = 1e-3f;

struct Box { float lo[3], hi[3]; };
Box bodyBox(const Walker& w) { return {{w.pos.x - w.radius, w.pos.y, w.pos.z - w.radius}, {w.pos.x + w.radius, w.pos.y + w.height, w.pos.z + w.radius}}; }
bool overlap(const Box& a, const AABB& b) {
    return a.lo[0] < b.hi.x && a.hi[0] > b.lo.x && a.lo[1] < b.hi.y && a.hi[1] > b.lo.y && a.lo[2] < b.hi.z && a.hi[2] > b.lo.z;
}
const AABB* firstHit(const Walker& w, const std::vector<AABB>& s) {
    Box b = bodyBox(w);
    for (const AABB& a : s) if (overlap(b, a)) return &a;
    return nullptr;
}
float& comp(Vector3& v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }

// Move along one axis in small steps so fast movement cannot skip a thin wall.
bool moveAxis(Walker& w, const std::vector<AABB>& solids, int axis, float d) {
    if (d == 0) return false;
    const int steps = std::max(1, int(std::ceil(std::fabs(d) / 0.15f)));
    const float step = d / float(steps);
    for (int i = 0; i < steps; ++i) {
        comp(w.pos, axis) += step;
        const AABB* hit = firstHit(w, solids);
        if (!hit) continue;
        // push flush against what we hit
        float r = axis == 1 ? 0.0f : w.radius;
        if (axis == 0) comp(w.pos, 0) = step > 0 ? hit->lo.x - r - kEps : hit->hi.x + r + kEps;
        else if (axis == 2) comp(w.pos, 2) = step > 0 ? hit->lo.z - r - kEps : hit->hi.z + r + kEps;
        else w.pos.y = step > 0 ? hit->lo.y - w.height - kEps : hit->hi.y + kEps;
        return true;
    }
    return false;
}
} // namespace

void stepWalker(Walker& w, const std::vector<AABB>& solids, Vector3 wish, bool jump, float dt) {
    // horizontal velocity follows the wish directly (snappy), vertical is physics
    w.vel.x = wish.x; w.vel.z = wish.z;
    if (jump && w.onGround) { w.vel.y = w.jumpSpeed; w.onGround = false; }
    w.vel.y -= w.gravity * dt;
    w.vel.y = std::max(w.vel.y, -50.0f);

    for (int axis : {0, 2}) {
        float d = comp(w.vel, axis) * dt;
        Walker before = w;
        if (moveAxis(w, solids, axis, d)) {
            // blocked: try stepping up onto a low ledge (stairs, curbs) if we are on the ground
            bool stepped = false;
            if (before.onGround || w.onGround) {
                Walker up = before;
                up.pos.y += w.stepHeight;
                if (!firstHit(up, solids)) {
                    moveAxis(up, solids, axis, d);
                    // came down onto something solid within reach and made real progress?
                    Walker down = up;
                    moveAxis(down, solids, 1, -(w.stepHeight + 0.05f));
                    float moved = std::fabs(comp(down.pos, axis) - comp(before.pos, axis));
                    if (!firstHit(down, solids) && moved > std::fabs(comp(w.pos, axis) - comp(before.pos, axis)) + 0.01f) { w = down; stepped = true; }
                }
            }
            if (!stepped) comp(w.vel, axis) = 0;
        }
    }
    float dy = w.vel.y * dt;
    bool hitY = moveAxis(w, solids, 1, dy);
    w.onGround = false;
    if (hitY) {
        if (dy < 0) w.onGround = true;
        w.vel.y = 0;
    } else if (dy <= 0) {   // resting on something right below counts as grounded
        Walker probe = w;
        probe.pos.y -= 0.02f;
        if (firstHit(probe, solids)) { w.onGround = true; w.vel.y = std::max(w.vel.y, 0.0f); }
    }
}

} // namespace foundry::scene
