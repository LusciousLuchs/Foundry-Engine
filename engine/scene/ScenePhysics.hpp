#pragma once
// Runs a Scene through the physics engine: brushes with body=dynamic|kinematic|static (or solid brushes, which are
// static colliders) become rigid bodies, triggers become overlap volumes. Pure C++, no graphics.
#include "physics/Physics.hpp"
#include "scene/Scene.hpp"
#include <string>
#include <vector>

namespace foundry::scene {

struct PhysicsEvent { std::string a, b; bool begin; };   // entity names; begin=false is the exit

class ScenePhysics {
public:
    physics::World world;
    // Creates a body per entity. Call again to restart. The scene must outlive the simulation (names are looked up in it).
    void build(const Scene& scene);
    // Advances by real time (fixed steps inside). Returns the entity events of those steps.
    const std::vector<PhysicsEvent>& update(float dt);
    // Writes simulated positions/rotations back into `scene` (dynamic and kinematic bodies only).
    void writeBack(Scene& scene) const;
    // Moves a kinematic/dynamic entity's body (teleports) and optionally sets its velocity (kinematic pushing).
    void setEntityTransform(int entityIndex, Vector3 pos, Vector3 rotDeg);
    void setEntityVelocity(int entityIndex, Vector3 v);
    // Adds a kinematic box proxy (e.g. the player); returns a body id.
    int addProxyBox(Vector3 center, Vector3 half);
    int bodyOf(int entityIndex) const { return entityIndex >= 0 && size_t(entityIndex) < bodyOf_.size() ? bodyOf_[size_t(entityIndex)] : -1; }
    int entityOf(int bodyId) const { return bodyId >= 0 && size_t(bodyId) < entityOf_.size() ? entityOf_[size_t(bodyId)] : -1; }
    // Nearest entity hit by a ray in the simulated world.
    bool raycast(Vector3 origin, Vector3 dir, float maxDist, int& entityIndex, float& t) const;

private:
    std::vector<int> bodyOf_, entityOf_;
    std::vector<PhysicsEvent> events_;
    const Scene* scene_ = nullptr;
    float accum_ = 0;
};

} // namespace foundry::scene
