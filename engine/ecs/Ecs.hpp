#pragma once
// Foundry ECS: EnTT (third_party/entt, MIT) plus a few engine components and systems.
//
//   foundry::ecs::Registry reg;
//   auto e = reg.create();
//   reg.emplace<Transform>(e, Transform{{x, y, z}});
//   reg.emplace<Renderable>(e, Renderable{brickMesh, {255, 0, 0, 255}});
//   bindPhysics(reg, world);                       // destroying an entity removes its Body from the JoltWorld
//   attachBody(reg, e, world, desc);               // creates the Jolt body at the entity's transform
//   ...
//   world.step(dt); syncFromPhysics(reg, world);   // body poses -> Transform
//   gatherInstances(reg, cameraOrigin, batches);   // camera-relative matrices grouped by mesh, for drawMeshInstanced
//   rend.drawMeshInstanced(b.mesh, b.matrices.data(), b.colors.data(), b.count(), b.materials.data());
//
// Everything is plain EnTT, so games add their own components and views freely.
#include "core/LargeWorld.hpp"
#include "core/Profile.hpp"
#include "physics/JoltWorld.hpp"
#include <entt/entt.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace foundry::ecs {

using Registry = entt::registry;
using Entity = entt::entity;
constexpr Entity kNull = entt::null;

using physics::DV3;
using physics::Quat;
using physics::V3;

struct Transform {
    DV3 position;            // world space, double precision
    Quat rotation;
    V3 scale{1, 1, 1};
};

struct Body {                // a JoltWorld rigid body driven by (or driving) the Transform
    physics::BodyId id = physics::kNoBody;
};

struct Renderable {          // drawn with instancing: `mesh` is a renderer mesh id (compat Mesh::vaoId)
    int mesh = 0;
    uint8_t color[4]{255, 255, 255, 255};
    bool visible = true;
    uint8_t material[4]{0, 0, 0, 0};   // see pbr(): roughness, metallic, emissive, flags (all zero = renderer default)
};

// Per-instance PBR bytes for Renderable::material / Renderer::drawMeshInstanced. emissive 0..8 (multiples of albedo).
inline void pbr(uint8_t out[4], float roughness, float metallic, float emissive = 0, bool water = false) {
    auto u8 = [](float v) { return uint8_t((v < 0 ? 0 : v > 1 ? 1 : v) * 255.0f + 0.5f); };
    out[0] = u8(roughness); out[1] = u8(metallic); out[2] = u8(emissive / 8.0f); out[3] = uint8_t(1 | (water ? 2 : 0));
}

struct Name { std::string value; };

// ---- physics ----
namespace detail {
inline physics::JoltWorld*& boundWorld(Registry& reg) {
    return reg.ctx().contains<physics::JoltWorld*>() ? reg.ctx().get<physics::JoltWorld*>() : reg.ctx().emplace<physics::JoltWorld*>(nullptr);
}
inline void onBodyDestroyed(Registry& reg, Entity e) {
    physics::JoltWorld* w = boundWorld(reg);
    const Body& b = reg.get<Body>(e);
    if (w && b.id != physics::kNoBody) w->removeBody(b.id);
}
} // namespace detail

// Removing a Body component (or destroying its entity) removes the body from `world`.
inline void bindPhysics(Registry& reg, physics::JoltWorld& world) {
    detail::boundWorld(reg) = &world;
    reg.on_destroy<Body>().connect<&detail::onBodyDestroyed>();
}

// Creates a body at the entity's Transform (desc.position/rotation are overwritten; userData = entity id).
inline physics::BodyId attachBody(Registry& reg, Entity e, physics::JoltWorld& world, physics::JoltBodyDesc desc, bool activate = true) {
    if (const Transform* t = reg.try_get<Transform>(e)) { desc.position = t->position; desc.rotation = t->rotation; }
    else reg.emplace<Transform>(e, Transform{desc.position, desc.rotation});
    desc.userData = uint64_t(entt::to_integral(e));
    physics::BodyId id = world.addBody(desc, activate);
    reg.emplace_or_replace<Body>(e, Body{id});
    return id;
}

