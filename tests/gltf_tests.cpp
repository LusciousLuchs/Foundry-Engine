// glTF loader tests: a .glb written here (so the test needs no assets), plus the PolyBrick brick kit when its
// export folder is passed as argv[1] (every .glb must match its .obj twin: .glb is millimetres, .obj metres).
#include "scene/Gltf.hpp"
#include "scene/Scene.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
using namespace foundry::scene;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) < e; }

// One unit cube (24 verts with normals, 36 indices), used by two nodes: parent translated (10,0,0), child scaled 2 and
// moved (0,5,0) in the parent's space. A red material.
static void writeTestGlb(const std::string& path) {
    std::vector<float> pos, nrm; std::vector<uint16_t> idx;
    const float N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        float n[3] = {N[f][0], N[f][1], N[f][2]}, u[3], v[3];
        int a = f / 2;   // axis
        int b = (a + 1) % 3, c = (a + 2) % 3;
        u[0] = u[1] = u[2] = 0; v[0] = v[1] = v[2] = 0; u[b] = 1; v[c] = 1;
        uint16_t base = uint16_t(pos.size() / 3);
        for (int k = 0; k < 4; ++k) {
            float su = (k == 1 || k == 2) ? 0.5f : -0.5f, sv = (k >= 2) ? 0.5f : -0.5f;
            for (int i = 0; i < 3; ++i) { pos.push_back(n[i] * 0.5f + u[i] * su + v[i] * sv); nrm.push_back(n[i]); }
        }
        uint16_t q[6] = {0, 1, 2, 0, 2, 3}; for (uint16_t x : q) idx.push_back(uint16_t(base + x));
    }
    std::vector<uint8_t> bin;
    auto put = [&](const void* p, size_t n) { const uint8_t* b = static_cast<const uint8_t*>(p); bin.insert(bin.end(), b, b + n); while (bin.size() % 4) bin.push_back(0); };
    size_t oPos = 0; put(pos.data(), pos.size() * 4);
    size_t oNrm = bin.size(); put(nrm.data(), nrm.size() * 4);
    size_t oIdx = bin.size(); put(idx.data(), idx.size() * 2);
    char json[2048];
    std::snprintf(json, sizeof json,
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"parent\",\"mesh\":0,\"translation\":[10,0,0],\"children\":[1]},{\"name\":\"child\",\"mesh\":0,\"translation\":[0,5,0],\"scale\":[2,2,2]}],"
        "\"meshes\":[{\"name\":\"cube\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1},\"indices\":2,\"material\":0}]}],"
        "\"materials\":[{\"name\":\"red\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0,0,1],\"metallicFactor\":0,\"roughnessFactor\":0.5}}],"
        "\"buffers\":[{\"byteLength\":%zu}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu},{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\",\"min\":[-0.5,-0.5,-0.5],\"max\":[0.5,0.5,0.5]},"
        "{\"bufferView\":1,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\"},{\"bufferView\":2,\"componentType\":5123,\"count\":36,\"type\":\"SCALAR\"}]}",
        bin.size(), oPos, pos.size() * 4, oNrm, nrm.size() * 4, oIdx, idx.size() * 2);
    std::string js = json; while (js.size() % 4) js += ' ';
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    u32(0x46546C67); u32(2); u32(uint32_t(12 + 8 + js.size() + 8 + bin.size()));
    u32(uint32_t(js.size())); u32(0x4E4F534A); f.write(js.data(), long(js.size()));
    u32(uint32_t(bin.size())); u32(0x004E4942); f.write(reinterpret_cast<const char*>(bin.data()), long(bin.size()));
}

int main(int argc, char** argv) {
    {
        writeTestGlb("gltf_test_cubes.glb");
        GltfModel m; std::string err;
        CHECK(loadGltf("gltf_test_cubes.glb", m, err));
        if (!err.empty()) std::printf("%s\n", err.c_str());
        CHECK(m.meshes.size() == 1 && m.meshes[0].primitives.size() == 1 && m.nodes.size() == 2 && m.roots.size() == 1 && m.roots[0] == 0);
        CHECK(m.materials.size() == 1 && m.materials[0].name == "red" && near(m.materials[0].baseColor[0], 1) && near(m.materials[0].baseColor[1], 0) && near(m.materials[0].roughness, 0.5f));
        CHECK(m.nodes[1].parent == 0 && near(m.nodes[1].world[12], 10) && near(m.nodes[1].world[13], 5) && near(m.nodes[1].world[0], 2));
        CHECK(m.triangleCount() == 24);
        CHECK(near(m.lo[0], 9) && near(m.hi[0], 11) && near(m.lo[1], -0.5f) && near(m.hi[1], 6) && near(m.lo[2], -1) && near(m.hi[2], 1));
        ObjMesh o; flattenGltf(m, o, 0.5f);
        CHECK(o.triangleCount() == 24 && near(o.hi[1], 3) && near(o.lo[0], 4.5f));
        bool unitNormals = true; for (size_t i = 0; i < o.normals.size(); i += 3) if (!near(std::sqrt(o.normals[i] * o.normals[i] + o.normals[i + 1] * o.normals[i + 1] + o.normals[i + 2] * o.normals[i + 2]), 1, 1e-3f)) unitNormals = false;
        CHECK(unitNormals);
        // the scene loads .glb meshes like .obj ones
        Scene s; CHECK(s.exec("mesh twin file=gltf_test_cubes.glb").ok);
        const ObjMesh* sm = s.model("gltf_test_cubes.glb"); CHECK(sm && sm->triangleCount() == 24);
        { std::ofstream bad("gltf_bad.glb"); bad << "glTF garbage"; }
        GltfModel b; CHECK(!loadGltf("gltf_bad.glb", b, err) && !err.empty());
        CHECK(!loadGltf("no_such_file.glb", b, err));
        std::filesystem::remove("gltf_bad.glb"); std::filesystem::remove("gltf_test_cubes.glb");
    }
    if (argc > 1) {   // the PolyBrick brick kit: every .glb (mm) matches its .obj (m)
        std::string root = argv[1]; int n = 0;
        for (const auto& e : std::filesystem::directory_iterator(root + "/glb")) {
            if (e.path().extension() != ".glb") continue;
            GltfModel m; std::string err; ObjMesh obj;
            std::string objPath = root + "/obj/" + e.path().stem().string() + ".obj";
            if (!loadGltf(e.path().string(), m, err)) { std::printf("FAIL %s: %s\n", e.path().filename().string().c_str(), err.c_str()); ++failures; continue; }
            if (!std::filesystem::exists(objPath)) continue;
            loadObj(objPath, obj, err);
            ObjMesh g; flattenGltf(m, g, 0.001f);
            bool ok = true; for (int c = 0; c < 3; ++c) ok = ok && near(g.lo[c], obj.lo[c], 2e-5f) && near(g.hi[c], obj.hi[c], 2e-5f);
            if (!ok) { std::printf("FAIL %s bounds %g..%g x %g..%g vs obj %g..%g x %g..%g\n", e.path().filename().string().c_str(), g.lo[0], g.hi[0], g.lo[1], g.hi[1], obj.lo[0], obj.hi[0], obj.lo[1], obj.hi[1]); ++failures; }
            ++n;
        }
        std::printf("%d brick .glb files checked\n", n);
        CHECK(n >= 40);
    }
    std::printf(failures ? "%d failure(s)\n" : "gltf tests passed\n", failures);
    return failures;
}
