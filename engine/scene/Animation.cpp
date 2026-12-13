#include "scene/Animation.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace foundry::scene {

void trsMatrix(const NodeTrs& x, float o[16]) {
    const float qx = x.r[0], qy = x.r[1], qz = x.r[2], qw = x.r[3];
    const float xx = qx * qx, yy = qy * qy, zz = qz * qz, xy = qx * qy, xz = qx * qz, yz = qy * qz, wx = qw * qx, wy = qw * qy, wz = qw * qz;
    o[0] = (1 - 2 * (yy + zz)) * x.s[0]; o[1] = 2 * (xy + wz) * x.s[0];       o[2] = 2 * (xz - wy) * x.s[0];       o[3] = 0;
    o[4] = 2 * (xy - wz) * x.s[1];       o[5] = (1 - 2 * (xx + zz)) * x.s[1]; o[6] = 2 * (yz + wx) * x.s[1];       o[7] = 0;
    o[8] = 2 * (xz + wy) * x.s[2];       o[9] = 2 * (yz - wx) * x.s[2];       o[10] = (1 - 2 * (xx + yy)) * x.s[2]; o[11] = 0;
    o[12] = x.t[0]; o[13] = x.t[1]; o[14] = x.t[2]; o[15] = 1;
}

void mulMat4(const float* a, const float* b, float* out) {
    float r[16];
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            r[c * 4 + row] = a[row] * b[c * 4] + a[4 + row] * b[c * 4 + 1] + a[8 + row] * b[c * 4 + 2] + a[12 + row] * b[c * 4 + 3];
    std::memcpy(out, r, sizeof r);
}

static void quatNormalize(float* q) {
    float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 0) for (int i = 0; i < 4; ++i) q[i] /= l; else { q[0] = q[1] = q[2] = 0; q[3] = 1; }
}

void quatSlerp(const float* a, const float* b, float t, float* out) {
    float bb[4] = {b[0], b[1], b[2], b[3]};
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) { d = -d; for (float& x : bb) x = -x; }
    float wa, wb;
    if (d > 0.9995f) { wa = 1 - t; wb = t; }                  // nearly parallel: nlerp
    else { float th = std::acos(d), s = std::sin(th); wa = std::sin((1 - t) * th) / s; wb = std::sin(t * th) / s; }
    for (int i = 0; i < 4; ++i) out[i] = wa * a[i] + wb * bb[i];
    quatNormalize(out);
}

Pose restPose(const GltfModel& m) {
    Pose p;
    resetPose(m, p);
    computeWorld(m, p);
    return p;
}

void resetPose(const GltfModel& m, Pose& p) {
    p.local.resize(m.nodes.size());
    for (size_t i = 0; i < m.nodes.size(); ++i) {
        const GltfNode& n = m.nodes[i];
        std::copy(n.t, n.t + 3, p.local[i].t); std::copy(n.r, n.r + 4, p.local[i].r); std::copy(n.s, n.s + 3, p.local[i].s);
    }
}

// Value of a sampler at time t (already clamped), comps floats into out.
static void evalSampler(const GltfAnimSampler& s, float t, float* out) {
    const size_t n = s.times.size(), c = size_t(s.comps);
    const bool cubic = s.interp == GltfAnimSampler::CubicSpline;
    auto value = [&](size_t k) { return s.values.data() + (cubic ? (k * 3 + 1) * c : k * c); };
    if (n == 0) return;
    if (n == 1 || t <= s.times.front()) { std::memcpy(out, value(0), c * sizeof(float)); return; }
    if (t >= s.times.back()) { std::memcpy(out, value(n - 1), c * sizeof(float)); return; }
    size_t k = size_t(std::upper_bound(s.times.begin(), s.times.end(), t) - s.times.begin()) - 1;
    const float t0 = s.times[k], t1 = s.times[k + 1], dt = t1 - t0, u = dt > 0 ? (t - t0) / dt : 0;
    if (s.interp == GltfAnimSampler::Step) { std::memcpy(out, value(k), c * sizeof(float)); return; }
    if (cubic) {
        const float* v0 = value(k); const float* b0 = s.values.data() + (k * 3 + 2) * c;      // out-tangent of k
        const float* v1 = value(k + 1); const float* a1 = s.values.data() + (k + 1) * 3 * c;   // in-tangent of k+1
        const float u2 = u * u, u3 = u2 * u;
        const float h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
        for (size_t i = 0; i < c; ++i) out[i] = h00 * v0[i] + h10 * dt * b0[i] + h01 * v1[i] + h11 * dt * a1[i];
        if (c == 4) quatNormalize(out);
        return;
    }
    if (c == 4) { quatSlerp(value(k), value(k + 1), u, out); return; }
    for (size_t i = 0; i < c; ++i) out[i] = value(k)[i] + (value(k + 1)[i] - value(k)[i]) * u;
}

