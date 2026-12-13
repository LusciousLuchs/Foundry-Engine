// Polybrick milestone M0, CPU side: 100,000 static bricks and 200 moving bodies. Times the per-frame work a game does
// before rendering: Jolt step, ECS sync from physics, and gathering instance matrices (camera-relative) for drawing.
// Headless (no window), so it runs anywhere; the rendered version is brick_demo / brick_physics.
// Usage: m0_bench [--bricks N] [--bodies N] [--frames N] [--per-brick-bodies]
//   default: static bricks share one static compound body per 64x64-stud chunk (how a voxel world stores them);
//   --per-brick-bodies: one static Jolt body per brick instead.
#include "ecs/Ecs.hpp"
#include "physics/JoltWorld.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
using namespace foundry;
using Clock = std::chrono::steady_clock;

namespace {
double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
struct Stat {
    std::vector<double> v;
    void add(double x) { v.push_back(x); }
    double avg() const { double s = 0; for (double x : v) s += x; return v.empty() ? 0 : s / double(v.size()); }
    double pct(double p) const { auto c = v; std::sort(c.begin(), c.end()); return c.empty() ? 0 : c[std::min(c.size() - 1, size_t(p * double(c.size())))]; }
};
constexpr float kStud = 0.30f, kBrickH = 0.36f;
}

