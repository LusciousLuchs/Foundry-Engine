#include "eaw/Alo.hpp"
#include "eaw/Common.hpp"
#include <algorithm>
#include <cstdio>

namespace foundry::eaw {

Mat34 mat34Identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}; }

Mat34 mat34Mul(const Mat34& a, const Mat34& b) {
    Mat34 r{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j) {
            float s = a[i * 4 + 0] * b[0 * 4 + j] + a[i * 4 + 1] * b[1 * 4 + j] + a[i * 4 + 2] * b[2 * 4 + j];
            if (j == 3) s += a[i * 4 + 3];
            r[i * 4 + j] = s;
        }
    }
    return r;
}
std::array<float, 3> mat34Point(const Mat34& m, const float* p) {
    return {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
            m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
}
std::array<float, 3> mat34Dir(const Mat34& m, const float* d) {
    return {m[0] * d[0] + m[1] * d[1] + m[2] * d[2], m[4] * d[0] + m[5] * d[1] + m[6] * d[2], m[8] * d[0] + m[9] * d[1] + m[10] * d[2]};
}

const AloParam* AloMaterial::find(std::string_view n) const {
    for (const AloParam& p : params) if (iequals(p.name, n)) return &p;
    return nullptr;
}
std::string AloMaterial::baseTexture() const {
    if (const AloParam* p = find("BaseTexture"); p && p->type == AloParam::Texture) return p->texture;
    for (const AloParam& p : params) if (p.type == AloParam::Texture) return p.texture;
    return {};
}

size_t AloModel::triangleCount() const {
    size_t n = 0;
    for (const auto& m : meshes) for (const auto& s : m.subMeshes) n += s.indices.size() / 3;
    return n;
}
size_t AloModel::vertexCount() const {
    size_t n = 0;
    for (const auto& m : meshes) for (const auto& s : m.subMeshes) n += s.vertices.size();
    return n;
}
void AloModel::computeWorld() {
    // Parents normally precede children; resolve in order, guarding against bad indices and cycles.
    for (size_t i = 0; i < bones.size(); ++i) {
        AloBone& b = bones[i];
        b.world = (b.parent >= 0 && size_t(b.parent) < i) ? mat34Mul(bones[size_t(b.parent)].world, b.local) : b.local;
    }
}
int AloModel::findBone(std::string_view name) const {
    for (size_t i = 0; i < bones.size(); ++i) if (iequals(bones[i].name, name)) return int(i);
    return -1;
}

namespace {
constexpr uint32_t kContainer = 0x80000000u;

struct Chunk { uint32_t type = 0; bool container = false; Reader data; };

bool nextChunk(Reader& r, Chunk& c) {
    if (r.remaining() < 8) return false;
    c.type = r.u32();
    uint32_t size = r.u32();
    c.container = (size & kContainer) != 0;
    size &= ~kContainer;
    if (r.remaining() < size) { r.ok = false; return false; }
    c.data = r.sub(size);
    return true;
}

std::string chunkString(Reader d) { return d.str(d.remaining()); }

struct Mini { uint8_t type; Reader data; };
bool nextMini(Reader& r, Mini& m) {
    if (r.remaining() < 2) return false;
    m.type = r.u8();
    uint8_t size = r.u8();
    if (r.remaining() < size) { r.ok = false; return false; }
    m.data = r.sub(size);
    return true;
}

struct Parser {
    AloModel& m;
    void warn(const std::string& s) { if (m.warnings.size() < 100) m.warnings.push_back(s); }
    void unknown(uint32_t type, const char* where) {
        ++m.unknownChunks;
        char b[96]; std::snprintf(b, sizeof b, "skipped chunk 0x%X in %s", type, where);
        warn(b);
    }

    void bone(Reader r) {
        AloBone b;
        Chunk c;
        while (nextChunk(r, c)) {
            if (c.type == 0x203) b.name = chunkString(c.data);
            else if (c.type == 0x205 || c.type == 0x206) {
                b.parent = c.data.i32();
                b.visible = c.data.u32() != 0;
                if (c.type == 0x205) b.billboard = c.data.u32();
                for (float& f : b.local) f = c.data.f32();
                if (!c.data.ok) warn("truncated bone data for '" + b.name + "'");
            } else unknown(c.type, "bone");
        }
        m.bones.push_back(std::move(b));
    }

    void skeleton(Reader r) {
        Chunk c;
        while (nextChunk(r, c)) {
            if (c.type == 0x201) m.bones.reserve(std::min<uint32_t>(c.data.u32(), 4096));   // a hint only; corrupt counts must not allocate
            else if (c.type == 0x202 && c.container) bone(c.data);
            else unknown(c.type, "skeleton");
        }
    }

    void material(Reader r, AloMaterial& mat) {
        Chunk c;
        while (nextChunk(r, c)) {
            if (c.type == 0x10101) { mat.shader = chunkString(c.data); continue; }
            if (c.type < 0x10102 || c.type > 0x10106) { unknown(c.type, "material"); continue; }
            AloParam p;
            p.type = AloParam::Type(c.type - 0x10102);
            Mini mi;
            while (nextMini(c.data, mi)) {
                if (mi.type == 1) p.name = mi.data.str(mi.data.remaining());
                else if (mi.type == 2) {
                    switch (p.type) {
                        case AloParam::Int: p.i = mi.data.i32(); break;
                        case AloParam::Float: p.f[0] = mi.data.f32(); break;
                        case AloParam::Float3: for (int k = 0; k < 3; ++k) p.f[size_t(k)] = mi.data.f32(); break;
                        case AloParam::Float4: for (float& f : p.f) f = mi.data.f32(); break;
                        case AloParam::Texture: p.texture = mi.data.str(mi.data.remaining()); break;
                    }
                }
            }
            mat.params.push_back(std::move(p));
        }
    }

    void geometry(Reader r, AloSubMesh& sm, const std::string& meshName) {
        uint32_t nVerts = 0, nPrims = 0;
        Chunk c;
        while (nextChunk(r, c)) {
            switch (c.type) {
                case 0x10001: nVerts = c.data.u32(); nPrims = c.data.u32(); break;
                case 0x10002: sm.vertexFormat = chunkString(c.data); break;
                case 0x10004: {
                    size_t n = c.data.remaining() / 2;
                    if (nPrims && n < size_t(nPrims) * 3) warn(meshName + ": index buffer shorter than the primitive count");
                    sm.indices.resize(n - n % 3);
                    for (auto& i : sm.indices) i = c.data.u16();
                    break;
                }
                case 0x10005: case 0x10007: {
                    if (!nVerts) { warn(meshName + ": vertex buffer before vertex count"); break; }
                    size_t stride = c.data.remaining() / nVerts;
                    if (stride < 32 || c.data.remaining() % nVerts) { warn(meshName + ": unexpected vertex buffer size"); break; }
                    sm.vertexStride = uint32_t(stride);
                    sm.vertices.resize(nVerts);
                    for (AloVertex& v : sm.vertices) {
                        Reader vr = c.data.sub(stride);
                        for (float& f : v.pos) f = vr.f32();
                        for (float& f : v.normal) f = vr.f32();
                        v.uv[0] = vr.f32(); v.uv[1] = vr.f32();
                        if (stride >= 80) {
                            vr.skip(24);   // uv1..uv3
                            for (float& f : v.tangent) f = vr.f32();
                            for (float& f : v.binormal) f = vr.f32();
                        }
                        if (stride >= 96) for (float& f : v.color) f = vr.f32();
                        if (stride >= 112) {   // bone indices and weights are the last 32 bytes
                            Reader br(vr.p + stride - 32, 32);
                            for (auto& b : v.boneIndex) b = br.u32();
                            for (float& w : v.boneWeight) w = br.f32();
                        }
                    }
                    break;
                }
                case 0x10006: {
                    size_t n = c.data.remaining() / 4;
                    sm.boneMap.resize(n);
                    for (auto& b : sm.boneMap) b = c.data.u32();
                    break;
                }
                case 0x1200: break;   // collision tree: not needed for rendering
                default: unknown(c.type, "sub-mesh");
            }
        }
        for (uint16_t i : sm.indices)
            if (i >= sm.vertices.size()) { warn(meshName + ": index out of range, sub-mesh dropped"); sm.indices.clear(); break; }
    }

    void mesh(Reader r) {
        AloMesh mesh;
        Chunk c;
        while (nextChunk(r, c)) {
            if (c.type == 0x401) mesh.name = chunkString(c.data);
            else if (c.type == 0x402) {
                c.data.u32();   // sub-mesh count; the chunks themselves are authoritative
                for (float& f : mesh.bboxMin) f = c.data.f32();
                for (float& f : mesh.bboxMax) f = c.data.f32();
                c.data.u32();
                mesh.hidden = c.data.u32() != 0;
                mesh.collision = c.data.u32() != 0;
            } else if (c.type == 0x10100 && c.container) {
                mesh.subMeshes.emplace_back();
                material(c.data, mesh.subMeshes.back().material);
            } else if (c.type == 0x10000 && c.container) {
                if (mesh.subMeshes.empty() || !mesh.subMeshes.back().vertices.empty()) mesh.subMeshes.emplace_back();
                geometry(c.data, mesh.subMeshes.back(), mesh.name);
            } else if (c.type == 0x1200) {
            } else unknown(c.type, "mesh");
        }
        m.meshes.push_back(std::move(mesh));
        objects.push_back({0, m.meshes.size() - 1});
    }

    void light(Reader r) {
        AloLight l;
        Chunk c;
        while (nextChunk(r, c)) {
            if (c.type == 0x1301) l.name = chunkString(c.data);
            else if (c.type == 0x1302) {
                l.type = c.data.u32();
                for (float& f : l.color) f = c.data.f32();
                l.intensity = c.data.f32();
            } else unknown(c.type, "light");
        }
        m.lights.push_back(std::move(l));
        objects.push_back({1, m.lights.size() - 1});
    }

    void connections(Reader r) {
        Chunk c;
        while (nextChunk(r, c)) {
            Mini mi;
            if (c.type == 0x601) continue;   // counts; the records that follow are authoritative
            if (c.type == 0x602) {
                uint32_t obj = ~0u, bone = ~0u;
                while (nextMini(c.data, mi)) {
                    if (mi.type == 2) obj = mi.data.u32();
                    else if (mi.type == 3) bone = mi.data.u32();
                }
                if (obj >= objects.size() || bone >= m.bones.size()) { warn("connection to a missing object or bone"); continue; }
                auto [kind, idx] = objects[obj];
                (kind == 0 ? m.meshes[idx].bone : m.lights[idx].bone) = int(bone);
            } else if (c.type == 0x603) {
                AloProxy p;
                while (nextMini(c.data, mi)) {
                    if (mi.type == 5) p.name = mi.data.str(mi.data.remaining());
                    else if (mi.type == 6) p.bone = int(mi.data.u32());
                    else if (mi.type == 7) p.hidden = mi.data.u32() != 0;
                    else if (mi.type == 8) p.altDecreaseStayHidden = mi.data.u32() != 0;
                }
                m.proxies.push_back(std::move(p));
            } else unknown(c.type, "connections");
        }
    }

    std::vector<std::pair<int, size_t>> objects;   // (0 mesh | 1 light, index), in file order
};
}  // namespace

bool parseAlo(const std::vector<uint8_t>& bytes, AloModel& out, std::string* error) {
    out = {};
    Parser p{out};
    Reader r(bytes.data(), bytes.size());
    Chunk c;
    bool any = false;
    while (nextChunk(r, c)) {
        any = true;
        switch (c.type) {
            case 0x200: p.skeleton(c.data); break;
            case 0x400: p.mesh(c.data); break;
            case 0x1300: p.light(c.data); break;
            case 0x600: p.connections(c.data); break;
            case 0x900: out.isParticleSystem = true; break;
            default: p.unknown(c.type, "file");
        }
    }
    if (!r.ok) p.warn("file is truncated (a chunk runs past the end)");
    if (!any) { if (error) *error = "not an ALO file (no chunks)"; return false; }
    for (AloBone& b : out.bones) if (b.parent >= int(out.bones.size())) b.parent = -1;
    out.computeWorld();
    return true;
}

// ------------------------------------------------------------------ writer
namespace {
struct ChunkWriter {
    Writer w;
    std::vector<size_t> open;
    void begin(uint32_t type) { w.u32(type); open.push_back(w.buf.size()); w.u32(0); }
    void end(bool container) {
        size_t at = open.back(); open.pop_back();
        uint32_t size = uint32_t(w.buf.size() - at - 4);
        w.patch32(at, size | (container ? kContainer : 0));
    }
    void stringChunk(uint32_t type, const std::string& s) { begin(type); w.str(s); w.u8(0); end(false); }
    void mini(uint8_t type, const void* d, size_t n) { w.u8(type); w.u8(uint8_t(n)); w.bytes(d, n); }
    void miniU32(uint8_t type, uint32_t v) { mini(type, &v, 4); }
    void miniStr(uint8_t type, const std::string& s) { std::string z = s; z.push_back('\0'); mini(type, z.data(), z.size()); }
};
}  // namespace

std::vector<uint8_t> buildAlo(const AloModel& m) {
    ChunkWriter cw;
    Writer& w = cw.w;
    cw.begin(0x200);
    cw.begin(0x201); w.u32(uint32_t(m.bones.size())); for (int i = 0; i < 31; ++i) w.u32(0); cw.end(false);
    for (const AloBone& b : m.bones) {
        cw.begin(0x202);
        cw.stringChunk(0x203, b.name);
        cw.begin(0x205); w.u32(uint32_t(b.parent)); w.u32(b.visible); w.u32(b.billboard); for (float f : b.local) w.f32(f); cw.end(false);
        cw.end(true);
    }
    cw.end(true);
    for (const AloMesh& mesh : m.meshes) {
        cw.begin(0x400);
        cw.stringChunk(0x401, mesh.name);
        cw.begin(0x402);
        w.u32(uint32_t(mesh.subMeshes.size()));
        for (float f : mesh.bboxMin) w.f32(f);
        for (float f : mesh.bboxMax) w.f32(f);
        w.u32(0); w.u32(mesh.hidden); w.u32(mesh.collision);
        for (int i = 0; i < 22; ++i) w.u32(0);
        cw.end(false);
        for (const AloSubMesh& sm : mesh.subMeshes) {
            cw.begin(0x10100);
            cw.stringChunk(0x10101, sm.material.shader);
            for (const AloParam& p : sm.material.params) {
                cw.begin(0x10102 + uint32_t(p.type));
                cw.miniStr(1, p.name);
                switch (p.type) {
                    case AloParam::Int: cw.mini(2, &p.i, 4); break;
                    case AloParam::Float: cw.mini(2, p.f.data(), 4); break;
                    case AloParam::Float3: cw.mini(2, p.f.data(), 12); break;
                    case AloParam::Float4: cw.mini(2, p.f.data(), 16); break;
                    case AloParam::Texture: cw.miniStr(2, p.texture); break;
                }
                cw.end(false);
            }
            cw.end(true);
            cw.begin(0x10000);
            cw.begin(0x10001); w.u32(uint32_t(sm.vertices.size())); w.u32(uint32_t(sm.indices.size() / 3)); for (int i = 0; i < 30; ++i) w.u32(0); cw.end(false);
            cw.stringChunk(0x10002, sm.vertexFormat.empty() ? "alD3dVertNU2" : sm.vertexFormat);
            cw.begin(0x10004); for (uint16_t i : sm.indices) w.u16(i); cw.end(false);
            cw.begin(0x10007);
            for (const AloVertex& v : sm.vertices) {   // 144-byte master vertex
                for (float f : v.pos) w.f32(f);
                for (float f : v.normal) w.f32(f);
                w.f32(v.uv[0]); w.f32(v.uv[1]); for (int i = 0; i < 6; ++i) w.f32(0);
                for (float f : v.tangent) w.f32(f);
                for (float f : v.binormal) w.f32(f);
                for (float f : v.color) w.f32(f);
                for (int i = 0; i < 4; ++i) w.f32(0);
                for (uint32_t b : v.boneIndex) w.u32(b);
                for (float f : v.boneWeight) w.f32(f);
            }
            cw.end(false);
            if (!sm.boneMap.empty()) { cw.begin(0x10006); for (uint32_t b : sm.boneMap) w.u32(b); cw.end(false); }
            cw.end(true);
        }
        cw.end(true);
    }
    cw.begin(0x600);
    cw.begin(0x601); cw.miniU32(1, uint32_t(m.meshes.size())); cw.miniU32(4, uint32_t(m.proxies.size())); cw.end(false);
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        if (m.meshes[i].bone < 0) continue;
        cw.begin(0x602); cw.miniU32(2, uint32_t(i)); cw.miniU32(3, uint32_t(m.meshes[i].bone)); cw.end(false);
    }
    for (const AloProxy& p : m.proxies) {
        cw.begin(0x603); cw.miniStr(5, p.name); cw.miniU32(6, uint32_t(p.bone)); cw.miniU32(7, p.hidden); cw.end(false);
    }
    cw.end(true);
    return std::move(w.buf);
}

}  // namespace foundry::eaw