// The entity a body belongs to (from its user data), or kNull.
inline Entity entityOf(const Registry& reg, const physics::JoltWorld& world, physics::BodyId id) {
    if (!world.valid(id)) return kNull;
    Entity e = Entity(uint32_t(world.userData(id)));
    return reg.valid(e) ? e : kNull;
}

// Copies poses of awake dynamic/kinematic bodies into their Transforms. Returns how many changed. Only the bodies
// Jolt reports as active are visited, so a world of 100k sleeping or static bodies costs nothing here.
inline size_t syncFromPhysics(Registry& reg, const physics::JoltWorld& world) {
    FOUNDRY_ZONE("ecs.syncFromPhysics");
    thread_local std::vector<physics::BodyId> active;
    world.activeBodies(active);
    size_t n = 0;
    for (physics::BodyId id : active) {
        const Entity e = Entity(uint32_t(world.userData(id)));
        if (!reg.valid(e)) continue;
        const Body* b = reg.try_get<Body>(e);
        Transform* t = reg.try_get<Transform>(e);
        if (!b || !t || b->id != id) continue;   // not an ECS-owned body (user data is something else)
        t->position = world.position(id);
        t->rotation = world.rotation(id);
        ++n;
    }
    return n;
}

// Teleports kinematic/static bodies to their Transforms (for entities moved by gameplay code).
inline void syncToPhysics(Registry& reg, physics::JoltWorld& world, Entity e) {
    const Transform* t = reg.try_get<Transform>(e);
    const Body* b = reg.try_get<Body>(e);
    if (t && b && b->id != physics::kNoBody) world.setTransform(b->id, t->position, t->rotation);
}

// ---- rendering ----
struct InstanceBatch {
    int mesh = 0;
    std::vector<float> matrices;   // 16 floats per instance, column-major (raylib MatrixToFloatV / Renderer layout)
    std::vector<uint8_t> colors;   // 4 per instance
    std::vector<uint8_t> materials;   // 4 per instance (Renderable::material)
    uint32_t count() const { return uint32_t(colors.size() / 4); }
};

// Column-major model matrix relative to `origin` (camera-relative rendering keeps float precision far from (0,0,0)).
inline void modelMatrix(const Transform& t, DV3 origin, float out[16]) {
    RenderOrigin ro;
    ro.origin = origin;
    ro.model(t.position, t.rotation, t.scale, out);
}

// For entities that never move (static bricks, props): a separate component so gatherInstances (every frame) only
// walks the moving set. Gather these with gatherStatic once, again after edits or a render-origin rebase.
struct StaticRenderable : Renderable {};

namespace detail {
template <class R, class View>
inline void gatherInto(View view, DV3 origin, std::vector<InstanceBatch>& batches) {
    for (InstanceBatch& b : batches) { b.matrices.clear(); b.colors.clear(); b.materials.clear(); }
    InstanceBatch* last = nullptr;
    for (auto [e, t, r] : view.each()) {
        if (!r.visible || r.mesh <= 0) continue;
        InstanceBatch* batch = last && last->mesh == r.mesh ? last : nullptr;
        if (!batch) for (InstanceBatch& b : batches) if (b.mesh == r.mesh) { batch = &b; break; }
        if (!batch) { batches.push_back({}); batch = &batches.back(); batch->mesh = r.mesh; last = nullptr; }
        last = batch;
        const size_t at = batch->matrices.size();
        batch->matrices.resize(at + 16);
        modelMatrix(t, origin, &batch->matrices[at]);
        batch->colors.insert(batch->colors.end(), r.color, r.color + 4);
        batch->materials.insert(batch->materials.end(), r.material, r.material + 4);
    }
}
} // namespace detail

// Groups visible Renderables by mesh. `batches` is reused between frames (cleared, capacity kept).
inline void gatherInstances(Registry& reg, DV3 origin, std::vector<InstanceBatch>& batches) {
    FOUNDRY_ZONE("ecs.gather");
    detail::gatherInto<Renderable>(reg.view<Transform, Renderable>(), origin, batches);
}
// The StaticRenderables, same layout.
inline void gatherStatic(Registry& reg, DV3 origin, std::vector<InstanceBatch>& batches) {
    detail::gatherInto<StaticRenderable>(reg.view<Transform, StaticRenderable>(), origin, batches);
}

} // namespace foundry::ecs
