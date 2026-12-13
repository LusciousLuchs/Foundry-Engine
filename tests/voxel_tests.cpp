// Voxel storage, mesher, raycast and streaming world tests.
#include "voxel/Voxel.hpp"
#include "core/Jobs.hpp"
#include <cstdio>
#include <map>
#include <set>
using namespace foundry;
using namespace foundry::voxel;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static const Section* const kNone[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

int main() {
    // ---- section storage ----
    {
        Section s(16, 8, 16);
        CHECK(s.uniform() && s.get(3, 4, 5) == kAir && s.memoryBytes() < 16);
        s.set(1, 2, 3, 7);
        CHECK(!s.uniform() && s.bitsPerCell() == 1 && s.get(1, 2, 3) == 7 && s.get(0, 2, 3) == kAir);
        for (int i = 0; i < 20; ++i) s.set(i % 16, i % 8, (i * 3) % 16, Material(100 + i));
        CHECK(s.bitsPerCell() == 8 && s.get(5, 5, 15) == 105 && s.get(1, 2, 3) == 7);
        // serialization round trip
        std::vector<uint8_t> bytes;
        s.serialize(bytes);
        Section t;
        CHECK(t.deserialize(bytes.data(), bytes.size()));
        bool same = t.sx() == 16 && t.sy() == 8;
        for (int y = 0; y < 8; ++y) for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) same = same && s.get(x, y, z) == t.get(x, y, z);
        CHECK(same && bytes.size() < 200);
        CHECK(!t.deserialize(bytes.data(), bytes.size() - 1));
        // overwrite everything with one material: compact() returns to 0 bits
        for (int y = 0; y < 8; ++y) for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) s.set(x, y, z, 3);
        s.compact();
        CHECK(s.uniform() && s.get(9, 1, 2) == 3);
        // a big section, half stone, compresses to a few bytes
        Section big(64, 64, 64);
        for (int y = 0; y < 32; ++y) for (int z = 0; z < 64; ++z) for (int x = 0; x < 64; ++x) big.set(x, y, z, 1);
        bytes.clear();
        big.serialize(bytes);
        CHECK(big.bitsPerCell() == 1 && bytes.size() < 32);
    }
    // ---- mesher ----
    VoxelSpec spec; spec.sx = spec.sy = spec.sz = 8;   // cells 0.30 x 0.12 x 0.30
    MaterialTable mats(4);
    mats[2].opaque = false;   // water
    {
        Section s(8, 8, 8);
        s.set(2, 3, 4, 1);
        VoxelMesh m;
        meshSection(s, kNone, spec, mats, m);
        CHECK(m.triangles() == 12 && m.tops.size() == 1 && m.tops[0] == (2u | 4u << 8 | 3u << 16));
        // every triangle winds counter-clockwise around its normal; bounds = the cell in metres
        bool ccw = true;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t t = 0; t < m.triangles(); ++t) {
            const float* p = &m.positions[t * 9];
            float e1[3] = {p[3] - p[0], p[4] - p[1], p[5] - p[2]}, e2[3] = {p[6] - p[0], p[7] - p[1], p[8] - p[2]};
            float c[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float* n = &m.normals[t * 9];
            ccw = ccw && c[0] * n[0] + c[1] * n[1] + c[2] * n[2] > 0;
            for (int k = 0; k < 9; ++k) { lo[k % 3] = std::min(lo[k % 3], p[k]); hi[k % 3] = std::max(hi[k % 3], p[k]); }
        }
        CHECK(ccw);
        CHECK(std::fabs(lo[0] - 0.6f) < 1e-5f && std::fabs(hi[1] - 0.48f) < 1e-5f && std::fabs(hi[2] - 1.5f) < 1e-5f);
        // a solid 8x1x8 slab: greedy -> 6 quads; without greedy -> 64 top + 64 bottom + 32 side faces
        Section slab(8, 8, 8);
        for (int z = 0; z < 8; ++z) for (int x = 0; x < 8; ++x) slab.set(x, 0, z, 1);
        meshSection(slab, kNone, spec, mats, m, true);
        CHECK(m.triangles() == 12 && m.tops.size() == 64);
        meshSection(slab, kNone, spec, mats, m, false);
        CHECK(m.triangles() == (64 + 64 + 32) * 2);
        // two materials side by side don't merge; faces between solids are culled
        slab.set(0, 0, 0, 3);
        meshSection(slab, kNone, spec, mats, m, true);
        CHECK(m.triangles() > 12 && m.triangles() < 40);
        // neighbour sections cull the shared border
        Section full(8, 8, 8, 1);
        Section above(8, 8, 8, 1);
        const Section* nb[6] = {&full, &full, &full, &above, &full, &full};
        meshSection(full, nb, spec, mats, m);
        CHECK(m.empty());
        nb[3] = nullptr;
        meshSection(full, nb, spec, mats, m);
        CHECK(m.triangles() == 2 && m.tops.size() == 64);
        // water against stone: stone face drawn, water face against stone hidden; water surface drawn
        Section w(8, 8, 8);
        w.set(1, 1, 1, 1); w.set(2, 1, 1, 2);
        meshSection(w, kNone, spec, mats, m, false);
        CHECK(m.triangles() == (6 + 5) * 2);
    }
    // ---- raycast on the non-cubic lattice ----
    {
        std::set<std::tuple<int64_t, int32_t, int64_t>> solid{{3, 0, 0}, {0, -1, 0}};
        auto isSolid = [&](CellCoord c) { return solid.count({c.x, c.y, c.z}) > 0; };
        VoxelHit h;
        CHECK(raycast(spec, {0.15, 0.06, 0.15}, {1, 0, 0}, 10, isSolid, h));
        CHECK(h.cell == (CellCoord{3, 0, 0}) && h.before == (CellCoord{2, 0, 0}) && h.normal.x == -1 && std::fabs(h.distance - 0.75) < 1e-6);
        CHECK(raycast(spec, {0.15, 0.5, 0.15}, {0, -1, 0}, 10, isSolid, h) && h.cell == (CellCoord{0, -1, 0}) && h.normal.y == 1 &&
              std::fabs(h.distance - 0.5) < 1e-6);
        CHECK(!raycast(spec, {0.15, 0.06, 0.15}, {-1, 0, 0}, 10, isSolid, h));
        CHECK(!raycast(spec, {0.15, 0.06, 0.15}, {1, 0, 0}, 0.7, isSolid, h));
    }
    // ---- noise is deterministic and in range ----
    {
        float lo = 1, hi = -1;
        bool det = true;
        for (int i = 0; i < 2000; ++i) {
            float v = noise::fbm2(42, i * 0.37, i * 0.11);
            det = det && v == noise::fbm2(42, i * 0.37, i * 0.11);
            lo = std::min(lo, v); hi = std::max(hi, v);
        }
        CHECK(det && lo > -1.2f && hi < 1.2f && hi - lo > 0.5f);
        CHECK(noise::hash(1, 2, 3, 4) != noise::hash(1, 2, 3, 5) && noise::hash01(9, 1) < 1.0f);
    }
    // ---- streaming world ----
    {
        jobs::JobSystem js(4);
        VoxelWorldConfig cfg;
        cfg.spec.sx = cfg.spec.sz = 16; cfg.spec.sy = 16;
        cfg.minSectionY = -1; cfg.maxSectionY = 1;
        cfg.viewRadius = 3; cfg.unloadMargin = 1;
        const uint64_t seed = 1234;
        auto height = [seed](int64_t x, int64_t z) { return int(std::floor(6 + 10 * noise::fbm2(seed, x * 0.03, z * 0.03, 4))); };
        Generator gen = [&](SectionCoord sc, Section& s) {
            for (int z = 0; z < 16; ++z)
                for (int x = 0; x < 16; ++x) {
                    int h = height(sc.x * 16 + x, sc.z * 16 + z);
                    for (int y = 0; y < 16; ++y) {
                        int64_t wy = int64_t(sc.y) * 16 + y;
                        if (wy < h) s.set(x, y, z, wy < h - 3 ? 1 : 3);
                    }
                }
        };
        MaterialTable wm(4);
        auto runUntilIdle = [&](VoxelWorld& w, DV3 at) {
            for (int i = 0; i < 2000 && !(w.update(at), w.idle()); ++i) js.waitAll();
            return w.idle();
        };
        std::map<std::tuple<int64_t, int32_t, int64_t>, size_t> tris;   // live meshes
        auto apply = [&](VoxelWorld& w) {
            for (auto& u : w.takeMeshUpdates()) {
                auto key = std::make_tuple(u.coord.x, u.coord.y, u.coord.z);
                if (u.mesh) tris[key] = u.mesh->triangles(); else tris.erase(key);
            }
        };
        VoxelWorld world(cfg, js, gen, wm);
        DV3 viewer{2.0, 1.0, 2.0};
        CHECK(runUntilIdle(world, viewer));
        apply(world);
        CHECK(world.loadedColumns() == 9 * 9 && world.meshedSections() == 7 * 7 * 3 && tris.size() == 7 * 7 * 3);
        size_t total = 0;
        for (auto& kv : tris) total += kv.second;
        CHECK(total > 1000);
        // generated content matches the generator
        CellCoord probe{20, 0, -13};
        int h = height(probe.x, probe.z);
        CHECK(world.getCell({probe.x, h - 1, probe.z}) != kAir && world.getCell({probe.x, h, probe.z}) == kAir);
        // dig straight down from above with a raycast, at a section border: neighbour section remeshes too
        VoxelHit hit;
        DV3 above = cellOrigin(cfg.spec, {16, 30, 5}) + V3{0.15f, 0, 0.15f};
        CHECK(world.raycast(above, {0, -1, 0}, 100, hit) && hit.cell.x == 16 && hit.cell.y == height(16, 5) - 1);
        CHECK(world.setCell(hit.cell, kAir) && world.getCell(hit.cell) == kAir);
        CHECK(runUntilIdle(world, viewer));
        auto ups = world.takeMeshUpdates();
        std::set<int64_t> remeshedX;
        for (auto& u : ups) if (u.mesh) remeshedX.insert(u.coord.x);
        CHECK(remeshedX.count(0) && remeshedX.count(1));   // cell x=16 is on the border of columns 0 and 1
        // modified sections are reported for saving
        int modified = 0;
        world.forEachModified([&](SectionCoord, const Section&) { ++modified; });
        CHECK(modified == 1);
        // walk away: far columns unload (meshes dropped), the edit survives in the overrides
        DV3 far = cellOrigin(cfg.spec, {16 * 20, 0, 0});
        CHECK(runUntilIdle(world, far));
        apply(world);
        CHECK(world.loadedColumns() == 9 * 9 && tris.size() == 7 * 7 * 3);
        CHECK(!world.loaded(hit.cell) && world.getCell(hit.cell) == kAir);
        modified = 0;
        world.forEachModified([&](SectionCoord, const Section&) { ++modified; });
        CHECK(modified == 1);
        CHECK(runUntilIdle(world, viewer));
        CHECK(world.loaded(hit.cell) && world.getCell(hit.cell) == kAir);   // dug cell restored from the override
        CHECK(world.getCell({hit.cell.x, hit.cell.y - 1, hit.cell.z}) != kAir);

        // same seed -> same world regardless of thread timing: a second world, different worker count, compares equal
        jobs::JobSystem js1(1);
        VoxelWorld again(cfg, js1, gen, wm);
        for (int i = 0; i < 2000 && !(again.update(viewer), again.idle()); ++i) js1.waitAll();
        bool same = true;
        for (int64_t z = -40; z < 40; z += 3)
            for (int64_t x = -40; x < 40; x += 3)
                for (int32_t y = -16; y < 32; y += 2)
                    if (!(x == hit.cell.x && y == hit.cell.y && z == hit.cell.z)) same = same && again.getCell({x, y, z}) == world.getCell({x, y, z});
        CHECK(same);
    }
    if (failures) { std::printf("%d voxel test(s) failed\n", failures); return 1; }
    std::printf("voxel tests passed\n");
    return 0;
}
