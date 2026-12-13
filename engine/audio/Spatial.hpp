#pragma once
// 3D sound math: distance attenuation, stereo pan, Doppler pitch and occlusion for one emitter heard by one listener.
// Pure C++, no audio device (the compat layer's PlaySound3D voices use it every frame). Positions are doubles so
// emitters and the listener can sit kilometres from the origin.
#include <algorithm>
#include <cmath>

namespace foundry::audio {

struct Vec3d { double x = 0, y = 0, z = 0; };
struct Vec3f { float x = 0, y = 0, z = 0; };

struct Listener {
    Vec3d position;
    Vec3f forward{0, 0, -1}, up{0, 1, 0};   // need not be normalised
    Vec3f velocity;                          // m/s (Doppler)
};

enum class Rolloff : unsigned char {
    Inverse,       // gain = min / (min + rolloff * (d - min)); natural, never quite silent before maxDistance
    Linear,        // gain falls linearly from 1 at minDistance to 0 at maxDistance
    Exponential,   // gain = (d / min) ^ -rolloff
};

struct EmitterParams {
    float minDistance = 1.0f;     // full volume inside this radius
    float maxDistance = 60.0f;    // silent (and culled) beyond this
    float rolloff = 1.0f;
    Rolloff model = Rolloff::Inverse;
    float doppler = 1.0f;         // 0 = off
    float spread = 0.0f;          // 0 = point source; 1 = fully enveloping (no pan) - large sources like rain or engines
    float occlusion = 0.0f;       // 0 = clear line of sight, 1 = fully blocked (the game decides, e.g. with raycasts)
    float occlusionGain = 0.25f;  // gain when fully occluded
};

struct SpatialResult {
    float gain = 0;               // 0..1, multiply with the sound's own volume
    float pan = 0;                // -1 left .. +1 right
    float pitch = 1;              // Doppler factor
    float distance = 0;
    bool audible = false;
};

inline SpatialResult spatialize(const Listener& l, Vec3d pos, Vec3f vel, const EmitterParams& p, float speedOfSound = 343.0f) {
    SpatialResult r;
    const double dx = pos.x - l.position.x, dy = pos.y - l.position.y, dz = pos.z - l.position.z;
    const float d = float(std::sqrt(dx * dx + dy * dy + dz * dz));
    r.distance = d;
    const float mn = std::max(1e-3f, p.minDistance), mx = std::max(mn + 1e-3f, p.maxDistance);
    if (d >= mx) return r;
    float g;
    const float dc = std::max(d, mn);
    switch (p.model) {
        case Rolloff::Linear: g = 1.0f - (dc - mn) / (mx - mn); break;
        case Rolloff::Exponential: g = std::pow(dc / mn, -p.rolloff); break;
        default: g = mn / (mn + p.rolloff * (dc - mn)); break;
    }
    // fade the last 10% of the range so Inverse/Exponential reach zero at maxDistance instead of popping out
    const float fadeStart = mx * 0.9f;
    if (d > fadeStart) g *= (mx - d) / (mx - fadeStart);
    const float occ = std::clamp(p.occlusion, 0.0f, 1.0f);
    g *= 1.0f + occ * (p.occlusionGain - 1.0f);
    r.gain = std::clamp(g, 0.0f, 1.0f);

    // pan from the direction in the listener's frame: right = forward x up
    if (d > 1e-4f) {
        const float fx = l.forward.x, fy = l.forward.y, fz = l.forward.z, ux = l.up.x, uy = l.up.y, uz = l.up.z;
        float rx = fy * uz - fz * uy, ry = fz * ux - fx * uz, rz = fx * uy - fy * ux;
        const float rl = std::sqrt(rx * rx + ry * ry + rz * rz);
        if (rl > 1e-6f) {
            rx /= rl; ry /= rl; rz /= rl;
            float side = float((dx * rx + dy * ry + dz * rz) / d);       // -1..1
            const float closeness = std::clamp(d / mn, 0.0f, 1.0f);      // inside minDistance the pan narrows
            const float spread = std::clamp(p.spread, 0.0f, 1.0f);
            r.pan = std::clamp(side * closeness * (1.0f - spread), -1.0f, 1.0f);
        }
    }

    // Doppler: velocities along the listener->emitter line (positive = moving apart)
    if (p.doppler > 0 && d > 1e-4f) {
        const float ux = float(dx / d), uy = float(dy / d), uz = float(dz / d);
        const float vl = l.velocity.x * ux + l.velocity.y * uy + l.velocity.z * uz;   // listener towards emitter
        const float ve = vel.x * ux + vel.y * uy + vel.z * uz;                         // emitter away from listener
        const float c = speedOfSound, lim = c * 0.5f;
        const float a = std::clamp(vl * p.doppler, -lim, lim), b = std::clamp(ve * p.doppler, -lim, lim);
        r.pitch = std::clamp((c + a) / (c + b), 0.5f, 2.0f);
    }
    r.audible = r.gain > 1e-4f;
    return r;
}

} // namespace foundry::audio
