#pragma once
// glTF 2.0 loader (.glb and .gltf with external or embedded buffers), built on cgltf. Pure C++, no graphics.
// Loads triangle meshes (positions, normals, UV0, vertex colours, indices), PBR base colour/metal/rough materials
// (factor + texture, including images embedded in .glb), the node hierarchy (TRS and world transforms), skins
// (joints, inverse bind matrices, per-vertex JOINTS_0/WEIGHTS_0) and animations (translation/rotation/scale channels;
// LINEAR, STEP and CUBICSPLINE). Units are whatever the file uses (glTF says metres; some exporters write millimetres).
// Posing, sampling and skinning live in scene/Animation.hpp.
#include "scene/Obj.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace foundry::scene {

struct GltfMaterial {
    std::string name;
    float baseColor[4] = {1, 1, 1, 1};
    float metallic = 1, roughness = 1;
    float emissive[3] = {0, 0, 0};
    float emissiveStrength = 1;              // KHR_materials_emissive_strength
    int baseColorImage = -1;                 // index into GltfModel::images, or -1
    bool doubleSided = false;
};
struct GltfImage {
    std::string uri;                         // external file (resolved to a full path), empty if embedded
    std::string mimeType;
    std::vector<uint8_t> data;               // embedded bytes (png/jpg), empty if external
};
struct GltfPrimitive {
    std::vector<float> positions, normals, uvs, colors;   // 3, 3, 2, 4 per vertex (normals/uvs/colors may be empty)
    std::vector<uint32_t> indices;           // triangle list (generated if the file had none)
    std::vector<uint16_t> joints;            // 4 per vertex (JOINTS_0, indices into the skin's joint list), or empty
    std::vector<float> weights;              // 4 per vertex (WEIGHTS_0, normalised to sum 1), or empty
    int material = -1;
    float lo[3]{0, 0, 0}, hi[3]{0, 0, 0};
};
struct GltfMesh { std::string name; std::vector<GltfPrimitive> primitives; };
struct GltfNode {
    std::string name;
    int mesh = -1, parent = -1, skin = -1;
    float t[3] = {0, 0, 0}, r[4] = {0, 0, 0, 1}, s[3] = {1, 1, 1};   // rest pose: translation, rotation (x y z w), scale
    float local[16];                         // column-major (glTF convention)
    float world[16];
    std::vector<int> children;
};
struct GltfSkin {
    std::string name;
    std::vector<int> joints;                 // node indices
    std::vector<float> inverseBind;          // 16 per joint, column-major (identity if the file had none)
};
struct GltfAnimSampler {
    enum Interp : uint8_t { Linear, Step, CubicSpline };
    std::vector<float> times;                // key times in seconds, ascending
    std::vector<float> values;               // comps per key (3 per key for CUBICSPLINE: in-tangent, value, out-tangent)
    int comps = 0;                           // 3 translation/scale, 4 rotation
    Interp interp = Linear;
};
struct GltfAnimChannel {
    enum Path : uint8_t { Translation, Rotation, Scale };
    int node = -1, sampler = -1;
    Path path = Translation;
};
struct GltfAnimation {
    std::string name;
    std::vector<GltfAnimSampler> samplers;
    std::vector<GltfAnimChannel> channels;
    float duration = 0;                      // last key time over every sampler
};
struct GltfModel {
    std::vector<GltfMesh> meshes;
    std::vector<GltfMaterial> materials;
    std::vector<GltfImage> images;
    std::vector<GltfNode> nodes;
    std::vector<int> roots;                  // scene root nodes
    std::vector<int> order;                  // every node, parents before children
    std::vector<GltfSkin> skins;
    std::vector<GltfAnimation> animations;
    float lo[3]{0, 0, 0}, hi[3]{0, 0, 0};    // bounds of every mesh instance in world space
    size_t triangleCount() const;            // of every mesh instance
};

bool loadGltf(const std::string& path, GltfModel& out, std::string& error);
// Every mesh instance transformed by its node's world matrix, as one triangle soup (flat shading if no normals).
// `scale` multiplies positions (e.g. 0.001 for a file in millimetres).
void flattenGltf(const GltfModel& model, ObjMesh& out, float scale = 1.0f);
// Convenience: load .obj, .glb, .gltf or .blend (see BlendImport.hpp) into an ObjMesh.
bool loadMeshFile(const std::string& path, ObjMesh& out, std::string& error);

} // namespace foundry::scene
