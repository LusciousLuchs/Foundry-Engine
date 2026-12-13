#include "voxel/Voxel.hpp"
#include "core/Jobs.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>

namespace foundry::voxel {

// =====================================================================================================================
// Section
// =====================================================================================================================
namespace {
int bitsFor(size_t n) { return n <= 1 ? 0 : n <= 2 ? 1 : n <= 4 ? 2 : n <= 16 ? 4 : n <= 256 ? 8 : 16; }
void putVar(std::vector<uint8_t>& o, uint64_t v) { while (v >= 0x80) { o.push_back(uint8_t(v | 0x80)); v >>= 7; } o.push_back(uint8_t(v)); }
bool getVar(const uint8_t*& p, const uint8_t* end, uint64_t& v) {
    v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (p >= end) return false;
        uint8_t b = *p++;
        v |= uint64_t(b & 0x7f) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}
}

Section::Section(int sx, int sy, int sz, Material fill) : sx_(sx), sy_(sy), sz_(sz), palette_{fill} {}

void Section::repack(int newBits) {
    const size_t cells = size_t(sx_) * sy_ * sz_;
    std::vector<uint64_t> d(newBits ? (cells * size_t(newBits) + 63) / 64 : 0, 0);
    if (newBits)
        for (size_t i = 0; i < cells; ++i) {
            uint64_t v = bits_ ? rawIndex(i) : 0;
            size_t bit = i * size_t(newBits);
            d[bit >> 6] |= v << (bit & 63);
        }
    data_.swap(d);
    bits_ = newBits;
}

void Section::set(int x, int y, int z, Material m) {
    size_t p = std::find(palette_.begin(), palette_.end(), m) - palette_.begin();
    if (p == palette_.size()) {
        if (bitsFor(palette_.size() + 1) > bits_ && palette_.size() > 2) {   // try reclaiming unused entries first
            compact();
            p = std::find(palette_.begin(), palette_.end(), m) - palette_.begin();
        }
        if (p == palette_.size()) {
            palette_.push_back(m);
            if (bitsFor(palette_.size()) > bits_) repack(bitsFor(palette_.size()));
        }
    }
    if (bits_ == 0) return;   // single-material section and m is that material
    size_t i = index(x, y, z), bit = i * bits_;
    uint64_t mask = ((uint64_t(1) << bits_) - 1) << (bit & 63);
    data_[bit >> 6] = (data_[bit >> 6] & ~mask) | (uint64_t(p) << (bit & 63));
}

void Section::fill(Material m) {
    palette_.assign(1, m);
    data_.clear();
    bits_ = 0;
}

void Section::compact() {
    if (bits_ == 0) return;
    const size_t cells = size_t(sx_) * sy_ * sz_;
    std::vector<uint32_t> remap(palette_.size(), UINT32_MAX);
    std::vector<Material> pal;
    for (size_t i = 0; i < cells; ++i) {
        uint32_t r = rawIndex(i);
        if (remap[r] == UINT32_MAX) { remap[r] = uint32_t(pal.size()); pal.push_back(palette_[r]); }
    }
    if (pal.size() == palette_.size() && bitsFor(pal.size()) == bits_) {
        bool identity = true;
        for (size_t i = 0; i < remap.size(); ++i) identity = identity && remap[i] == i;
        if (identity) return;
    }
    const int nb = bitsFor(pal.size());
    std::vector<uint64_t> d(nb ? (cells * size_t(nb) + 63) / 64 : 0, 0);
    if (nb)
        for (size_t i = 0; i < cells; ++i) {
            size_t bit = i * size_t(nb);
            d[bit >> 6] |= uint64_t(remap[rawIndex(i)]) << (bit & 63);
        }
    palette_.swap(pal);
    data_.swap(d);
    bits_ = nb;
}

void Section::serialize(std::vector<uint8_t>& out) const {
    out.insert(out.end(), {'F', 'V', 'S', '1'});
    putVar(out, uint64_t(sx_)); putVar(out, uint64_t(sy_)); putVar(out, uint64_t(sz_));
    putVar(out, palette_.size());
    for (Material m : palette_) putVar(out, m);
    if (bits_ == 0) return;
    const size_t cells = size_t(sx_) * sy_ * sz_;
    for (size_t i = 0; i < cells;) {
        uint32_t v = rawIndex(i);
        size_t run = 1;
        while (i + run < cells && rawIndex(i + run) == v) ++run;
        putVar(out, run);
        putVar(out, v);
        i += run;
    }
}

bool Section::deserialize(const uint8_t* data, size_t size) {
    const uint8_t* p = data;
    const uint8_t* end = data + size;
    if (size < 4 || std::memcmp(p, "FVS1", 4) != 0) return false;
    p += 4;
    uint64_t sx, sy, sz, n;
    if (!getVar(p, end, sx) || !getVar(p, end, sy) || !getVar(p, end, sz) || !getVar(p, end, n)) return false;
    if (sx == 0 || sy == 0 || sz == 0 || sx > 4096 || sy > 4096 || sz > 4096 || n == 0 || n > 65536) return false;
    std::vector<Material> pal(n);
    for (auto& m : pal) { uint64_t v; if (!getVar(p, end, v) || v > 0xffff) return false; m = Material(v); }
    Section s{int(sx), int(sy), int(sz)};
    s.palette_ = pal;
    s.bits_ = 0;
    if (n > 1) {
        s.bits_ = bitsFor(n);
        const size_t cells = size_t(sx) * sy * sz;
        s.data_.assign((cells * size_t(s.bits_) + 63) / 64, 0);
        size_t i = 0;
        while (i < cells) {
            uint64_t run, v;
            if (!getVar(p, end, run) || !getVar(p, end, v) || run == 0 || run > cells - i || v >= n) return false;
            for (uint64_t k = 0; k < run; ++k, ++i) {
                size_t bit = i * size_t(s.bits_);
                s.data_[bit >> 6] |= v << (bit & 63);
            }
        }
    }
    if (p != end) return false;
    *this = std::move(s);
    return true;
}

// =====================================================================================================================
// Mesher
// =====================================================================================================================
void meshSection(const Section& s, const Section* const nb[6], const VoxelSpec& spec, const MaterialTable& mats, VoxelMesh& out,
                 bool greedy) {
    out = VoxelMesh{};
    if (s.uniform() && s.palette()[0] == kAir) return;
    const int D[3] = {s.sx(), s.sy(), s.sz()};
    const float cs[3] = {spec.cell.x, spec.cell.y, spec.cell.z};
    static const MaterialInfo kDefault{};
    auto info = [&](Material m) -> const MaterialInfo& { return m < mats.size() ? mats[m] : kDefault; };
    auto at = [&](int x, int y, int z) -> Material {
        int c[3] = {x, y, z};
        for (int a = 0; a < 3; ++a) {
            if (c[a] < 0 || c[a] >= D[a]) {
                const Section* n = nb[a * 2 + (c[a] < 0 ? 0 : 1)];
                if (!n) return kAir;
                int q[3] = {x, y, z};
                q[a] = c[a] < 0 ? c[a] + D[a] : c[a] - D[a];
                return n->get(q[0], q[1], q[2]);
            }
        }
        return s.get(x, y, z);
    };
    auto visible = [&](Material m, Material n) {
        if (m == kAir || !info(m).visible) return false;
        if (n == kAir || !info(n).visible) return true;
        return !info(n).opaque && n != m;
    };
    std::vector<Material> mask;
    for (int a = 0; a < 3; ++a) {
        const int u = (a + 1) % 3, v = (a + 2) % 3;
        mask.assign(size_t(D[u]) * D[v], kAir);
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            for (int i = 0; i < D[a]; ++i) {
                for (int j = 0; j < D[u]; ++j)
                    for (int k = 0; k < D[v]; ++k) {
                        int c[3]; c[a] = i; c[u] = j; c[v] = k;
                        Material m = s.get(c[0], c[1], c[2]);
                        Material& slot = mask[size_t(j) * D[v] + k];
                        slot = kAir;
                        if (m == kAir) continue;
                        int n[3] = {c[0], c[1], c[2]};
                        n[a] += sgn;
                        if (visible(m, at(n[0], n[1], n[2]))) {
                            slot = m;
                            if (a == 1 && sgn > 0) out.tops.push_back(uint32_t(c[0]) | uint32_t(c[2]) << 8 | uint32_t(c[1]) << 16);
                        }
                    }
                // emit rectangles
                for (int j = 0; j < D[u]; ++j)
                    for (int k = 0; k < D[v];) {
                        Material m = mask[size_t(j) * D[v] + k];
                        if (m == kAir) { ++k; continue; }
                        int w = 1, h = 1;
                        if (greedy) {
                            while (k + w < D[v] && mask[size_t(j) * D[v] + k + w] == m) ++w;
                            for (bool grow = true; grow && j + h < D[u];) {
                                for (int q = 0; q < w; ++q)
                                    if (mask[size_t(j + h) * D[v] + k + q] != m) { grow = false; break; }
                                if (grow) ++h;
                            }
                        }
                        for (int r = 0; r < h; ++r)
                            for (int q = 0; q < w; ++q) mask[size_t(j + r) * D[v] + k + q] = kAir;
                        float base[3];
                        base[a] = float(sgn > 0 ? i + 1 : i); base[u] = float(j); base[v] = float(k);
                        float c4[4][3];
                        for (int t = 0; t < 4; ++t) std::memcpy(c4[t], base, sizeof base);
                        c4[1][u] += float(h);
                        c4[2][u] += float(h); c4[2][v] += float(w);
                        c4[3][v] += float(w);
                        static const int kPos[6] = {0, 1, 2, 0, 2, 3}, kNeg[6] = {0, 2, 1, 0, 3, 2};   // CCW seen from outside
                        const int* order = sgn > 0 ? kPos : kNeg;
                        float nrm[3] = {0, 0, 0};
                        nrm[a] = float(sgn);
                        const uint8_t* col = info(m).color;
                        for (int t = 0; t < 6; ++t) {
                            const float* p = c4[order[t]];
                            out.positions.insert(out.positions.end(), {p[0] * cs[0], p[1] * cs[1], p[2] * cs[2]});
                            out.normals.insert(out.normals.end(), {nrm[0], nrm[1], nrm[2]});
                            out.colors.insert(out.colors.end(), col, col + 4);
                        }
                        k += w;
                    }
            }
        }
    }
}

