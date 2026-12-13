#include "scene/ScenePhysics.hpp"
#include <algorithm>
#include <cmath>

namespace foundry::scene {
using namespace foundry::physics;

namespace {
V3 v3(Vector3 v) { return {v.x, v.y, v.z}; }
Vector3 tov(V3 v) { return {v.x, v.y, v.z}; }
}

void ScenePhysics::build(const Scene& scene) {
    world.clear(); bodyOf_.assign(scene.entities.size(), -1); entityOf_.clear(); events_.clear(); scene_ = &scene;
    for (size_t i = 0; i < scene.entities.size(); ++i) {
        const Entity& e = scene.entities[i];
        if (!e.visible) continue;
        BodyDesc d; d.position = v3(e.pos); d.rotation = Quat::fromEulerDeg(v3(e.rot));
        d.friction = e.friction; d.restitution = e.bounce; d.mass = e.mass; d.userData = int(i);
        Quat q = d.rotation;
        if (e.kind == Kind::Trigger) {
            d.type = BodyType::Static; d.shape = ShapeType::Box; d.isTrigger = true; d.halfExtents = {std::fabs(e.scale.x) * 0.5f, std::fabs(e.scale.y) * 0.5f, std::fabs(e.scale.z) * 0.5f};
        } else if (isBrush(e.kind)) {
            bool dynamic = e.body == "dynamic", kin = e.body == "kinematic";
            if (e.body.empty() && !e.solid) continue;
            d.type = dynamic ? BodyType::Dynamic : kin ? BodyType::Kinematic : BodyType::Static;
            d.allowSleep = true;
            if (e.kind == Kind::Sphere) { d.shape = ShapeType::Sphere; d.radius = 0.5f * std::max({std::fabs(e.scale.x), std::fabs(e.scale.y), std::fabs(e.scale.z)}); }
            else if (e.kind == Kind::Plane) {   // a one-unit-thick slab below the surface, so it has edges and cannot be tunnelled
                d.shape = ShapeType::Box; d.halfExtents = {std::fabs(e.scale.x) * 0.5f, 0.5f, std::fabs(e.scale.z) * 0.5f}; d.position = d.position + q.rotate({0, -0.5f, 0});
            } else if (e.kind == Kind::Mesh) {
                const ObjMesh* m = scene.model(e.file);
                if (!m) continue;
                V3 lo{m->lo[0], m->lo[1], m->lo[2]}, hi{m->hi[0], m->hi[1], m->hi[2]}, c = (lo + hi) * 0.5f, h = (hi - lo) * 0.5f;
                d.shape = ShapeType::Box;
                d.halfExtents = {h.x * std::fabs(e.scale.x), h.y * std::fabs(e.scale.y), h.z * std::fabs(e.scale.z)};
                d.position = d.position + q.rotate({c.x * e.scale.x, c.y * e.scale.y, c.z * e.scale.z});
            } else { d.shape = ShapeType::Box; d.halfExtents = {std::fabs(e.scale.x) * 0.5f, std::fabs(e.scale.y) * 0.5f, std::fabs(e.scale.z) * 0.5f}; }
        } else continue;
        int id = world.add(d);
        bodyOf_[i] = id;
        if (entityOf_.size() <= size_t(id)) entityOf_.resize(size_t(id) + 1, -1);
        entityOf_[size_t(id)] = int(i);
    }
}

const std::vector<PhysicsEvent>& ScenePhysics::update(float dt) {
    events_.clear();
    int steps = 0;
    // run fixed steps manually so every step's events are collected
    float acc = std::min(dt, world.fixedDt * float(world.maxSteps)) + accum_;
    while (acc >= world.fixedDt && steps < world.maxSteps) {
        world.step(world.fixedDt); acc -= world.fixedDt; ++steps;
        for (const ContactEvent& ev : world.events()) {
            int ea = entityOf(ev.a), eb = entityOf(ev.b);
            if (ea < 0 || eb < 0 || !scene_) continue;
            events_.push_back({scene_->entities[size_t(ea)].name, scene_->entities[size_t(eb)].name, ev.begin});
        }
    }
    accum_ = acc;
    return events_;
}

void ScenePhysics::writeBack(Scene& scene) const {
    for (size_t i = 0; i < scene.entities.size() && i < bodyOf_.size(); ++i) {
        const Body* b = world.get(bodyOf_[i]);
        Entity& e = scene.entities[i];
        if (!b || b->type == BodyType::Static || e.kind == Kind::Trigger) continue;
        e.pos = tov(b->position); e.rot = tov(b->rotation.toEulerDeg());
    }
}

void ScenePhysics::setEntityTransform(int i, Vector3 pos, Vector3 rot) { world.setTransform(bodyOf(i), v3(pos), Quat::fromEulerDeg(v3(rot))); }
void ScenePhysics::setEntityVelocity(int i, Vector3 v) { if (Body* b = world.get(bodyOf(i))) { b->velocity = v3(v); } }

int ScenePhysics::addProxyBox(Vector3 center, Vector3 half) {
    BodyDesc d; d.type = BodyType::Kinematic; d.shape = ShapeType::Box; d.position = v3(center); d.halfExtents = v3(half); d.friction = 0.2f;
    int id = world.add(d);
    if (entityOf_.size() <= size_t(id)) entityOf_.resize(size_t(id) + 1, -1);
    return id;
}

bool ScenePhysics::raycast(Vector3 o, Vector3 dir, float maxDist, int& entity, float& t) const {
    RayHit h;
    if (!world.raycast(v3(o), v3(dir), maxDist, h)) return false;
    entity = entityOf(h.body); t = h.t;
    return entity >= 0;
}

} // namespace foundry::scene
