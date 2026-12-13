// glTF loader tests on a .glb built in memory; extra arguments are model files to load and summarise.
//   gltf_tests [model.glb ...]
#include "scene/Gltf.hpp"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace foundry::scene;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

template <class T> static void put(std::vector<uint8_t>& b, const T& v) {
    const auto* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + sizeof v);
}

// A child node (listed before its parent) with one triangle, a material and a rotation animation.
static std::vector<uint8_t> makeGlb() {
    const float s = std::sqrt(0.5f);
    std::vector<uint8_t> bin;
    for (float f : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) put(bin, f);       // 0: positions (36)
    for (uint16_t i : {uint16_t(0), uint16_t(1), uint16_t(2), uint16_t(0)}) put(bin, i);   // 36: indices (6 + pad)
    for (float f : {0.f, 1.f}) put(bin, f);                                         // 44: times (8)
    for (float f : {0.f, 0.f, 0.f, 1.f, 0.f, s, 0.f, s}) put(bin, f);               // 52: rotations (32)
    const std::string json = R"({
      "asset": {"version": "2.0"},
      "scene": 0, "scenes": [{"nodes": [1]}],
      "nodes": [
        {"name": "Child", "mesh": 0, "translation": [1, 0, 0], "rotation": [0, )" + std::to_string(s) + R"(, 0, )" + std::to_string(s) + R"(], "scale": [2, 2, 2]},
        {"name": "Root", "children": [0], "translation": [0, 0, 5]}
      ],
      "meshes": [{"name": "Tri", "primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
      "materials": [{"name": "Paint", "doubleSided": true, "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.25, 1, 1], "metallicFactor": 0}}],
      "animations": [{"name": "Spin", "channels": [{"sampler": 0, "target": {"node": 0, "path": "rotation"}}],
                      "samplers": [{"input": 2, "output": 3}]}],
      "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"},
        {"bufferView": 2, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0], "max": [1]},
        {"bufferView": 3, "componentType": 5126, "count": 2, "type": "VEC4"}
      ],
      "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 6},
        {"buffer": 0, "byteOffset": 44, "byteLength": 8},
        {"buffer": 0, "byteOffset": 52, "byteLength": 32}
      ],
      "buffers": [{"byteLength": 84}]
    })";
    std::string j = json;
    while (j.size() % 4) j += ' ';
    while (bin.size() % 4) bin.push_back(0);
    std::vector<uint8_t> glb;
    put(glb, uint32_t(0x46546C67)); put(glb, uint32_t(2)); put(glb, uint32_t(12 + 8 + j.size() + 8 + bin.size()));
    put(glb, uint32_t(j.size())); put(glb, uint32_t(0x4E4F534A));
    glb.insert(glb.end(), j.begin(), j.end());
    put(glb, uint32_t(bin.size())); put(glb, uint32_t(0x004E4942));
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

static void xform(const Mat4& m, const float v[3], float o[3]) {
    for (int k = 0; k < 3; ++k) o[k] = m[size_t(k)] * v[0] + m[size_t(4 + k)] * v[1] + m[size_t(8 + k)] * v[2] + m[size_t(12 + k)];
}

static void summarise(const char* path) {
    GltfModel m;
    std::string err;
    if (!loadGltf(path, m, err)) { std::printf("%s: %s\n", path, err.c_str()); ++failures; return; }
    float lo[3], hi[3];
    m.bounds(lo, hi);
    std::printf("%s: %zu nodes, %zu meshes, %zu materials, %zu images, %zu animations, %zu triangles\n", path, m.nodes.size(),
                m.meshes.size(), m.materials.size(), m.images.size(), m.animations.size(), m.triangleCount());
    std::printf("  bounds (%.2f %.2f %.2f) .. (%.2f %.2f %.2f)\n  nodes:", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    for (const GltfNode& n : m.nodes) std::printf(" %s%s", n.name.c_str(), n.parent >= 0 ? "" : "*");
    std::printf("\n");
    CHECK(!m.roots.empty() && m.triangleCount() > 0);
}

int main(int argc, char** argv) {
    const std::vector<uint8_t> glb = makeGlb();
    GltfModel m;
    std::string err;
    CHECK(loadGltfMemory(glb.data(), glb.size(), m, err));
    if (failures) { std::printf("%s\n", err.c_str()); return 1; }

    CHECK(m.nodes.size() == 2 && m.meshes.size() == 1 && m.materials.size() == 1 && m.animations.size() == 1);
    CHECK(m.findNode("Child") == 0 && m.findNode("Root") == 1 && m.findNode("Nope") == -1);
    CHECK(m.nodes[0].parent == 1 && m.nodes[1].parent == -1 && m.nodes[1].children.size() == 1);
    CHECK(m.roots.size() == 1 && m.roots[0] == 1);
    CHECK(m.nodes[0].mesh == 0 && m.nodes[1].mesh == -1);

    const GltfPrimitive& p = m.meshes[0].primitives[0];
    CHECK(p.vertexCount() == 3 && p.triangleCount() == 1 && p.normals.empty() && p.material == 0);
    CHECK(near(p.hi[0], 1) && near(p.hi[1], 1) && near(p.lo[2], 0));
    CHECK(near(m.materials[0].baseColor[1], 0.25f) && m.materials[0].doubleSided && near(m.materials[0].metallic, 0));

    // Child: scale 2, +90 deg about Y, +1 x; Root: +5 z.  (1,0,0) -> (2,0,0) -> (0,0,-2) -> (1,0,-2) -> (1,0,3)
    const std::vector<Mat4> w = m.worldMatrices();
    const float v[3] = {1, 0, 0};
    float o[3];
    xform(w[0], v, o);
    CHECK(near(o[0], 1) && near(o[1], 0) && near(o[2], 3));
    float lo[3], hi[3];
    m.bounds(lo, hi);
    CHECK(near(lo[0], 1) && near(hi[0], 1) && near(lo[2], 3) && near(hi[2], 5) && near(hi[1], 2));

    // A local override replaces the node's own transform.
    std::vector<Mat4> local(m.nodes.size());
    for (size_t i = 0; i < local.size(); ++i) local[i] = m.localMatrix(int(i));
    local[0] = Mat4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    xform(m.worldMatrices(&local)[0], v, o);
    CHECK(near(o[0], 1) && near(o[2], 5));

    // Animation: identity at t=0, 45 deg at 0.5, 90 deg at 1 (and wraps when looping).
    CHECK(m.findAnimation("Spin") == 0 && near(m.animations[0].duration, 1));
    std::vector<GltfNode> pose = m.nodes;
    sampleAnimation(m, 0, 0.5f, false, pose);
    CHECK(near(pose[0].rotation[1], std::sin(0.3926991f)) && near(pose[0].rotation[3], std::cos(0.3926991f)));
    sampleAnimation(m, 0, 2.0f, false, pose);
    CHECK(near(pose[0].rotation[1], std::sqrt(0.5f)));
    sampleAnimation(m, 0, 1.25f, true, pose);
    CHECK(near(pose[0].rotation[1], std::sin(0.1963495f)));   // 22.5 deg: half-angle 11.25

    // Errors are reported, not thrown.
    GltfModel bad;
    CHECK(!loadGltfMemory("not a model", 11, bad, err) && !err.empty());
    CHECK(!loadGltf("does/not/exist.glb", bad, err) && err.find("not found") != std::string::npos);

    for (int i = 1; i < argc; ++i) summarise(argv[i]);
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("gltf tests passed\n");
    return 0;
}