// =====================================================================================================================
// Raycast
// =====================================================================================================================
bool raycast(const VoxelSpec& spec, DV3 o, V3 dir, double maxDist, const std::function<bool(CellCoord)>& solid, VoxelHit& hit) {
    V3 d = physics::normalize(dir);
    if (physics::length(d) == 0) return false;
    const double cs[3] = {spec.cell.x, spec.cell.y, spec.cell.z};
    const double p[3] = {o.x, o.y, o.z}, dv[3] = {d.x, d.y, d.z};
    int64_t c[3] = {int64_t(std::floor(p[0] / cs[0])), int64_t(std::floor(p[1] / cs[1])), int64_t(std::floor(p[2] / cs[2]))};
    int step[3];
    double tMax[3], tDelta[3];
    const double inf = std::numeric_limits<double>::infinity();
    for (int a = 0; a < 3; ++a) {
        step[a] = dv[a] > 0 ? 1 : dv[a] < 0 ? -1 : 0;
        tDelta[a] = step[a] ? cs[a] / std::fabs(dv[a]) : inf;
        double boundary = step[a] > 0 ? double(c[a] + 1) * cs[a] : double(c[a]) * cs[a];
        tMax[a] = step[a] ? (boundary - p[a]) / dv[a] : inf;
    }
    auto cell = [&] { return CellCoord{c[0], int32_t(c[1]), c[2]}; };
    if (solid(cell())) { hit = {cell(), cell(), {0, 0, 0}, 0}; return true; }
    for (int guard = 0; guard < 1000000; ++guard) {
        int a = tMax[0] < tMax[1] ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
        double t = tMax[a];
        if (t > maxDist) return false;
        CellCoord before = cell();
        c[a] += step[a];
        tMax[a] += tDelta[a];
        if (solid(cell())) {
            V3 n{0, 0, 0};
            n[a] = float(-step[a]);
            hit = {cell(), before, n, t};
            return true;
        }
    }
    return false;
}

