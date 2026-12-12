#pragma once
// Collision against a Scene's solid brushes, and a walking character controller. Pure C++ (no graphics).
// Brush colliders are axis-aligned boxes around each entity's transformed bounds (conservative for rotated or
// round shapes); planes are treated as thick slabs so nothing falls through a floor.
#include "scene/Scene.hpp"
#include <vector>

namespace foundry::scene {

struct AABB { Vector3 lo, hi; };

// World-space box of a brush entity (false for lights, spawns, triggers, markers).
bool entityBounds(const Scene& scene, const Entity& e, AABB& out);
// All solid, visible brushes (cached by the caller; rebuild when scene.revision() changes).
std::vector<AABB> solidBoxes(const Scene& scene);
// Index of every trigger whose volume contains `point` (exact for rotated boxes).
std::vector<int> triggersAt(const Scene& scene, Vector3 point);
// First spawn entity, or nullptr.
const Entity* findSpawn(const Scene& scene);

struct Walker {
    Vector3 pos{0, 0, 0};          // feet
    Vector3 vel{0, 0, 0};
    float radius = 0.3f, height = 1.8f, eye = 1.6f;
    float gravity = 22.0f, jumpSpeed = 7.5f, stepHeight = 0.35f;
    bool onGround = false;
};
// One simulation step: `wish` is the desired horizontal velocity in world units/s.
void stepWalker(Walker& w, const std::vector<AABB>& solids, Vector3 wish, bool jump, float dt);

} // namespace foundry::scene
