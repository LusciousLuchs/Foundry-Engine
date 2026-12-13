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
//   * vehicles: wheeled (suspension, engine, gearbox, differentials, anti-roll bars) on any dynamic body
//   * fluids and air: buoyancy + drag below a water plane, lift/drag surfaces for wings, rudders and sails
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


using ShapeId = uint32_t;        // 0 = none
using BodyId = uint32_t;         // 0xffffffff = none (Jolt body index + sequence)
using ConstraintId = uint32_t;   // 0 = none
using CharacterId = uint32_t;    // 0 = none
using VehicleId = uint32_t;      // 0 = none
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

struct WheelDesc {
    V3 position;                           // suspension attachment point in body space; the wheel hangs below it
    float radius = 0.35f, width = 0.2f;
    float suspensionMin = 0.05f, suspensionMax = 0.35f;   // wheel centre travel below the attachment point (m)
    float suspensionFrequency = 1.5f, suspensionDamping = 0.5f;   // spring (Hz, damping ratio)
    float maxSteerAngle = 0;               // radians; 0 = does not steer
    float maxBrakeTorque = 1500, maxHandBrakeTorque = 0;   // N m
    bool driven = true;                    // the engine turns it (paired into axles by position)
};

struct VehicleDesc {
    std::vector<WheelDesc> wheels;
    V3 up{0, 1, 0}, forward{0, 0, 1};      // in body space
    float engineTorque = 500, minRpm = 1000, maxRpm = 6000;   // N m, engine speed range
    std::vector<float> gearRatios;         // forward gears; empty = 5-speed default
    float differentialRatio = 3.42f;
    float maxPitchRollDeg = 60;            // the vehicle is kept from rolling further than this
    float antiRollStiffness = 1000;        // N m / rad per axle (0 = no anti-roll bars)
};

// A lift/drag surface (wing, tail, fin, sail, keel). Flat-plate model: lift grows linearly with the angle of attack
// up to the stall angle, then drops; drag = cd0 + pressure drag.
struct AeroSurface {
    V3 position;                           // centre of pressure, body space
    V3 normal{0, 1, 0};                    // lift side, body space
    float area = 1;                        // m^2
    float liftSlope = 5.0f;                // per radian (a real wing is 2 pi times its efficiency)
    float stallDeg = 15;
    float cd0 = 0.03f;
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
    // Awake dynamic and kinematic bodies (cheap: Jolt keeps the list; use it to sync only what moved).
    void activeBodies(std::vector<BodyId>& out) const;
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

    // ---- vehicles (the body must be dynamic; wheels collide with every layer the body collides with) ----
    VehicleId addVehicle(BodyId body, const VehicleDesc& desc);
    void removeVehicle(VehicleId v);
    // forward -1..1 (negative = reverse), right -1..1 steering, brake and handBrake 0..1. Keep calling every step.
    void setVehicleInput(VehicleId v, float forward, float right, float brake, float handBrake);
    float vehicleEngineRpm(VehicleId v) const;
    int vehicleGear(VehicleId v) const;                    // > 0 forward, < 0 reverse, 0 neutral
    bool wheelContact(VehicleId v, int wheel) const;
    BodyId wheelContactBody(VehicleId v, int wheel) const;
    float wheelSuspensionLength(VehicleId v, int wheel) const;
    // World transform of a wheel for drawing: the rendered model's Y axis is the axle (like a Y-up cylinder mesh).
    void wheelTransform(VehicleId v, int wheel, DV3& position, Quat& rotation) const;
    size_t vehicleCount() const;

    // ---- fluids and air (call every step, before step(), with the same dt; forces/impulses last one step) ----
    // Buoyancy and drag for the part of the body below the plane through surfacePoint (surfaceNormal points out of the
    // water). buoyancy: 1 = neutral, 2 = floats half submerged when the body is uniform, < 1 sinks. Drags are per
    // second (Jolt's model; 0.5 / 0.05 are good starts). Returns true if any part is submerged. Needs a shape with
    // volume (convex shapes and compounds of them, not triangle meshes).
    bool applyBuoyancy(BodyId id, DV3 surfacePoint, V3 surfaceNormal, float buoyancy, float linearDrag, float angularDrag,
                       V3 fluidVelocity, float dt);
    // Lift and drag on each surface from the body's motion through air (or water: density 1000) moving at `wind`.
    void applyAero(BodyId id, const AeroSurface* surfaces, int count, float density = 1.225f, V3 wind = {0, 0, 0});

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