// =====================================================================================================================
// Noise
// =====================================================================================================================
namespace noise {
uint64_t hash(uint64_t seed, int64_t x, int64_t y, int64_t z) {
    auto mix = [](uint64_t v) {
        v ^= v >> 30; v *= 0xbf58476d1ce4e5b9ull;
        v ^= v >> 27; v *= 0x94d049bb133111ebull;
        return v ^ (v >> 31);
    };
    uint64_t h = mix(seed + 0x9e3779b97f4a7c15ull);
    h = mix(h ^ uint64_t(x));
    h = mix(h ^ (uint64_t(y) * 0x9e3779b97f4a7c15ull));
    h = mix(h ^ (uint64_t(z) * 0xc2b2ae3d27d4eb4full));
    return h;
}
float hash01(uint64_t seed, int64_t x, int64_t y, int64_t z) { return float(hash(seed, x, y, z) >> 40) / float(1 << 24); }
float perlin2(uint64_t seed, double x, double z) {
    const double fx = std::floor(x), fz = std::floor(z);
    const int64_t ix = int64_t(fx), iz = int64_t(fz);
    const double tx = x - fx, tz = z - fz;
    auto grad = [&](int64_t gx, int64_t gz, double dx, double dz) {
        double ang = double(hash(seed, gx, 0, gz) >> 11) * (6.283185307179586 / 9007199254740992.0);
        return std::cos(ang) * dx + std::sin(ang) * dz;
    };
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    double n00 = grad(ix, iz, tx, tz), n10 = grad(ix + 1, iz, tx - 1, tz);
    double n01 = grad(ix, iz + 1, tx, tz - 1), n11 = grad(ix + 1, iz + 1, tx - 1, tz - 1);
    double u = fade(tx), v = fade(tz);
    double a = n00 + (n10 - n00) * u, b = n01 + (n11 - n01) * u;
    return float((a + (b - a) * v) * 1.4142135623730951);
}
float fbm2(uint64_t seed, double x, double z, int octaves, float lacunarity, float gain) {
    float sum = 0, amp = 1, norm = 0;
    double f = 1;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * perlin2(seed + uint64_t(o) * 7919, x * f, z * f);
        norm += amp;
        amp *= gain;
        f *= lacunarity;
    }
    return sum / norm;
}
} // namespace noise