int main(int argc, char** argv) {
    int bricks = 100000, bodies = 200, frames = 600;
    bool perBrick = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--bricks") && i + 1 < argc) bricks = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--bodies") && i + 1 < argc) bodies = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--per-brick-bodies")) perBrick = true;
    }
    const physics::DV3 origin{250000.0, 0.0, -180000.0};   // far from 0: everything in doubles
    auto t0 = Clock::now();
    physics::JoltWorld::Config cfg;
    if (perBrick) { cfg.maxBodies = uint32_t(bricks + bodies + 1024); cfg.maxBodyPairs = cfg.maxBodies; }
    physics::JoltWorld world(cfg);
    ecs::Registry reg;
    ecs::bindPhysics(reg, world);

    // A city of 2x4 bricks: square footprints of side 1..6 bricks, 1..12 courses tall, on a grid of lots.
    const physics::ShapeId brickBox = world.createBox({kStud * 2 - 0.003f, kBrickH * 0.5f, kStud - 0.003f}, 600.0f);
    std::map<std::pair<int, int>, std::vector<physics::CompoundChild>> chunks;   // 64x64-stud chunks
    uint32_t rng = 12345u;
    auto rnd = [&] { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; };
    int placed = 0, lot = 0;
    const int lotsPerRow = 60;
    while (placed < bricks) {
        const int lx = lot % lotsPerRow, lz = lot / lotsPerRow; ++lot;
        const int w = 1 + int(rnd() % 6), h = 1 + int(rnd() % 12);
        const uint8_t col[4] = {uint8_t(80 + rnd() % 170), uint8_t(80 + rnd() % 170), uint8_t(80 + rnd() % 170), 255};
        for (int y = 0; y < h && placed < bricks; ++y)
            for (int i = 0; i < w && placed < bricks; ++i)
                for (int k = 0; k < w * 2 && placed < bricks; ++k) {
                    const physics::V3 local{float(lx * 16 + i * 4) * kStud, (float(y) + 0.5f) * kBrickH, float(lz * 16 + k * 2) * kStud};
                    const ecs::Entity e = reg.create();
                    reg.emplace<ecs::Transform>(e, ecs::Transform{origin + local, {}, {1, 1, 1}});
                    reg.emplace<ecs::StaticRenderable>(e, ecs::StaticRenderable{{1, {col[0], col[1], col[2], 255}, true}});
                    if (perBrick) {
                        physics::JoltBodyDesc d; d.shape = brickBox; d.motion = physics::Motion::Static; d.layer = 0;
                        ecs::attachBody(reg, e, world, d, false);
                    } else {
                        const int cx = int(std::floor(local.x / (64 * kStud))), cz = int(std::floor(local.z / (64 * kStud)));
                        chunks[{cx, cz}].push_back({brickBox, local - physics::V3{cx * 64 * kStud, 0, cz * 64 * kStud}, {}});
                    }
                    ++placed;
                }
    }
    for (auto& [key, kids] : chunks) {
        physics::JoltBodyDesc d; d.shape = world.createCompound(kids); d.motion = physics::Motion::Static; d.layer = 0;
        d.position = origin + physics::V3{key.first * 64 * kStud, 0, key.second * 64 * kStud};
        world.addBody(d, false);
        world.releaseShape(d.shape);
    }
    physics::JoltBodyDesc gd; gd.shape = world.createBox({2000, 0.5f, 2000}); gd.motion = physics::Motion::Static; gd.layer = 0;
    gd.position = origin + physics::V3{0, -0.5f, 0};
    world.addBody(gd); world.releaseShape(gd.shape);
    world.optimizeBroadPhase();
    auto t1 = Clock::now();

    // 200 moving bodies raining onto the city (respawned when they fall off or come to rest low)
    const physics::ShapeId ball = world.createSphere(0.35f, 800.0f);
    std::vector<ecs::Entity> movers;
    const float span = float(lotsPerRow * 16) * kStud;
    auto spawn = [&] {
        const physics::V3 p{float(rnd() % 1000) / 1000.0f * std::min(span, 200.0f), 12.0f + float(rnd() % 100) * 0.1f, float(rnd() % 1000) / 1000.0f * 60.0f};
        return p;
    };
    for (int i = 0; i < bodies; ++i) {
        const ecs::Entity e = reg.create();
        reg.emplace<ecs::Transform>(e, ecs::Transform{origin + spawn(), {}, {1, 1, 1}});
        reg.emplace<ecs::Renderable>(e, ecs::Renderable{2, {240, 240, 240, 255}, true});
        physics::JoltBodyDesc d; d.shape = ball; d.restitution = 0.3f; d.layer = 1;
        d.linearVelocity = {float(int(rnd() % 7) - 3), 0, float(int(rnd() % 7) - 3)};
        ecs::attachBody(reg, e, world, d);
        movers.push_back(e);
    }
    auto t2 = Clock::now();
    std::printf("setup: %d bricks (%s) in %.0f ms, %d bodies in %.1f ms, %zu Jolt bodies\n", placed,
                perBrick ? "one static body each" : (std::to_string(chunks.size()) + " chunk compounds").c_str(), ms(t0, t1), bodies, ms(t1, t2),
                world.bodyCount());

    // Static bricks never move: gather their instance matrices once (again only after edits or an origin rebase);
    // every frame gathers just the movers.
    std::vector<ecs::InstanceBatch> staticBatches, dynBatches;
    {
        auto a = Clock::now();
        ecs::gatherStatic(reg, origin, staticBatches);
        std::printf("static gather (once): %u instances in %.2f ms\n", staticBatches.empty() ? 0u : staticBatches[0].count(), ms(a, Clock::now()));
    }
    Stat step, sync, gather, total;
    size_t awakeSum = 0;
    for (int f = 0; f < frames; ++f) {
        auto a = Clock::now();
        world.step(1.0f / 60.0f);
        auto b = Clock::now();
        awakeSum += ecs::syncFromPhysics(reg, world);
        for (ecs::Entity e : movers) {
            const ecs::Transform& t = reg.get<ecs::Transform>(e);
            if (t.position.y - origin.y < -5 || (f % 240 == 239 && rnd() % 4 == 0)) {
                ecs::Transform nt = t; nt.position = origin + spawn();
                reg.replace<ecs::Transform>(e, nt);
                ecs::syncToPhysics(reg, world, e);
                world.setLinearVelocity(reg.get<ecs::Body>(e).id, {0, -2, 0});
            }
        }
        auto c = Clock::now();
        ecs::gatherInstances(reg, origin, dynBatches);
        auto d = Clock::now();
        step.add(ms(a, b)); sync.add(ms(b, c)); gather.add(ms(c, d)); total.add(ms(a, d));
    }
    std::printf("per frame over %d frames (ms)      avg    p95\n", frames);
    std::printf("  physics step                  %6.2f %6.2f\n", step.avg(), step.pct(0.95));
    std::printf("  sync from physics             %6.2f %6.2f   (%.0f awake bodies on average)\n", sync.avg(), sync.pct(0.95), double(awakeSum) / frames);
    std::printf("  gather moving instances       %6.2f %6.2f   (%u per frame)\n", gather.avg(), gather.pct(0.95), dynBatches.empty() ? 0u : dynBatches[0].count());
    std::printf("  total                         %6.2f %6.2f   budget at 60 fps: 16.7\n", total.avg(), total.pct(0.95));
    return 0;
}
