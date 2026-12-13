#pragma once
// Foundry's heavy-duty physics backend: Jolt Physics (third_party/JoltPhysics, MIT) behind a small API whose header
// does not include Jolt. Positions are double precision (worlds of many kilometres stay stable); rotations,
// velocities and shape sizes are float.
//
//   * shapes: box, sphere, capsule, cylinder, convex hull, triangle mesh, compound (children with local transforms)
//   * bodies: static / kinematic / dynamic, sensors, 16 user collision layers with a collision matrix
//   * constraints: fixed, point, hinge (limits + motor), slider (limits + motor), distance (min/max, spring)
//   * queries: raycasts that report which compound child was hit, sphere overlaps
//   * characters: capsule CharacterVirtual (slopes, stairs, moving platforms, pushes bodies)
//   * contact + sensor events collected per step; whole-world state save/restore (rollback, replays, join state)
//
// Jolt is multithreaded: step() runs on an internal pool (Config::threads). Everything here must be called from one
// thread at a time (the thread that calls step()).
#include "physics/Physics.hpp"   // V3, Quat
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace foundry::physics {

struct DV3 {
    double x = 0, y = 0, z = 0;
    DV3() = default;
    DV3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
    DV3(V3 v) : x(v.x), y(v.y), z(v.z) {}
    DV3 operator+(DV3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    DV3 operator-(DV3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    DV3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 toFloat() const { return {float(x), float(y), float(z)}; }
};

using ShapeId = uint32_t;        // 0 = none
using BodyId = uint32_t;         // 0xffffffff = none (Jolt body index + sequence)
using ConstraintId = uint32_t;   // 0 = none
using CharacterId = uint32_t;    // 0 = none
constexpr BodyId kNoBody = 0xffffffffu;

enum class Motion : uint8_t { Static, Kinematic, Dynamic };

struct CompoundChild { ShapeId shape = 0; V3 position; Quat rotation; };

struct JoltBodyDesc {
    ShapeId shape = 0;
    DV3 position;
    Quat rotation;
    Motion motion = Motion::Dynamic;
    uint8_t layer = 1;             // user layer 0..15 (see Config::collide)
    bool sensor = false;           // reports overlaps, no collision response
    bool allowSleep = true;
    bool continuous = false;       // linear-cast CCD for fast small bodies
    float friction = 0.6f, restitution = 0.0f;
    float linearDamping = 0.05f, angularDamping = 0.05f, gravityFactor = 1.0f;
    float mass = 0;                // > 0 overrides the mass computed from shape density
    V3 linearVelocity, angularVelocity;
    uint64_t userData = 0;
};

struct JoltRayHit {
    BodyId body = kNoBody;
    float fraction = 1;            // along origin + direction * maxDistance
    DV3 point;
    V3 normal;
    int child = -1;                // index of the compound child that was hit (-1 for non-compound shapes)
    uint64_t userData = 0;
};

struct JoltContact {
    enum Kind : uint8_t { Begin, End } kind = Begin;
    BodyId a = kNoBody, b = kNoBody;
    bool sensor = false;           // one of the two bodies is a sensor
    DV3 point;                     // Begin only
    V3 normal;                     // Begin only: from a towards b
    float approachSpeed = 0;       // Begin only: relative normal speed (for impact sounds / damage)
};

struct CharacterDesc {
    float radius = 0.3f, height = 1.8f;    // capsule; position is at the feet
    float maxSlopeDeg = 50.0f;
    float maxStepHeight = 0.4f;            // stairs / brick edges
    float mass = 70.0f, maxPushForce = 300.0f;
    uint8_t layer = 1;
    uint64_t userData = 0;
};

class JoltWorld {
public:
    struct Config {
        int threads = -1;                  // worker threads; -1 = hardware threads - 1, 0 = run on the caller
        uint32_t maxBodies = 65536, maxBodyPairs = 65536, maxContactConstraints = 32768;
        V3 gravity{0, -9.81f, 0};
        float penetrationSlop = 0.004f;    // allowed resting overlap (Jolt's default 2 cm is a sixth of a plate)
        bool collide[16][16];              // user-layer collision matrix (symmetric); all true by default
        Config();
        void setCollide(int a, int b, bool on) { collide[a][b] = collide[b][a] = on; }
    };

    JoltWorld();
    explicit JoltWorld(const Config& cfg);
    ~JoltWorld();
    JoltWorld(const JoltWorld&) = delete;
    JoltWorld& operator=(const JoltWorld&) = delete;

    // ---- shapes (reference counted by the bodies that use them; release your handle when done) ----
    ShapeId createBox(V3 halfExtents, float density = 1000.0f, float convexRadius = 0.02f);
    ShapeId createSphere(float radius, float density = 1000.0f);
    ShapeId createCapsule(float halfHeightOfCylinder, float radius, float density = 1000.0f);   // along Y
    ShapeId createCylinder(float halfHeight, float radius, float density = 1000.0f);             // along Y
    ShapeId createConvexHull(const std::vector<V3>& points, float density = 1000.0f, float convexRadius = 0.01f);
    ShapeId createMesh(const std::vector<V3>& triangleVertices);   // 3 per triangle; static/kinematic bodies only
    ShapeId createCompound(const std::vector<CompoundChild>& children);
    ShapeId createScaled(ShapeId shape, V3 scale);
    ShapeId createOffsetCenterOfMass(ShapeId shape, V3 offset);
    void releaseShape(ShapeId shape);
    const std::string& lastError() const { return error_; }
    V3 shapeCenterOfMass(ShapeId shape) const;

    // ---- bodies ----
    BodyId addBody(const JoltBodyDesc& desc, bool activate = true);
    void removeBody(BodyId id);
    bool valid(BodyId id) const;
    size_t bodyCount() const;

    DV3 position(BodyId id) const;              // body origin (shape space origin, not the centre of mass)
    Quat rotation(BodyId id) const;
    DV3 centerOfMass(BodyId id) const;
    V3 linearVelocity(BodyId id) const;
    V3 angularVelocity(BodyId id) const;
    float mass(BodyId id) const;
    bool active(BodyId id) const;
    Motion motion(BodyId id) const;
    uint64_t userData(BodyId id) const;
    void setUserData(BodyId id, uint64_t data);

    void setTransform(BodyId id, DV3 position, Quat rotation, bool activate = true);   // teleport
    void moveKinematic(BodyId id, DV3 targetPosition, Quat targetRotation, float dt);  // velocity to reach target in dt
    void setLinearVelocity(BodyId id, V3 v);
    void setAngularVelocity(BodyId id, V3 w);
    void addForce(BodyId id, V3 force);                    // at the centre of mass, cleared after each step
    void addForceAt(BodyId id, V3 force, DV3 point);
    void addTorque(BodyId id, V3 torque);
    void addImpulse(BodyId id, V3 impulse);
    void addImpulseAt(BodyId id, V3 impulse, DV3 point);
    void setMotion(BodyId id, Motion motion);
    void setShape(BodyId id, ShapeId shape, bool updateMass = true);   // e.g. a brick assembly gained or lost a part
    void setFriction(BodyId id, float f);
    void setRestitution(BodyId id, float r);
    void setGravityFactor(BodyId id, float g);
    void activate(BodyId id);
    void deactivate(BodyId id);

    // ---- constraints (points/axes in world space at creation time; the two bodies stop colliding with each other) ----
    ConstraintId addFixed(BodyId a, BodyId b);
    ConstraintId addPoint(BodyId a, BodyId b, DV3 worldPoint);
    // limits in radians (min <= 0 <= max); minLimit > maxLimit = free rotation
    ConstraintId addHinge(BodyId a, BodyId b, DV3 worldPoint, V3 axis, float minLimit = 1, float maxLimit = -1);
    // limits in metres along the axis; minLimit > maxLimit = unlimited
    ConstraintId addSlider(BodyId a, BodyId b, DV3 worldPoint, V3 axis, float minLimit = 1, float maxLimit = -1);
    // frequency > 0 makes the min/max limits springy (Hz, damping ratio)
    ConstraintId addDistance(BodyId a, BodyId b, DV3 pointA, DV3 pointB, float minDistance = -1, float maxDistance = -1,
                             float frequency = 0, float damping = 0);
    void removeConstraint(ConstraintId c);
    void setConstraintEnabled(ConstraintId c, bool enabled);
    // Motors: hinge = angular velocity (rad/s) or angle (rad); slider = velocity (m/s) or position (m). Position motors
    // are 2 Hz critically damped springs, so a load sags a little (gravity on a vertical slider: ~6 cm).
    // maxForce is torque (N m) for hinges, force (N) for sliders. setMotorOff() makes the joint free again.
    void setMotorVelocity(ConstraintId c, float target, float maxForce);
    void setMotorPosition(ConstraintId c, float target, float maxForce);
    void setMotorOff(ConstraintId c);
    float hingeAngle(ConstraintId c) const;
    float sliderPosition(ConstraintId c) const;
    // Sum of the impulse magnitudes the constraint's parts (position, rotation, limits, motor) applied in the last step
    // (N s, or N m s for rotation): compare with a threshold to break joints.
    float constraintImpulse(ConstraintId c) const;
    size_t constraintCount() const;

    // ---- simulation ----
    void step(float dt, int collisionSteps = 1);
    void setGravity(V3 g);
    V3 gravity() const;
    const std::vector<JoltContact>& contactEvents() const { return events_; }   // from the last step()
    // Call after adding many static bodies at once (faster broadphase queries).
    void optimizeBroadPhase();

    // ---- queries ----
    // layerMask: bit i = user layer i. ignore: one body to skip (e.g. the caster).
    bool raycast(DV3 origin, V3 direction, float maxDistance, JoltRayHit& hit, uint16_t layerMask = 0xffff, BodyId ignore = kNoBody) const;
    std::vector<BodyId> overlapSphere(DV3 center, float radius, uint16_t layerMask = 0xffff) const;

    // ---- characters ----
    CharacterId addCharacter(const CharacterDesc& desc, DV3 feetPosition);
    void removeCharacter(CharacterId c);
    // Walk with a horizontal velocity (m/s); jumpSpeed > 0 jumps if grounded. Call once per step with the step dt.
    void moveCharacter(CharacterId c, V3 horizontalVelocity, float jumpSpeed, float dt);
    DV3 characterPosition(CharacterId c) const;
    void setCharacterPosition(CharacterId c, DV3 feetPosition);
    V3 characterVelocity(CharacterId c) const;
    bool characterGrounded(CharacterId c) const;
    BodyId characterGround(CharacterId c) const;   // the body it stands on (kNoBody if none)

    // ---- state (determinism: same binary + same inputs = same results) ----
    std::vector<uint8_t> saveState() const;
    bool restoreState(const std::vector<uint8_t>& data);

private:
    struct Impl;
    std::unique_ptr<Impl> m_;
    std::vector<JoltContact> events_;
    std::string error_;
};

} // namespace foundry::physics