// =====================================================================================================================
// VoxelWorld
// =====================================================================================================================
namespace {
struct ColKey {
    int64_t x, z;
    bool operator==(const ColKey& o) const { return x == o.x && z == o.z; }
};
struct ColHash { size_t operator()(const ColKey& k) const { return size_t(noise::hash(1, k.x, 0, k.z)); } };
struct SecHash { size_t operator()(const SectionCoord& k) const { return size_t(noise::hash(2, k.x, k.y, k.z)); } };
int64_t cheb(ColKey a, ColKey b) { return std::max(std::llabs(a.x - b.x), std::llabs(a.z - b.z)); }
}

struct VoxelWorld::Impl {
    VoxelWorldConfig cfg;
    jobs::JobSystem& js;
    struct Shared {
        Generator gen;
        MaterialTable mats;
        VoxelWorldConfig cfg;
        std::mutex mu;
        struct Gen { ColKey key; std::vector<std::shared_ptr<const Section>> secs; };
        struct Mesh { SectionCoord coord; uint32_t version; std::shared_ptr<const VoxelMesh> mesh; };
        std::vector<Gen> gens;
        std::vector<Mesh> meshes;
        std::atomic<int> inFlight{0};
    };
    std::shared_ptr<Shared> sh;
    std::vector<jobs::Job> jobs;