void sampleAnimation(const GltfModel& m, int anim, float time, Pose& p, float weight, bool loop) {
    if (anim < 0 || size_t(anim) >= m.animations.size() || weight <= 0) return;
    if (p.local.size() != m.nodes.size()) resetPose(m, p);
    const GltfAnimation& a = m.animations[size_t(anim)];
    if (loop && a.duration > 0) { time = std::fmod(time, a.duration); if (time < 0) time += a.duration; }
    weight = std::min(weight, 1.0f);
    for (const GltfAnimChannel& ch : a.channels) {
        if (ch.node < 0 || size_t(ch.node) >= p.local.size()) continue;
        float v[4];
        evalSampler(a.samplers[size_t(ch.sampler)], time, v);
        NodeTrs& x = p.local[size_t(ch.node)];
        if (ch.path == GltfAnimChannel::Rotation) {
            if (weight >= 1) std::copy(v, v + 4, x.r); else quatSlerp(x.r, v, weight, x.r);
        } else {
            float* dst = ch.path == GltfAnimChannel::Translation ? x.t : x.s;
            for (int i = 0; i < 3; ++i) dst[i] = weight >= 1 ? v[i] : dst[i] + (v[i] - dst[i]) * weight;
        }
    }
}

void blendPoses(const Pose& a, const Pose& b, float t, Pose& out) {
    const size_t n = std::min(a.local.size(), b.local.size());
    out.local.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const NodeTrs &x = a.local[i], &y = b.local[i];
        NodeTrs r;
        for (int k = 0; k < 3; ++k) { r.t[k] = x.t[k] + (y.t[k] - x.t[k]) * t; r.s[k] = x.s[k] + (y.s[k] - x.s[k]) * t; }
        quatSlerp(x.r, y.r, t, r.r);
        out.local[i] = r;
    }
}

void computeWorld(const GltfModel& m, Pose& p, const float* root) {
    if (p.local.size() != m.nodes.size()) resetPose(m, p);
    p.world.resize(m.nodes.size() * 16);
    for (int n : m.order) {
        float* w = p.world.data() + size_t(n) * 16;
        trsMatrix(p.local[size_t(n)], w);
        const int parent = m.nodes[size_t(n)].parent;
        if (parent >= 0) mulMat4(p.world.data() + size_t(parent) * 16, w, w);
        else if (root) mulMat4(root, w, w);
    }
}

int findNode(const GltfModel& m, std::string_view name) {
    for (size_t i = 0; i < m.nodes.size(); ++i) if (m.nodes[i].name == name) return int(i);
    return -1;
}
int findAnimation(const GltfModel& m, std::string_view name) {
    for (size_t i = 0; i < m.animations.size(); ++i) if (m.animations[i].name == name) return int(i);
    return -1;
}

void skinMatrices(const GltfModel& m, int skin, const Pose& p, std::vector<float>& out) {
    out.clear();
    if (skin < 0 || size_t(skin) >= m.skins.size() || p.world.size() != m.nodes.size() * 16) return;
    const GltfSkin& s = m.skins[size_t(skin)];
    out.resize(s.joints.size() * 16);
    for (size_t j = 0; j < s.joints.size(); ++j)
        mulMat4(p.worldOf(s.joints[j]), s.inverseBind.data() + j * 16, out.data() + j * 16);
}

void skinPrimitive(const GltfPrimitive& prim, const float* pal, float* outPos, float* outNrm) {
    const size_t n = prim.positions.size() / 3;
    const bool hasN = outNrm && prim.normals.size() == n * 3;
    if (prim.joints.size() != n * 4 || !pal) {
        std::memcpy(outPos, prim.positions.data(), n * 3 * sizeof(float));
        if (outNrm) { if (hasN) std::memcpy(outNrm, prim.normals.data(), n * 3 * sizeof(float)); else std::memset(outNrm, 0, n * 3 * sizeof(float)); }
        return;
    }
    for (size_t v = 0; v < n; ++v) {
        float M[12] = {};   // blended upper 3x4 (columns 0..3, rows 0..2)
        for (int k = 0; k < 4; ++k) {
            const float w = prim.weights[v * 4 + size_t(k)];
            if (w == 0) continue;
            const float* J = pal + size_t(prim.joints[v * 4 + size_t(k)]) * 16;
            for (int c = 0; c < 4; ++c) for (int r = 0; r < 3; ++r) M[c * 3 + r] += w * J[c * 4 + r];
        }
        const float* P = &prim.positions[v * 3];
        for (int r = 0; r < 3; ++r) outPos[v * 3 + size_t(r)] = M[r] * P[0] + M[3 + r] * P[1] + M[6 + r] * P[2] + M[9 + r];
        if (outNrm) {
            if (!hasN) { outNrm[v * 3] = outNrm[v * 3 + 1] = outNrm[v * 3 + 2] = 0; continue; }
            const float* N = &prim.normals[v * 3];
            float o[3];   // the blended 3x3 (rigid-ish joints; non-uniform scale in skins is rare)
            for (int r = 0; r < 3; ++r) o[r] = M[r] * N[0] + M[3 + r] * N[1] + M[6 + r] * N[2];
            const float l = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
            for (int r = 0; r < 3; ++r) outNrm[v * 3 + size_t(r)] = l > 0 ? o[r] / l : 0;
        }
    }
}

} // namespace foundry::scene
