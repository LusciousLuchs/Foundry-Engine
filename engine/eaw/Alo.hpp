#pragma once
// ALO models (Alamo engine). A file is a sequence of chunks: { u32 type, u32 size } where bit 31 of size marks a
// container holding further chunks. Some leaf chunks hold "mini-chunks" { u8 type, u8 size }.
//
//   0x200  skeleton            0x201 bone count, 0x202 bone { 0x203 name, 0x205 data v2 | 0x206 data v1 }
//   0x400  mesh                0x401 name, 0x402 info, then per sub-mesh: 0x10100 material, 0x10000 geometry
//            0x10100 material  0x10101 shader, 0x10102..0x10106 params (int/float/float3/texture/float4)
//            0x10000 geometry  0x10001 counts, 0x10002 vertex format, 0x10004 indices, 0x10005|0x10007 vertices,
//                              0x10006 bone map, 0x1200 collision tree
//   0x1300 light               0x1301 name, 0x1302 data
//   0x600  connections         0x601 counts, 0x602 object -> bone, 0x603 proxy
// Meshes and lights are "objects", numbered in file order; 0x602 attaches object N to a bone.
// Bone matrices are 3x4, row-major, translation in the last column, relative to the parent bone.
// Coordinates are the game's: Z up.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace foundry::eaw {

using Mat34 = std::array<float, 12>;            // rows: r00 r01 r02 tx | r10 r11 r12 ty | r20 r21 r22 tz
Mat34 mat34Identity();
Mat34 mat34Mul(const Mat34& a, const Mat34& b);   // a * b (apply b first)
std::array<float, 3> mat34Point(const Mat34& m, const float* p);
std::array<float, 3> mat34Dir(const Mat34& m, const float* d);

struct AloBone {
    std::string name;
    int parent = -1;
    bool visible = true;
    uint32_t billboard = 0;
    Mat34 local = mat34Identity();
    Mat34 world = mat34Identity();   // computed after load
};

struct AloParam {
    enum Type { Int, Float, Float3, Texture, Float4 } type = Float;
    std::string name;
    std::array<float, 4> f{};
    int32_t i = 0;
    std::string texture;
};

struct AloMaterial {
    std::string shader;               // e.g. "MeshAlt.fx", "MeshBumpColorize.fx", "RSkinGloss.fx"
    std::vector<AloParam> params;
    const AloParam* find(std::string_view name) const;
    std::string baseTexture() const;  // "BaseTexture" texture param, or the first texture param
};

struct AloVertex {
    float pos[3]{}, normal[3]{}, uv[2]{};
    float tangent[3]{}, binormal[3]{};
    float color[4]{1, 1, 1, 1};
    uint32_t boneIndex[4]{};
    float boneWeight[4]{};
};

struct AloSubMesh {
    AloMaterial material;
    std::string vertexFormat;         // e.g. "alD3dVertNU2", "alD3dVertRSkinNU2"
    std::vector<AloVertex> vertices;
    std::vector<uint16_t> indices;    // triangle list
    std::vector<uint32_t> boneMap;    // skinned meshes: vertex bone index -> skeleton bone
    uint32_t vertexStride = 0;        // as stored
};

struct AloMesh {
    std::string name;
    bool hidden = false, collision = false;
    float bboxMin[3]{}, bboxMax[3]{};
    std::vector<AloSubMesh> subMeshes;
    int bone = -1;                    // from the connections chunk
};

struct AloLight { std::string name; uint32_t type = 0; float color[3]{1, 1, 1}; float intensity = 1; int bone = -1; };
struct AloProxy { std::string name; int bone = -1; bool hidden = false; bool altDecreaseStayHidden = false; };

struct AloModel {
    std::vector<AloBone> bones;
    std::vector<AloMesh> meshes;
    std::vector<AloLight> lights;
    std::vector<AloProxy> proxies;
    bool isParticleSystem = false;    // particle .alo files hold an 0x900 chunk instead of meshes
    std::vector<std::string> warnings;
    size_t unknownChunks = 0;

    size_t triangleCount() const;
    size_t vertexCount() const;
    void computeWorld();              // fills AloBone::world from the hierarchy
    int findBone(std::string_view name) const;   // case-insensitive, -1 if missing
};

bool parseAlo(const std::vector<uint8_t>& bytes, AloModel& out, std::string* error = nullptr);
// Writes the subset this parser reads (skeleton v2, meshes with 144-byte vertices, materials, connections).
// Used to synthesise test models; the game's own files contain more chunk types than this emits.
std::vector<uint8_t> buildAlo(const AloModel& model);

}  // namespace foundry::eaw