    struct Column {
        bool generated = false;
        std::vector<std::shared_ptr<const Section>> secs;
        std::vector<uint32_t> version, meshedVersion, jobVersion;
        std::vector<uint8_t> modified;
    };
    std::unordered_map<ColKey, Column, ColHash> cols;
    std::unordered_map<SectionCoord, std::shared_ptr<const Section>, SecHash> overrides;   // persisted edits
    std::vector<MeshUpdate> updates;
    std::vector<std::pair<int, int>> genOffsets, meshOffsets;   // sorted nearest first
    ColKey viewer{0, 0};
    bool viewerSet = false;
    size_t meshed = 0;

    Impl(const VoxelWorldConfig& c, jobs::JobSystem& j) : cfg(c), js(j) {}
    int nsec() const { return cfg.maxSectionY - cfg.minSectionY + 1; }

    Column* col(ColKey k) { auto it = cols.find(k); return it == cols.end() ? nullptr : &it->second; }
    const Column* col(ColKey k) const { auto it = cols.find(k); return it == cols.end() ? nullptr : &it->second; }
    bool generated(ColKey k) const { const Column* c = col(k); return c && c->generated; }
    const Section* section(SectionCoord s) const {
        if (s.y < cfg.minSectionY || s.y > cfg.maxSectionY) return nullptr;
        const Column* c = col({s.x, s.z});
        return c && c->generated ? c->secs[size_t(s.y - cfg.minSectionY)].get() : nullptr;
    }
    std::shared_ptr<const Section> sectionPtr(SectionCoord s) const {
        if (s.y < cfg.minSectionY || s.y > cfg.maxSectionY) return nullptr;
        const Column* c = col({s.x, s.z});
        return c && c->generated ? c->secs[size_t(s.y - cfg.minSectionY)] : nullptr;
    }

    void scheduleGen(ColKey k) {
        cols[k];   // placeholder: generating
        auto s = sh;
        ++s->inFlight;
        jobs.push_back(js.run([s, k] {
            Shared::Gen g{k, {}};
            const VoxelSpec& sp = s->cfg.spec;
            for (int32_t y = s->cfg.minSectionY; y <= s->cfg.maxSectionY; ++y) {
                auto sec = std::make_shared<Section>(sp.sx, sp.sy, sp.sz);
                s->gen({k.x, y, k.z}, *sec);
                sec->compact();
                g.secs.push_back(std::move(sec));
            }
            std::lock_guard<std::mutex> lock(s->mu);
            s->gens.push_back(std::move(g));
            --s->inFlight;
        }));
    }
    void scheduleMesh(SectionCoord sc, uint32_t version) {
        std::shared_ptr<const Section> center = sectionPtr(sc);
        std::shared_ptr<const Section> nb[6] = {
            sectionPtr({sc.x - 1, sc.y, sc.z}), sectionPtr({sc.x + 1, sc.y, sc.z}), sectionPtr({sc.x, sc.y - 1, sc.z}),
            sectionPtr({sc.x, sc.y + 1, sc.z}), sectionPtr({sc.x, sc.y, sc.z - 1}), sectionPtr({sc.x, sc.y, sc.z + 1})};
        auto s = sh;
        ++s->inFlight;
        jobs.push_back(js.run([s, sc, version, center, n0 = nb[0], n1 = nb[1], n2 = nb[2], n3 = nb[3], n4 = nb[4], n5 = nb[5]] {
            const Section* ns[6] = {n0.get(), n1.get(), n2.get(), n3.get(), n4.get(), n5.get()};
            auto mesh = std::make_shared<VoxelMesh>();
            meshSection(*center, ns, s->cfg.spec, s->mats, *mesh, s->cfg.greedy);
            std::lock_guard<std::mutex> lock(s->mu);
            s->meshes.push_back({sc, version, std::move(mesh)});
            --s->inFlight;
        }));
    }
    void bump(SectionCoord sc) {   // section content changed (or a neighbour's border did): needs a new mesh
        if (sc.y < cfg.minSectionY || sc.y > cfg.maxSectionY) return;
        Column* c = col({sc.x, sc.z});
        if (c && c->generated) ++c->version[size_t(sc.y - cfg.minSectionY)];
    }
    void unload(ColKey k, Column& c) {
        for (int i = 0; i < int(c.secs.size()); ++i) {
            SectionCoord sc{k.x, cfg.minSectionY + i, k.z};
            if (c.modified[size_t(i)]) overrides[sc] = c.secs[size_t(i)];
            if (c.meshedVersion[size_t(i)]) {
                updates.push_back({sc, sectionOrigin(cfg.spec, sc), nullptr});
                --meshed;
            }
        }
    }
};

