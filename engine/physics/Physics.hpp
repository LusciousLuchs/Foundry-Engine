#pragma once
// Foundry physics: a self-contained 3D rigid-body engine (no graphics, no platform code; builds everywhere).
//   * shapes: sphere, box (oriented), plane (static half-space)
//   * sequential-impulse solver with warm starting, Coulomb friction, restitution, sleeping
//   * box-box via SAT + face clipping (stable stacking), sphere/box, plane contacts
//   * sweep-and-prune broadphase, layers/masks, trigger volumes with enter/exit events
//   * raycasts and overlap queries, impulses/forces, kinematic bodies
// Units: metres, kilograms, seconds; +Y up by default. Fixed timestep via World::update().
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

namespace foundry::physics {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    V3 operator-() const { return {-x, -y, -z}; }
    V3& operator+=(V3 o) { x += o.x; y += o.y; z += o.z; return *this; }
    V3& operator-=(V3 o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    float& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 v) { return std::sqrt(dot(v, v)); }
inline V3 normalize(V3 v) { float l = length(v); return l > 1e-12f ? v * (1.0f / l) : V3{0, 0, 0}; }

struct Quat {
    float w = 1, x = 0, y = 0, z = 0;
    Quat operator*(const Quat& o) const {
        return {w * o.w - x * o.x - y * o.y - z * o.z, w * o.x + x * o.w + y * o.z - z * o.y,
                w * o.y - x * o.z + y * o.w + z * o.x, w * o.z + x * o.y - y * o.x + z * o.w};
    }
    Quat normalized() const { float l = std::sqrt(w * w + x * x + y * y + z * z); return l > 0 ? Quat{w / l, x / l, y / l, z / l} : Quat{}; }
    V3 rotate(V3 v) const {
        V3 u{x, y, z}; V3 t = cross(u, v) * 2.0f;
        return v + t * w + cross(u, t);
    }
    V3 inverseRotate(V3 v) const { return Quat{w, -x, -y, -z}.rotate(v); }
    static Quat axisAngle(V3 axis, float rad) { V3 a = normalize(axis); float s = std::sin(rad * 0.5f); return {std::cos(rad * 0.5f), a.x * s, a.y * s, a.z * s}; }
    // Same convention as the scene files: rotate about X, then Y, then Z (world axes), degrees.
    static Quat fromEulerDeg(V3 d) {
        const float k = 3.14159265f / 180.0f;
        return axisAngle({0, 0, 1}, d.z * k) * axisAngle({0, 1, 0}, d.y * k) * axisAngle({1, 0, 0}, d.x * k);
    }
    V3 toEulerDeg() const {   // inverse of fromEulerDeg (y within +-90)
        const float k = 180.0f / 3.14159265f;
        float r20 = 2 * (x * z - w * y), r21 = 2 * (y * z + w * x), r22 = 1 - 2 * (x * x + y * y), r10 = 2 * (x * y + w * z), r00 = 1 - 2 * (y * y + z * z);
        return {std::atan2(r21, r22) * k, -std::asin(std::fmax(-1.0f, std::fmin(1.0f, r20))) * k, std::atan2(r10, r00) * k};
    }
};

// Double-precision position (large worlds: JoltWorld bodies, ECS transforms).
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

enum class ShapeType { Sphere, Box, Plane };
enum class BodyType { Static, Dynamic, Kinematic };

struct BodyDesc {
    BodyType type = BodyType::Dynamic;
    ShapeType shape = ShapeType::Box;
    V3 halfExtents{0.5f, 0.5f, 0.5f};   // box
    float radius = 0.5f;                // sphere
    V3 planeNormal{0, 1, 0};            // plane: points away from the solid side; plane passes through `position`
    V3 position{}; Quat rotation{};
    V3 velocity{}, angularVelocity{};
    float mass = 1.0f;                  // dynamic only; density-independent
    float friction = 0.5f, restitution = 0.0f;
    float linearDamping = 0.02f, angularDamping = 0.05f;
    bool isTrigger = false;             // detects overlaps, produces no collision response
    bool allowSleep = true;
    bool lockRotation = false;          // keeps upright (characters)
    uint32_t layer = 1, mask = 0xFFFFFFFFu;
    int userData = -1;
};

struct Body : BodyDesc {
    V3 invInertiaLocal{};               // diagonal
    float invMass = 0;
    bool sleeping = false, alive = false;
    float sleepTimer = 0;
    V3 force{}, torque{};
    int id = -1;
};

struct RayHit { int body = -1; float t = 0; V3 point{}, normal{}; };
struct ContactEvent { int a, b; bool begin; };   // trigger or collision enter/exit between bodies
struct Stats { int bodies = 0, awake = 0, pairs = 0, contacts = 0; };

class World {
public:
    V3 gravity{0, -9.81f, 0};
    int iterations = 14;
    float fixedDt = 1.0f / 60.0f;
    int maxSteps = 8;                    // per update(): spiral-of-death guard

    int add(const BodyDesc& d);          // returns a stable id
    void remove(int id);
    Body* get(int id) { return id >= 0 && size_t(id) < bodies_.size() && bodies_[size_t(id)].alive ? &bodies_[size_t(id)] : nullptr; }
    const Body* get(int id) const { return id >= 0 && size_t(id) < bodies_.size() && bodies_[size_t(id)].alive ? &bodies_[size_t(id)] : nullptr; }
    int count() const { int n = 0; for (auto& b : bodies_) n += b.alive; return n; }
    int capacity() const { return int(bodies_.size()); }

    // Advance by real time; runs whole fixed steps. Returns steps taken. alpha() = fraction toward the next step (for render interpolation).
    int update(float frameDt);
    void step(float dt);                 // one explicit step
    float alpha() const { return acc_ / fixedDt; }

    void applyImpulse(int id, V3 impulse, V3 worldPoint);
    void applyImpulse(int id, V3 impulse);
    void applyForce(int id, V3 force);
    void wake(int id);
    void setTransform(int id, V3 pos, Quat rot);   // teleport (also the way to move kinematic bodies between steps: set velocity instead for smooth pushing)

    bool raycast(V3 origin, V3 dir, float maxDist, RayHit& out, uint32_t mask = 0xFFFFFFFFu) const;
    std::vector<int> overlapSphere(V3 center, float radius, uint32_t mask = 0xFFFFFFFFu) const;

    const std::vector<ContactEvent>& events() const { return events_; }   // from the last step() / update()
    Stats stats() const { return stats_; }
    void clear() { bodies_.clear(); cache_.clear(); prevPairs_.clear(); events_.clear(); acc_ = 0; }

private:
    struct Contact { V3 point, normal; float depth; V3 localA; float jn = 0, jt1 = 0, jt2 = 0; V3 rA, rB, t1, t2; float massN = 0, massT1 = 0, massT2 = 0, bias = 0, vn0 = 0; };
    struct Manifold { int a, b; std::vector<Contact> c; };
    struct Aabb { V3 lo, hi; };
    Aabb bounds(const Body& b) const;
    bool collide(const Body& a, const Body& b, std::vector<Contact>& out) const;
    void solve(std::vector<Manifold>& ms, float dt);
    void integrateAndSleep(float dt);

    std::vector<Body> bodies_;
    std::vector<int> freeIds_;
    std::map<uint64_t, std::vector<Contact>> cache_;   // warm starting
    std::map<uint64_t, bool> prevPairs_;
    std::vector<ContactEvent> events_;
    Stats stats_;
    float acc_ = 0;
};

} // namespace foundry::physics
