#pragma once
// glTF 2.0 loader (.glb and .gltf with external or embedded buffers), built on cgltf. Pure C++, no graphics.
// Loads triangle meshes (positions, normals, UV0, vertex colours, indices), PBR base colour/metal/rough materials
// (factor + texture, including images embedded in .glb), the node hierarchy with world transforms, and skins are
// ignored for now. Units are whatever the file uses (glTF says metres; some exporters write millimetres).
#include "scene/Obj.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace foundry::scene {

struct GltfMaterial {
    std::string name;
    float baseColor[4] = {1, 1, 1, 1};
    float metallic = 1, roughness = 1;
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
    int material = -1;
    float lo[3]{0, 0, 0}, hi[3]{0, 0, 0};
};
struct GltfMesh { std::string name; std::vector<GltfPrimitive> primitives; };
struct GltfNode {
    std::string name;
    int mesh = -1, parent = -1;
    float local[16];                         // column-major (glTF convention)
    float world[16];
    std::vector<int> children;
};
struct GltfModel {
    std::vector<GltfMesh> meshes;
    std::vector<GltfMaterial> materials;
    std::vector<GltfImage> images;
    std::vector<GltfNode> nodes;
    std::vector<int> roots;                  // scene root nodes
    float lo[3]{0, 0, 0}, hi[3]{0, 0, 0};    // bounds of every mesh instance in world space
    size_t triangleCount() const;            // of every mesh instance
};

bool loadGltf(const std::string& path, GltfModel& out, std::string& error);
// Every mesh instance transformed by its node's world matrix, as one triangle soup (flat shading if no normals).
// `scale` multiplies positions (e.g. 0.001 for a file in millimetres).
void flattenGltf(const GltfModel& model, ObjMesh& out, float scale = 1.0f);
// Convenience: load .obj, .glb or .gltf into an ObjMesh.
bool loadMeshFile(const std::string& path, ObjMesh& out, std::string& error);

} // namespace foundry::scene