VoxelWorld::VoxelWorld(const VoxelWorldConfig& cfg, jobs::JobSystem& js, Generator gen, MaterialTable materials)
    : m_(std::make_unique<Impl>(cfg, js)) {
    m_->sh = std::make_shared<Impl::Shared>();
    m_->sh->gen = std::move(gen);
    m_->sh->mats = std::move(materials);
    m_->sh->cfg = cfg;
    const int g = cfg.viewRadius + 1;
    for (int dz = -g; dz <= g; ++dz)
        for (int dx = -g; dx <= g; ++dx) {
            m_->genOffsets.push_back({dx, dz});
            if (std::max(std::abs(dx), std::abs(dz)) <= cfg.viewRadius) m_->meshOffsets.push_back({dx, dz});
        }
    auto byDist = [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
        return a.first * a.first + a.second * a.second < b.first * b.first + b.second * b.second;
    };
    std::stable_sort(m_->genOffsets.begin(), m_->genOffsets.end(), byDist);
    std::stable_sort(m_->meshOffsets.begin(), m_->meshOffsets.end(), byDist);
}

VoxelWorld::~VoxelWorld() {
    for (auto& j : m_->jobs) m_->js.wait(j);
}

void VoxelWorld::update(DV3 viewer) {
    Impl& m = *m_;
    const VoxelSpec& sp = m.cfg.spec;
    // 1. integrate finished jobs
    std::vector<Impl::Shared::Gen> gens;
    std::vector<Impl::Shared::Mesh> meshes;
    {
        std::lock_guard<std::mutex> lock(m.sh->mu);
        gens.swap(m.sh->gens);
        meshes.swap(m.sh->meshes);
    }
    m.jobs.erase(std::remove_if(m.jobs.begin(), m.jobs.end(), [](const jobs::Job& j) { return j.done(); }), m.jobs.end());
    for (auto& g : gens) {
        Impl::Column* c = m.col(g.key);
        if (!c || c->generated) continue;   // unloaded meanwhile
        const size_t n = size_t(m.nsec());
        c->secs = std::move(g.secs);
        c->version.assign(n, 1); c->meshedVersion.assign(n, 0); c->jobVersion.assign(n, 0); c->modified.assign(n, 0);
        for (size_t i = 0; i < n; ++i) {
            auto it = m.overrides.find({g.key.x, m.cfg.minSectionY + int32_t(i), g.key.z});
            if (it != m.overrides.end()) { c->secs[i] = it->second; c->modified[i] = 1; m.overrides.erase(it); }
        }
        c->generated = true;
        // neighbours meshed before this column existed saw air at the shared border
        const ColKey nk[4] = {{g.key.x - 1, g.key.z}, {g.key.x + 1, g.key.z}, {g.key.x, g.key.z - 1}, {g.key.x, g.key.z + 1}};
        for (ColKey k : nk)
            if (Impl::Column* o = m.col(k); o && o->generated)
                for (size_t i = 0; i < n; ++i) if (o->meshedVersion[i]) ++o->version[i];
    }
    for (auto& r : meshes) {
        Impl::Column* c = m.col({r.coord.x, r.coord.z});
        if (!c || !c->generated) continue;
        size_t i = size_t(r.coord.y - m.cfg.minSectionY);
        if (r.version <= c->meshedVersion[i]) continue;
        if (!c->meshedVersion[i]) ++m.meshed;
        c->meshedVersion[i] = r.version;
        if (c->jobVersion[i] == r.version) c->jobVersion[i] = 0;
        m.updates.push_back({r.coord, sectionOrigin(sp, r.coord), std::move(r.mesh)});
    }
    // 2. viewer column
    SectionCoord vs = sectionOf(sp, cellAt(sp, viewer));
    m.viewer = {vs.x, vs.z};
    m.viewerSet = true;
    // 3. unload far columns
    const int64_t keep = m.cfg.viewRadius + 1 + m.cfg.unloadMargin;
    for (auto it = m.cols.begin(); it != m.cols.end();) {
        if (cheb(it->first, m.viewer) > keep) {
            if (it->second.generated) m.unload(it->first, it->second);
            it = m.cols.erase(it);
        } else ++it;
    }
    // 4. generate nearest missing columns, 5. mesh sections whose neighbourhood is generated
    for (auto [dx, dz] : m.genOffsets) {
        if (m.sh->inFlight >= m.cfg.maxJobsInFlight) break;
        ColKey k{m.viewer.x + dx, m.viewer.z + dz};
        if (!m.col(k)) m.scheduleGen(k);
    }
    for (auto [dx, dz] : m.meshOffsets) {
        if (m.sh->inFlight >= m.cfg.maxJobsInFlight) break;
        ColKey k{m.viewer.x + dx, m.viewer.z + dz};
        Impl::Column* c = m.col(k);
        if (!c || !c->generated || !m.generated({k.x - 1, k.z}) || !m.generated({k.x + 1, k.z}) || !m.generated({k.x, k.z - 1}) ||
            !m.generated({k.x, k.z + 1}))
            continue;
        for (size_t i = 0; i < c->secs.size() && m.sh->inFlight < m.cfg.maxJobsInFlight; ++i) {
            if (c->version[i] == c->meshedVersion[i] || c->version[i] == c->jobVersion[i]) continue;
            c->jobVersion[i] = c->version[i];
            m.scheduleMesh({k.x, m.cfg.minSectionY + int32_t(i), k.z}, c->version[i]);
        }
    }
}

