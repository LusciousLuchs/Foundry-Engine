#pragma once
// State replication of simulated scene bodies: the server sends transforms of moving bodies every network tick
// (unreliable, so loss only costs one sample), plus a rolling trickle of resting bodies so a lost "final position"
// is repaired; the client buffers samples and interpolates a little in the past, so motion is smooth.
#include "net/Net.hpp"
#include "scene/ScenePhysics.hpp"
#include <cmath>
#include <deque>
#include <map>

namespace foundry::net {

constexpr uint8_t kMsgSnapshot = 0x10;

class SnapshotSender {
public:
    int restingPerTick = 8;
    // Chunks (each fits one message) describing the scene at `tick`. Only dynamic and kinematic entities are sent.
    std::vector<Bytes> build(const scene::Scene& scene, const scene::ScenePhysics& sim, uint32_t tick) {
        std::vector<int> awake, resting;
        for (size_t i = 0; i < scene.entities.size(); ++i) {
            const physics::Body* b = sim.world.get(sim.bodyOf(int(i)));
            if (!b || b->type == physics::BodyType::Static || scene.entities[i].kind == scene::Kind::Trigger) continue;
            (b->sleeping ? resting : awake).push_back(int(i));
        }
        for (int k = 0; k < restingPerTick && !resting.empty(); ++k) awake.push_back(resting[(cursor_++) % resting.size()]);
        std::vector<Bytes> out;
        for (size_t at = 0; at < awake.size(); at += 38) {
            size_t n = std::min<size_t>(38, awake.size() - at);
            Writer w; w.u8(kMsgSnapshot); w.u32(tick); w.u16(uint16_t(n));
            for (size_t k = 0; k < n; ++k) {
                const scene::Entity& e = scene.entities[size_t(awake[at + k])];
                w.u16(uint16_t(awake[at + k])); w.f32(e.pos.x); w.f32(e.pos.y); w.f32(e.pos.z); w.f32(e.rot.x); w.f32(e.rot.y); w.f32(e.rot.z);
            }
            out.push_back(std::move(w.data));
        }
        return out;
    }
private:
    size_t cursor_ = 0;
};

class SnapshotReceiver {
public:
    double tickRate = 20.0;
    double delayTicks = 2.0;     // render this far behind the newest data
    uint32_t newestTick() const { return newest_; }
    bool handle(const Bytes& msg) {
        Reader r(msg);
        if (r.u8() != kMsgSnapshot) return false;
        uint32_t tick = r.u32(); uint16_t n = r.u16();
        for (uint16_t i = 0; i < n && r.ok(); ++i) {
            Sample s; s.tick = tick; uint16_t idx = r.u16();
            s.p[0] = r.f32(); s.p[1] = r.f32(); s.p[2] = r.f32(); s.r[0] = r.f32(); s.r[1] = r.f32(); s.r[2] = r.f32();
            if (!r.ok()) break;
            auto& q = samples_[idx];
            if (!q.empty() && q.back().tick >= tick) { if (q.back().tick == tick) q.back() = s; continue; }   // old or duplicate
            q.push_back(s); if (q.size() > 16) q.pop_front();
        }
        if (r.ok() && tick > newest_) newest_ = tick;
        return true;
    }
    // Moves replicated entities to where they were `delayTicks` ago (interpolated).
    void apply(scene::Scene& scene) const {
        double t = double(newest_) - delayTicks;
        for (auto& kv : samples_) {
            if (kv.first >= scene.entities.size()) continue;
            const auto& q = kv.second; if (q.empty()) continue;
            const Sample *a = &q.front(), *b = &q.back();
            for (size_t i = 0; i + 1 < q.size(); ++i) if (double(q[i + 1].tick) >= t) { a = &q[i]; b = &q[i + 1]; break; }
            double f = b->tick == a->tick ? 1.0 : std::fmin(1.0, std::fmax(0.0, (t - double(a->tick)) / double(b->tick - a->tick)));
            if (t >= double(q.back().tick)) { a = b = &q.back(); f = 1; }
            scene::Entity& e = scene.entities[kv.first];
            e.pos = {float(a->p[0] + (b->p[0] - a->p[0]) * f), float(a->p[1] + (b->p[1] - a->p[1]) * f), float(a->p[2] + (b->p[2] - a->p[2]) * f)};
            auto ang = [&](int k) { float d = b->r[k] - a->r[k]; while (d > 180) d -= 360; while (d < -180) d += 360; return float(a->r[k] + d * f); };
            e.rot = {ang(0), ang(1), ang(2)};
        }
    }
private:
    struct Sample { uint32_t tick = 0; float p[3] = {}, r[3] = {}; };
    std::map<size_t, std::deque<Sample>> samples_;
    uint32_t newest_ = 0;
};

} // namespace foundry::net
