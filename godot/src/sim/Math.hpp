#pragma once
// Small vector / quaternion kit for the simulation (no engine dependency, builds natively).
// World frame: x = north, y = up, z = east (right-handed). Body frame: x = forward, y = up, z = right wing.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pac {

constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.0f;
constexpr float kG = 9.80665f;
constexpr float kKnot = 0.514444f;   // m/s
constexpr float kFoot = 0.3048f;     // m

struct V3 {
    float x = 0, y = 0, z = 0;
    constexpr V3() = default;
    constexpr V3(float X, float Y, float Z) : x(X), y(Y), z(Z) {}
    constexpr V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr V3 operator-() const { return {-x, -y, -z}; }
    constexpr V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr V3 operator/(float s) const { return {x / s, y / s, z / s}; }
    V3& operator+=(V3 o) { x += o.x; y += o.y; z += o.z; return *this; }
    V3& operator-=(V3 o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    V3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};
constexpr V3 operator*(float s, V3 v) { return v * s; }
constexpr float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
constexpr V3 mul(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float len(V3 v) { return std::sqrt(dot(v, v)); }
inline V3 norm(V3 v) { float l = len(v); return l > 1e-9f ? v / l : V3{}; }
inline V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth01(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }
inline float wrapPi(float a) { while (a > kPi) a -= 2 * kPi; while (a < -kPi) a += 2 * kPi; return a; }
// Move `v` toward `target` by at most `rate * dt`.
inline float approach(float v, float target, float maxStep) {
    return v < target ? std::min(v + maxStep, target) : std::max(v - maxStep, target);
}

struct Quat {
    float w = 1, x = 0, y = 0, z = 0;
    static Quat axisAngle(V3 axis, float a) {
        V3 n = norm(axis); float s = std::sin(a * 0.5f);
        return {std::cos(a * 0.5f), n.x * s, n.y * s, n.z * s};
    }
    Quat operator*(const Quat& o) const {
        return {w * o.w - x * o.x - y * o.y - z * o.z, w * o.x + x * o.w + y * o.z - z * o.y,
                w * o.y - x * o.z + y * o.w + z * o.x, w * o.z + x * o.y - y * o.x + z * o.w};
    }
    Quat conj() const { return {w, -x, -y, -z}; }
    Quat normalized() const {
        float l = std::sqrt(w * w + x * x + y * y + z * z);
        return l > 0 ? Quat{w / l, x / l, y / l, z / l} : Quat{};
    }
    V3 rotate(V3 v) const {   // body -> world when the quaternion is the body orientation
        V3 u{x, y, z};
        V3 t = cross(u, v) * 2.0f;
        return v + t * w + cross(u, t);
    }
    V3 unrotate(V3 v) const { return conj().rotate(v); }
    // Integrate a body-frame angular velocity over dt.
    Quat integrated(V3 omegaBody, float dt) const {
        float a = len(omegaBody) * dt;
        if (a < 1e-9f) return *this;
        return ((*this) * axisAngle(omegaBody, a)).normalized();
    }
};

// Orientation from heading (from north toward east), pitch (nose up) and bank (right wing down), all radians.
inline Quat fromEuler(float heading, float pitch, float bank) {
    // body x forward, y up, z right. Heading: rotate about world up by -heading (x->z is a negative
    // rotation about +y in a right-handed frame), then pitch about body z (+ = nose up), then bank about body x.
    Quat qh = Quat::axisAngle({0, 1, 0}, -heading);
    Quat qp = Quat::axisAngle({0, 0, 1}, pitch);
    Quat qb = Quat::axisAngle({1, 0, 0}, bank);
    return (qh * qp * qb).normalized();
}
struct Euler { float heading, pitch, bank; };
inline Euler toEuler(const Quat& q) {
    V3 f = q.rotate({1, 0, 0}), u = q.rotate({0, 1, 0}), r = q.rotate({0, 0, 1});
    Euler e{};
    e.pitch = std::asin(clampf(f.y, -1, 1));
    e.heading = std::atan2(f.z, f.x);
    if (e.heading < 0) e.heading += 2 * kPi;
    e.bank = std::atan2(-r.y, u.y);   // right wing down = positive; exact for |pitch| < 90 deg
    return e;
}

// Deterministic RNG (xorshift) so simulations and tests are repeatable.
struct Rng {
    uint64_t s = 0x9E3779B97F4A7C15ull;
    explicit Rng(uint64_t seed = 1) : s(seed * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull) {}
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    float uniform() { return float(next() >> 40) / float(1ull << 24); }               // [0,1)
    float range(float a, float b) { return a + (b - a) * uniform(); }
    bool chance(float p) { return uniform() < p; }
    float normal() {   // approx N(0,1)
        float a = 0; for (int i = 0; i < 6; ++i) a += uniform();
        return (a - 3.0f) * 1.41421356f;
    }
};

struct Box { V3 lo, hi; };   // axis-aligned in the frame it is defined in
inline V3 center(const Box& b) { return (b.lo + b.hi) * 0.5f; }
// Slab test of segment p + d*t, t in [0,1]. Returns entry/exit parameters.
inline bool segBox(V3 p, V3 d, const Box& b, float& t0, float& t1) {
    t0 = 0; t1 = 1;
    const float* P = &p.x; const float* D = &d.x; const float* L = &b.lo.x; const float* H = &b.hi.x;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(D[i]) < 1e-9f) { if (P[i] < L[i] || P[i] > H[i]) return false; continue; }
        float a = (L[i] - P[i]) / D[i], c = (H[i] - P[i]) / D[i];
        if (a > c) std::swap(a, c);
        t0 = std::max(t0, a); t1 = std::min(t1, c);
        if (t0 > t1) return false;
    }
    return true;
}
inline float boxDistance(const Box& b, V3 p) {
    V3 q{std::max({b.lo.x - p.x, 0.0f, p.x - b.hi.x}), std::max({b.lo.y - p.y, 0.0f, p.y - b.hi.y}),
         std::max({b.lo.z - p.z, 0.0f, p.z - b.hi.z})};
    return len(q);
}

// International Standard Atmosphere (troposphere).
struct Air { float rho, temperatureC, pressure; };
inline Air atmosphere(float altitudeM) {
    float h = clampf(altitudeM, -500.0f, 11000.0f);
    float T = 288.15f - 0.0065f * h;
    float p = 101325.0f * std::pow(T / 288.15f, 5.2559f);
    return {p / (287.05f * T), T - 273.15f, p};
}

} // namespace pac