std::vector<VoxelWorld::MeshUpdate> VoxelWorld::takeMeshUpdates() {
    std::vector<MeshUpdate> out;
    out.swap(m_->updates);
    return out;
}

Material VoxelWorld::getCell(CellCoord c) const {
    const VoxelSpec& sp = m_->cfg.spec;
    SectionCoord sc = sectionOf(sp, c);
    const Section* s = m_->section(sc);
    if (!s) return kAir;
    return s->get(int(c.x - sc.x * sp.sx), int(c.y - int64_t(sc.y) * sp.sy), int(c.z - sc.z * sp.sz));
}

bool VoxelWorld::setCell(CellCoord c, Material mat) {
    Impl& m = *m_;
    const VoxelSpec& sp = m.cfg.spec;
    SectionCoord sc = sectionOf(sp, c);
    if (sc.y < m.cfg.minSectionY || sc.y > m.cfg.maxSectionY) return false;
    Impl::Column* col = m.col({sc.x, sc.z});
    if (!col || !col->generated) return false;
    const size_t i = size_t(sc.y - m.cfg.minSectionY);
    const int lx = int(c.x - sc.x * sp.sx), ly = int(c.y - int64_t(sc.y) * sp.sy), lz = int(c.z - sc.z * sp.sz);
    if (col->secs[i]->get(lx, ly, lz) == mat) return true;
    auto copy = std::make_shared<Section>(*col->secs[i]);   // sections are immutable once shared with jobs
    copy->set(lx, ly, lz, mat);
    col->secs[i] = std::move(copy);
    col->modified[i] = 1;
    ++col->version[i];
    if (lx == 0) m.bump({sc.x - 1, sc.y, sc.z});
    if (lx == sp.sx - 1) m.bump({sc.x + 1, sc.y, sc.z});
    if (ly == 0) m.bump({sc.x, sc.y - 1, sc.z});
    if (ly == sp.sy - 1) m.bump({sc.x, sc.y + 1, sc.z});
    if (lz == 0) m.bump({sc.x, sc.y, sc.z - 1});
    if (lz == sp.sz - 1) m.bump({sc.x, sc.y, sc.z + 1});
    return true;
}

