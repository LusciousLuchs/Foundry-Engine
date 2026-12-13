// Job system (enkiTS) and ECS (EnTT + Foundry components) tests.
#include "core/Jobs.hpp"
#include "ecs/Ecs.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <numeric>
#include <thread>
using namespace foundry;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    // ---- jobs ----
    {
        jobs::JobSystem js(4);
        CHECK(js.threadCount() == 5 && js.currentThread() == 0);
        // parallel sum with per-thread partials
        std::vector<uint64_t> partial(js.threadCount(), 0);
        js.parallelFor(1000000, 1024, [&](uint32_t b, uint32_t e, uint32_t t) { for (uint32_t i = b; i < e; ++i) partial[t] += i; });
        CHECK(std::accumulate(partial.begin(), partial.end(), uint64_t(0)) == uint64_t(999999) * 1000000 / 2);
        // work is actually spread over threads
        std::atomic<uint32_t> threadsSeen{0};
        std::vector<std::atomic<int>> used(js.threadCount());
        js.parallelFor(64, 1, [&](uint32_t, uint32_t, uint32_t t) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (used[t]++ == 0) ++threadsSeen;
        });
        CHECK(threadsSeen >= 3);
        // profiler zones from worker threads: one frame's totals, then reset by the frame mark
        js.parallelFor(40, 1, [&](uint32_t b, uint32_t e, uint32_t) {
            for (uint32_t i = b; i < e; ++i) {
                FOUNDRY_ZONE("test.zone");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        FOUNDRY_FRAME_MARK();
        const prof::Site* site = nullptr;
        prof::forEach([&](const prof::Site& st) { if (!std::strcmp(st.name, "test.zone")) site = &st; });
        CHECK(site && site->lastCalls() == 40 && site->lastMs() >= 35.0);
        FOUNDRY_FRAME_MARK();
        CHECK(site && site->lastCalls() == 0 && site->lastMs() == 0.0);
        // fire-and-forget + nested jobs + waitAll
        std::atomic<int> count{0};
        for (int i = 0; i < 50; ++i)
            js.run([&] {
                ++count;
                jobs::Job inner = js.run([&] { ++count; });
                js.wait(inner);
            });
        js.waitAll();
        CHECK(count == 100);
        // handles
        jobs::Job slow = js.run([] { std::this_thread::sleep_for(std::chrono::milliseconds(30)); });
        CHECK(slow.valid() && !slow.done());
        js.wait(slow);
        CHECK(slow.done());
        // main-thread queue
        int mainRuns = 0;
        std::thread::id mainId = std::this_thread::get_id();
        bool onMain = true;
        js.parallelFor(10, 1, [&](uint32_t, uint32_t, uint32_t) { js.postToMain([&] { ++mainRuns; onMain = onMain && std::this_thread::get_id() == mainId; }); });
        CHECK(js.mainQueueSize() == 10 && js.runMainQueue(4) == 4 && js.runMainQueue() == 6);
        CHECK(mainRuns == 10 && onMain);
    }
    {   // zero workers: everything runs on the caller
        jobs::JobSystem js(0);
        int n = 0;
        js.parallelFor(100, 10, [&](uint32_t b, uint32_t e, uint32_t) { n += int(e - b); });
        CHECK(n == 100 && js.threadCount() == 1);
    }

    // ---- ECS ----
    {
        ecs::Registry reg;
        physics::JoltWorld world;
        ecs::bindPhysics(reg, world);
        physics::JoltBodyDesc g; g.shape = world.createBox({50, 0.5f, 50}); g.motion = physics::Motion::Static; g.layer = 0;
        auto ground = reg.create();
        reg.emplace<ecs::Transform>(ground, ecs::Transform{{0, -0.5, 0}});
        ecs::attachBody(reg, ground, world, g);
        physics::ShapeId cube = world.createBox({0.25f, 0.25f, 0.25f});
        std::vector<ecs::Entity> boxes;
        for (int i = 0; i < 200; ++i) {
            auto e = reg.create();
            reg.emplace<ecs::Transform>(e, ecs::Transform{{(i % 20) * 0.6 - 6, 0.25 + (i / 20) * 0.6, 0}});
            reg.emplace<ecs::Renderable>(e, ecs::Renderable{1 + i % 3});
            physics::JoltBodyDesc d; d.shape = cube;
            ecs::attachBody(reg, e, world, d);
            boxes.push_back(e);
        }
        CHECK(world.bodyCount() == 201);
        CHECK(ecs::entityOf(reg, world, reg.get<ecs::Body>(boxes[7]).id) == boxes[7]);
        size_t moved = 0;
        for (int i = 0; i < 180; ++i) { world.step(1 / 60.0f); moved += ecs::syncFromPhysics(reg, world); }
        CHECK(moved > 0);
        bool settled = true;
        for (auto e : boxes) {
            const auto& t = reg.get<ecs::Transform>(e);
            // resting on the ground or a box; each contact may overlap by about the penetration slop (4 mm)
            bool ok = std::fabs(t.position.y - (0.25 + std::round((t.position.y - 0.25) / 0.5) * 0.5)) < 0.1;
            if (!ok) std::printf("box %u at %.3f %.3f %.3f\n", unsigned(entt::to_integral(e)), t.position.x, t.position.y, t.position.z);
            settled = settled && ok;
        }
        CHECK(settled);
        // instance batches grouped by mesh, camera-relative
        std::vector<ecs::InstanceBatch> batches;
        ecs::gatherInstances(reg, {100, 0, 0}, batches);
        CHECK(batches.size() == 3 && batches[0].count() + batches[1].count() + batches[2].count() == 200);
        CHECK(batches[0].matrices[12] < -90.0f && batches[0].matrices[15] == 1.0f);
        CHECK(batches[0].materials.size() == size_t(batches[0].count()) * 4 && batches[0].materials[3] == 0);
        {
            uint8_t m[4];
            ecs::pbr(m, 0.5f, 1.0f, 4.0f, true);
            CHECK(m[0] == 128 && m[1] == 255 && m[2] == 128 && m[3] == 3);
        }
        reg.get<ecs::Renderable>(boxes[0]).visible = false;
        ecs::gatherInstances(reg, {}, batches);
        CHECK(batches.size() == 3 && batches[0].count() + batches[1].count() + batches[2].count() == 199);
        // static renderables are gathered separately
        for (int i = 0; i < 5; ++i) {
            ecs::Entity s = reg.create();
            reg.emplace<ecs::Transform>(s, ecs::Transform{{double(i), 0, 0}, {}, {1, 1, 1}});
            reg.emplace<ecs::StaticRenderable>(s, ecs::StaticRenderable{{9, {1, 2, 3, 255}, true}});
        }
        ecs::gatherInstances(reg, {}, batches);
        CHECK(batches.size() == 3 && batches[0].count() + batches[1].count() + batches[2].count() == 199);
        std::vector<ecs::InstanceBatch> statics;
        ecs::gatherStatic(reg, {}, statics);
        CHECK(statics.size() == 1 && statics[0].mesh == 9 && statics[0].count() == 5);
        if (statics.size() == 1 && statics[0].count() == 5) {
            float sx = 0; for (int i = 0; i < 5; ++i) sx += statics[0].matrices[size_t(i) * 16 + 12];
            CHECK(sx == 10.0f);   // x = 0..4 in some order
        }
        // sync visits only awake bodies: once everything sleeps nothing is copied
        for (int i = 0; i < 300; ++i) world.step(1 / 60.0f);
        std::vector<physics::BodyId> awake;
        world.activeBodies(awake);
        CHECK(ecs::syncFromPhysics(reg, world) == awake.size());
        // destroying entities removes their bodies
        for (int i = 0; i < 50; ++i) reg.destroy(boxes[size_t(i)]);
        CHECK(world.bodyCount() == 151);
        // parallel system over a view with the job system
        jobs::JobSystem js;
        auto view = reg.view<ecs::Transform, ecs::Renderable>();
        std::vector<ecs::Entity> ents(view.begin(), view.end());
        js.parallelFor(uint32_t(ents.size()), 16, [&](uint32_t b, uint32_t e, uint32_t) {
            for (uint32_t i = b; i < e; ++i) view.get<ecs::Renderable>(ents[i]).color[0] = 7;
        });
        bool all = true;
        for (auto [e, r] : reg.view<ecs::Renderable>().each()) all = all && r.color[0] == 7;
        CHECK(all);
        world.releaseShape(cube); world.releaseShape(g.shape);
    }
    // ---- large worlds: camera-relative matrices keep sub-millimetre precision 16 km out ----
    {
        RenderOrigin ro;
        const physics::DV3 cam{16000.1234, 52.5, -15999.8765};
        CHECK(ro.update(cam) && !ro.update(cam));
        float m[16];
        ro.model({16000.1239, 53.0, -15999.8760}, physics::Quat{}, {1, 1, 1}, m);
        CHECK(std::fabs(m[12] - 0.0005f) < 1e-6f && std::fabs(m[13] - 0.5f) < 1e-6f && std::fabs(m[14] - 0.0005f) < 1e-6f);
        const float naive = float(16000.1239) - float(16000.1234);   // what an absolute float position would give
        CHECK(std::fabs(naive - 0.0005f) > 1e-4f);
        physics::DV3 back = ro.toWorld(ro.toLocal({16010.25, 0, -16000.5}));
        CHECK(std::fabs(back.x - 16010.25) < 1e-6 && std::fabs(back.z + 16000.5) < 1e-6);
        // snapped origin moves only across grid cells
        RenderOrigin snapped; snapped.rebaseGrid = 1000;
        CHECK(snapped.update({16400, 0, 0}) && snapped.origin.x == 16000);
        CHECK(!snapped.update({16450, 0, 0}) && snapped.update({16600, 0, 0}) && snapped.origin.x == 17000);
        // rotation + scale columns
        ro.model(cam, physics::Quat::axisAngle({0, 1, 0}, 1.5707963f), {2, 1, 1}, m);
        CHECK(std::fabs(m[0]) < 1e-6f && std::fabs(m[2] + 2.0f) < 1e-5f && m[12] == 0.0f);
    }
    if (failures) { std::printf("%d jobs/ecs test(s) failed\n", failures); return 1; }
    std::printf("jobs/ecs tests passed\n");
    return 0;
}
