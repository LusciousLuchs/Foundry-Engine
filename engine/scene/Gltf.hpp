#pragma once
// glTF 2.0 loader (.gltf with external or embedded buffers, and binary .glb), parsed with cgltf.
// Pure C++: keeps the node tree (names, parents, local TRS), meshes as triangle primitives, base-colour materials,
// images and TRS animations. Skins and morph targets are not loaded.
// Matrices are column-major float[16] (glTF and raylib order: m[12..14] is the translation).
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace foundry::scene {

using Mat4 = std::array<float, 16>;

struct GltfPrimitive {
    std::vector<float> positions;   // 3 per vertex
    std::vector<float> normals;     // 3 per vertex, or empty
    std::vector<float> uvs;         // 2 per vertex (TEXCOORD_0), or empty
    std::vector<float> colors;      // 4 per vertex (COLOR_0, linear), or empty
    std::vector<uint32_t> indices;  // triangle list, 3 per triangle (generated when the file has none)
    int material = -1;              // index into GltfModel::materials, -1 = default
    float lo[3]{0, 0, 0}, hi[3]{0, 0, 0};
    size_t vertexCount() const { return positions.size() / 3; }
    size_t triangleCount() const { return indices.size() / 3; }
};

struct GltfMesh {
    std::string name;
    std::vector<GltfPrimitive> primitives;
};

struct GltfMaterial {
    std::string name;
    float baseColor[4]{1, 1, 1, 1};   // linear RGBA (baseColorFactor)
    float metallic = 1.0f, roughness = 1.0f;
    float emissive[3]{0, 0, 0};
    bool doubleSided = false;
    bool blend = false;               // alphaMode BLEND
    float alphaCutoff = -1.0f;        // alphaMode MASK: the cutoff; otherwise -1
    int baseColorImage = -1;          // index into GltfModel::images, -1 = none
};

struct GltfImage {
    std::string name, mimeType;
    std::string path;                 // external image file (resolved against the model's folder), or empty
    std::vector<uint8_t> bytes;       // embedded image (buffer view or data: URI), or empty
};

struct GltfNode {
    std::string name;
    int parent = -1;
    std::vector<int> children;
    int mesh = -1;                    // index into GltfModel::meshes, -1 = none
    float translation[3]{0, 0, 0};
    float rotation[4]{0, 0, 0, 1};    // quaternion x, y, z, w
    float scale[3]{1, 1, 1};
    bool hasMatrix = false;           // the file gave a matrix instead of TRS (kept in `matrix`)
    Mat4 matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct GltfChannel {
    int node = -1;
    enum Path { Translation, Rotation, Scale } path = Translation;
    enum Interp { Linear, Step, CubicSpline } interp = Linear;
    std::vector<float> times;
    std::vector<float> values;        // 3 or 4 per key (cubic spline: in-tangent, value, out-tangent per key)
};

struct GltfAnimation {
    std::string name;
    float duration = 0;
    std::vector<GltfChannel> channels;
};

struct GltfModel {
    std::vector<GltfNode> nodes;
    std::vector<GltfMesh> meshes;
    std::vector<GltfMaterial> materials;
    std::vector<GltfImage> images;
    std::vector<GltfAnimation> animations;
    std::vector<int> roots;           // root nodes of the default scene

    int findNode(const std::string& name) const;       // -1 if absent
    int findAnimation(const std::string& name) const;  // -1 if absent
    Mat4 localMatrix(int node) const;                  // from the node's TRS (or matrix)
    // World matrix of every node. `local` (optional, one per node) replaces the nodes' own local matrices.
    std::vector<Mat4> worldMatrices(const std::vector<Mat4>* local = nullptr) const;
    // Rest-pose bounds of everything the scene draws.
    void bounds(float lo[3], float hi[3]) const;
    size_t triangleCount() const;
};

bool loadGltf(const std::string& path, GltfModel& out, std::string& error);
bool loadGltfMemory(const void* data, size_t size, GltfModel& out, std::string& error);   // .glb or self-contained .gltf

// Local TRS -> matrix, and matrix multiply (a * b, column-major: b is applied first).
Mat4 composeTRS(const float t[3], const float r[4], const float s[3]);
Mat4 mul(const Mat4& a, const Mat4& b);
// Pose `nodes` (a copy of the model's nodes) at time t of an animation; t wraps by the duration when loop is set.
void sampleAnimation(const GltfModel& m, int anim, float t, bool loop, std::vector<GltfNode>& nodes);

} // namespace foundry::scene