bool VoxelWorld::loaded(CellCoord c) const { return m_->section(sectionOf(m_->cfg.spec, c)) != nullptr; }

bool VoxelWorld::raycast(DV3 origin, V3 dir, double maxDistance, VoxelHit& hit) const {
    return voxel::raycast(m_->cfg.spec, origin, dir, maxDistance, [this](CellCoord c) { return getCell(c) != kAir; }, hit);
}

void VoxelWorld::forEachModified(const std::function<void(SectionCoord, const Section&)>& fn) const {
    for (const auto& [k, c] : m_->cols)
        if (c.generated)
            for (size_t i = 0; i < c.secs.size(); ++i)
                if (c.modified[i]) fn({k.x, m_->cfg.minSectionY + int32_t(i), k.z}, *c.secs[i]);
    for (const auto& [k, s] : m_->overrides) fn(k, *s);
}

void VoxelWorld::restoreSection(SectionCoord sc, const Section& s) {
    Impl& m = *m_;
    if (sc.y < m.cfg.minSectionY || sc.y > m.cfg.maxSectionY) return;
    auto ptr = std::make_shared<const Section>(s);
    Impl::Column* c = m.col({sc.x, sc.z});
    if (c && c->generated) {
        size_t i = size_t(sc.y - m.cfg.minSectionY);
        c->secs[i] = ptr;
        c->modified[i] = 1;
        ++c->version[i];
        m.bump({sc.x - 1, sc.y, sc.z}); m.bump({sc.x + 1, sc.y, sc.z}); m.bump({sc.x, sc.y - 1, sc.z});
        m.bump({sc.x, sc.y + 1, sc.z}); m.bump({sc.x, sc.y, sc.z - 1}); m.bump({sc.x, sc.y, sc.z + 1});
    } else {
        m.overrides[sc] = ptr;
    }
}

const VoxelSpec& VoxelWorld::spec() const { return m_->cfg.spec; }
size_t VoxelWorld::loadedColumns() const {
    size_t n = 0;
    for (const auto& kv : m_->cols) n += kv.second.generated;
    return n;
}
size_t VoxelWorld::meshedSections() const { return m_->meshed; }
size_t VoxelWorld::jobsInFlight() const { return size_t(m_->sh->inFlight.load()); }
bool VoxelWorld::idle() const {
    const Impl& m = *m_;
    if (m.sh->inFlight > 0 || !m.viewerSet) return false;
    {
        std::lock_guard<std::mutex> lock(m.sh->mu);
        if (!m.sh->gens.empty() || !m.sh->meshes.empty()) return false;
    }
    for (auto [dx, dz] : m.genOffsets)
        if (!m.generated({m.viewer.x + dx, m.viewer.z + dz})) return false;
    for (auto [dx, dz] : m.meshOffsets) {
        const Impl::Column* c = m.col({m.viewer.x + dx, m.viewer.z + dz});
        for (size_t i = 0; i < c->secs.size(); ++i)
            if (c->version[i] != c->meshedVersion[i]) return false;
    }
    return true;
}

} // namespace foundry::voxel
