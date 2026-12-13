#pragma once
// Foundry voxels: a lattice of (possibly non-cubic) cells stored in palette-compressed sections, a greedy mesher, and a
// streaming world that generates and meshes sections on the job system around a viewer.
//
// Coordinates: cells are integers (x, z 64-bit; y 32-bit). A chunk is a column of sections; a section holds
// spec.sx × spec.sy × spec.sz cells. World position of cell c = c * spec.cell (metres), double precision.
// Material 0 is air. Everything except VoxelWorld is plain data and thread-safe to read.
#include "physics/Physics.hpp"   // V3, DV3
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace foundry::jobs { class JobSystem; }

namespace foundry::voxel {

using physics::DV3;
using physics::V3;
using Material = uint16_t;
constexpr Material kAir = 0;

struct VoxelSpec {
    V3 cell{0.30f, 0.12f, 0.30f};   // metres per cell (default: a Polybrick stud x plate x stud)
    int sx = 64, sy = 64, sz = 64;   // cells per section
};

struct CellCoord {
    int64_t x = 0; int32_t y = 0; int64_t z = 0;
    bool operator==(const CellCoord& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct SectionCoord {
    int64_t x = 0; int32_t y = 0; int64_t z = 0;   // x, z = chunk column; y = section index in the column
    bool operator==(const SectionCoord& o) const { return x == o.x && y == o.y && z == o.z; }
};

inline int64_t floorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
inline SectionCoord sectionOf(const VoxelSpec& s, CellCoord c) { return {floorDiv(c.x, s.sx), int32_t(floorDiv(c.y, s.sy)), floorDiv(c.z, s.sz)}; }
inline DV3 sectionOrigin(const VoxelSpec& s, SectionCoord c) {
    return {double(c.x) * s.sx * s.cell.x, double(c.y) * s.sy * s.cell.y, double(c.z) * s.sz * s.cell.z};
}
inline DV3 cellOrigin(const VoxelSpec& s, CellCoord c) { return {double(c.x) * s.cell.x, double(c.y) * s.cell.y, double(c.z) * s.cell.z}; }
inline CellCoord cellAt(const VoxelSpec& s, DV3 p) {
    return {int64_t(std::floor(p.x / s.cell.x)), int32_t(std::floor(p.y / s.cell.y)), int64_t(std::floor(p.z / s.cell.z))};
}

// ---- storage: per-section palette, bit-packed indices (0 bits when the whole section is one material) ----
class Section {
public:
    Section() = default;
    Section(int sx, int sy, int sz, Material fill = kAir);
    int sx() const { return sx_; }
    int sy() const { return sy_; }
    int sz() const { return sz_; }
    Material get(int x, int y, int z) const {
        if (bits_ == 0) return palette_[0];
        size_t i = index(x, y, z), bit = i * bits_;
        return palette_[size_t(data_[bit >> 6] >> (bit & 63)) & ((1u << bits_) - 1)];
    }
    void set(int x, int y, int z, Material m);
    void fill(Material m);
    bool uniform() const { return bits_ == 0; }
    const std::vector<Material>& palette() const { return palette_; }
    int bitsPerCell() const { return bits_; }
    void compact();                                  // drop unused palette entries, shrink the bit width
    size_t memoryBytes() const { return palette_.size() * sizeof(Material) + data_.size() * 8; }
    // Compact binary form (palette + run-length coded indices). deserialize() returns false on malformed data.
    void serialize(std::vector<uint8_t>& out) const;
    bool deserialize(const uint8_t* data, size_t size);
private:
    size_t index(int x, int y, int z) const { return (size_t(y) * size_t(sz_) + size_t(z)) * size_t(sx_) + size_t(x); }
    uint32_t rawIndex(size_t i) const { size_t bit = i * bits_; return uint32_t(data_[bit >> 6] >> (bit & 63)) & ((1u << bits_) - 1); }
    void repack(int newBits);
    int sx_ = 0, sy_ = 0, sz_ = 0, bits_ = 0;
    std::vector<Material> palette_{kAir};
    std::vector<uint64_t> data_;
};

// ---- meshing ----
struct MaterialInfo {
    uint8_t color[4]{200, 200, 200, 255};
    bool opaque = true;     // non-opaque (water, glass): faces against air or other materials are drawn
    bool visible = true;    // invisible materials (e.g. barrier) produce no faces but still occlude nothing
};
using MaterialTable = std::vector<MaterialInfo>;   // indexed by Material

struct VoxelMesh {
    std::vector<float> positions;    // 3 per vertex, triangle list, metres relative to the section origin
    std::vector<float> normals;      // 3 per vertex
    std::vector<uint8_t> colors;     // 4 per vertex
    std::vector<uint32_t> tops;      // cells with an exposed +Y face: x | z << 8 | y << 16 (section-local)
    size_t triangles() const { return positions.size() / 9; }
    bool empty() const { return positions.empty(); }
};

// Faces between a solid cell and air (or a non-opaque different material) are emitted; `neighbours` are the six
// adjacent sections (-x, +x, -y, +y, -z, +z), nullptr = treated as air. Greedy merging joins coplanar same-material
// faces into rectangles. Vertex colour = material colour; triangles are counter-clockwise seen from outside.
void meshSection(const Section& s, const Section* const neighbours[6], const VoxelSpec& spec, const MaterialTable& materials,
                 VoxelMesh& out, bool greedy = true);

// ---- raycast (DDA over the non-cubic lattice) ----
struct VoxelHit {
    CellCoord cell;          // the solid cell hit
    CellCoord before;        // the empty cell the ray was in just before (where a placed block goes)
    V3 normal;               // face normal
    double distance = 0;
};
// `solid(cell)` decides what stops the ray (e.g. world.getCell(c) != kAir).
bool raycast(const VoxelSpec& spec, DV3 origin, V3 dir, double maxDistance, const std::function<bool(CellCoord)>& solid, VoxelHit& hit);

// ---- streaming world ----
// generator(coord, section): fill a freshly created section (all air). Called on worker threads, possibly concurrently,
// in any order: it must be a pure function of the coordinate (and your seed).
using Generator = std::function<void(SectionCoord, Section&)>;

struct VoxelWorldConfig {
    VoxelSpec spec;
    int32_t minSectionY = 0, maxSectionY = 1;   // vertical section range of every column (inclusive)
    int viewRadius = 4;                         // columns meshed around the viewer (Chebyshev distance)
    int unloadMargin = 2;                       // columns kept beyond viewRadius + 1 before unloading
    int maxJobsInFlight = 16;
    bool greedy = true;
};

class VoxelWorld {
public:
    struct MeshUpdate {
        SectionCoord coord;
        DV3 origin;                             // world position of the section's (0,0,0) corner
        std::shared_ptr<const VoxelMesh> mesh;  // nullptr = section unloaded, drop its render/collision data
    };

    VoxelWorld(const VoxelWorldConfig& cfg, jobs::JobSystem& js, Generator gen, MaterialTable materials);
    ~VoxelWorld();   // waits for its jobs
    VoxelWorld(const VoxelWorld&) = delete;
    VoxelWorld& operator=(const VoxelWorld&) = delete;

    // Main thread, once per frame: integrates finished jobs, schedules new ones nearest-first, unloads far columns.
    void update(DV3 viewer);
    std::vector<MeshUpdate> takeMeshUpdates();  // since the last call (newest mesh per section)

    // Cell access (main thread). Unloaded cells read as air; setCell on an unloaded column returns false.
    Material getCell(CellCoord c) const;
    bool setCell(CellCoord c, Material m);
    bool loaded(CellCoord c) const;
    bool raycast(DV3 origin, V3 dir, double maxDistance, VoxelHit& hit) const;

    // Persistence: sections changed by setCell since load/generation. Restored sections replace generated ones when
    // their column loads (call before the column streams in, e.g. right after construction).
    void forEachModified(const std::function<void(SectionCoord, const Section&)>& fn) const;
    void restoreSection(SectionCoord c, const Section& s);

    const VoxelSpec& spec() const;
    size_t loadedColumns() const;
    size_t meshedSections() const;
    size_t jobsInFlight() const;
    bool idle() const;   // nothing scheduled or running, every wanted column loaded and meshed

private:
    struct Impl;
    std::unique_ptr<Impl> m_;
};

// ---- deterministic noise for generators ----
namespace noise {
uint64_t hash(uint64_t seed, int64_t x, int64_t y = 0, int64_t z = 0);
float hash01(uint64_t seed, int64_t x, int64_t y = 0, int64_t z = 0);       // [0, 1)
float perlin2(uint64_t seed, double x, double z);                           // about [-1, 1]
float fbm2(uint64_t seed, double x, double z, int octaves = 5, float lacunarity = 2.0f, float gain = 0.5f);
} // namespace noise

} // namespace foundry::voxel
