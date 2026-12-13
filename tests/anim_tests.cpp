// Skins and animation: a .gltf written here with an embedded base64 buffer (two joints, one skinned triangle, a node
// given as a matrix, a LINEAR rotation channel and a STEP translation channel). Optional argv[1]: a figure .glb
// (e.g. PolyBrick's art/figures/export/A_jointed.glb) to check rigid-hierarchy posing on real data.
#include "scene/Animation.hpp"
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
static bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) < e; }

static std::string base64(const std::vector<uint8_t>& d) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < d.size(); i += 3) {
        uint32_t v = uint32_t(d[i]) << 16 | (i + 1 < d.size() ? uint32_t(d[i + 1]) << 8 : 0) | (i + 2 < d.size() ? d[i + 2] : 0);
        o += T[v >> 18 & 63]; o += T[v >> 12 & 63];
        o += i + 1 < d.size() ? T[v >> 6 & 63] : '='; o += i + 2 < d.size() ? T[v & 63] : '=';
    }
    return o;
}

static void writeTestGltf(const std::string& path) {
    std::vector<uint8_t> buf;
    auto putF = [&](std::initializer_list<float> fs) { for (float f : fs) { uint8_t b[4]; std::memcpy(b, &f, 4); buf.insert(buf.end(), b, b + 4); } };
    auto putU16 = [&](std::initializer_list<uint16_t> us) { for (uint16_t u : us) { buf.push_back(uint8_t(u)); buf.push_back(uint8_t(u >> 8)); } };
    putF({0, 0, 0, 0, 2, 0, 1, 0, 0});                                   // 0: positions (36)
    putU16({0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0});                        // 36: joints (24)
    putF({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});                          // 60: weights (48)
    putF({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,                // 108: inverse binds (128)
          1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1});
    putF({0, 1});                                                        // 236: times (8)
    const float s45 = std::sqrt(0.5f);
    putF({0, 0, 0, 1, 0, 0, s45, s45});                                  // 244: rotations (32)
    putF({5, 0, 0, 5, 3, 0});                                            // 276: translations (24)
    struct View { int off, len; };
    const View views[7] = {{0, 36}, {36, 24}, {60, 48}, {108, 128}, {236, 8}, {244, 32}, {276, 24}};
    std::string bv;
    for (int i = 0; i < 7; ++i) bv += std::string(i ? "," : "") + "{\"buffer\":0,\"byteOffset\":" + std::to_string(views[i].off) + ",\"byteLength\":" + std::to_string(views[i].len) + "}";
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,2,3]}],
 "nodes":[{"name":"root","children":[1]},{"name":"arm","translation":[0,1,0]},{"name":"skinned","mesh":0,"skin":0},
          {"name":"prop","matrix":[2,0,0,0, 0,2,0,0, 0,0,2,0, 5,0,0,1]}],
 "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
 "skins":[{"joints":[0,1],"inverseBindMatrices":3}],
 "animations":[{"name":"wave","samplers":[{"input":4,"output":5,"interpolation":"LINEAR"},{"input":4,"output":6,"interpolation":"STEP"}],
   "channels":[{"sampler":0,"target":{"node":1,"path":"rotation"}},{"sampler":1,"target":{"node":3,"path":"translation"}}]}],
 "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,2,0]},
   {"bufferView":1,"componentType":5123,"count":3,"type":"VEC4"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
   {"bufferView":3,"componentType":5126,"count":2,"type":"MAT4"},{"bufferView":4,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},
   {"bufferView":5,"componentType":5126,"count":2,"type":"VEC4"},{"bufferView":6,"componentType":5126,"count":2,"type":"VEC3"}],
 "bufferViews":[)" + bv + R"(],
 "buffers":[{"byteLength":)" + std::to_string(buf.size()) + R"(,"uri":"data:application/octet-stream;base64,)" + base64(buf) + R"("}]})";
    std::ofstream(path, std::ios::binary) << json;
}

static void skinV1(const GltfModel& m, const Pose& p, float* out) {
    std::vector<float> pal; skinMatrices(m, 0, p, pal);
    float pos[9]; skinPrimitive(m.meshes[0].primitives[0], pal.data(), pos, nullptr);
    std::memcpy(out, pos + 3, 3 * sizeof(float));
}

int main(int argc, char** argv) {
    const std::string path = (std::filesystem::temp_directory_path() / "foundry_anim_test.gltf").string();
    writeTestGltf(path);
    GltfModel m; std::string err;
    if (!loadGltf(path, m, err)) { std::printf("FAIL load: %s\n", err.c_str()); return 1; }
    CHECK(m.skins.size() == 1 && m.skins[0].joints.size() == 2 && m.skins[0].joints[1] == 1);
    CHECK(near(m.skins[0].inverseBind[16 + 13], -1));
    const GltfPrimitive& pr = m.meshes[0].primitives[0];
    CHECK(pr.joints.size() == 12 && pr.weights.size() == 12 && pr.joints[4] == 1);
    CHECK(m.animations.size() == 1 && m.animations[0].name == "wave" && near(m.animations[0].duration, 1));
    CHECK(m.animations[0].channels.size() == 2);
    CHECK(m.nodes[2].skin == 0);
    CHECK(m.order.size() == 4 && m.order[0] == 0 && m.order[1] == 1);
    const int prop = findNode(m, "prop");
    CHECK(prop == 3 && near(m.nodes[3].t[0], 5) && near(m.nodes[3].s[1], 2) && near(m.nodes[3].r[3], 1));
    CHECK(findAnimation(m, "wave") == 0 && findAnimation(m, "nope") == -1);

    Pose p = restPose(m);
    CHECK(near(p.worldOf(1)[13], 1));
    float v[3];
    skinV1(m, p, v);
    CHECK(near(v[0], 0) && near(v[1], 2));                       // bind pose reproduces the mesh

    sampleAnimation(m, 0, 0.5f, p); computeWorld(m, p); skinV1(m, p, v);
    CHECK(near(v[0], -0.70711f) && near(v[1], 1.70711f));        // 45 degrees about Z around the arm joint
    CHECK(near(p.local[3].t[1], 0));                             // STEP holds the first key
    sampleAnimation(m, 0, 1.0f, p, 1.0f, false); computeWorld(m, p); skinV1(m, p, v);
    CHECK(near(v[0], -1) && near(v[1], 1));
    CHECK(near(p.local[3].t[1], 3));
    sampleAnimation(m, 0, 2.25f, p); computeWorld(m, p);         // loops: 0.25 s
    CHECK(near(p.local[1].r[2], std::sin(0.25f * 0.785398f)));

    resetPose(m, p);
    sampleAnimation(m, 0, 1.0f, p, 0.5f, false); computeWorld(m, p); skinV1(m, p, v);
    CHECK(near(v[0], -0.70711f) && near(v[1], 1.70711f));        // half weight from rest = 45 degrees

    Pose a = restPose(m), b = restPose(m), c;
    sampleAnimation(m, 0, 1.0f, b, 1.0f, false);
    blendPoses(a, b, 0.5f, c); computeWorld(m, c); skinV1(m, c, v);
    CHECK(near(v[0], -0.70711f) && near(v[1], 1.70711f));

    const float root[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 100, 0, 0, 1};
    computeWorld(m, a, root);
    CHECK(near(a.worldOf(1)[12], 100) && near(a.worldOf(1)[13], 1));

    if (argc > 1 && std::filesystem::exists(argv[1])) {   // a rigid jointed figure: raise an arm, the hand follows
        GltfModel f;
        if (!loadGltf(argv[1], f, err)) { std::printf("FAIL figure: %s\n", err.c_str()); ++failures; }
        else {
            Pose fp = restPose(f);
            int arm = -1, hand = -1;
            for (size_t i = 0; i < f.nodes.size(); ++i) {
                if (f.nodes[i].name.find("upperarm_L") != std::string::npos) arm = int(i);
                if (f.nodes[i].name.find("hand_L") != std::string::npos) hand = int(i);
            }
            CHECK(arm >= 0 && hand >= 0);
            if (arm >= 0 && hand >= 0) {
                for (int k = 0; k < 16; ++k) CHECK(near(fp.worldOf(hand)[k], f.nodes[size_t(hand)].world[k], 1e-2f));   // matches cgltf
                const float y0 = fp.worldOf(hand)[13];
                const float s = std::sin(1.4f), c = std::cos(1.4f);   // swing the arm forward ~160 degrees about X
                float q[4] = {s, 0, 0, c}, r[4];
                const float* o = fp.local[size_t(arm)].r;   // q * o
                r[0] = q[3] * o[0] + q[0] * o[3] + q[1] * o[2] - q[2] * o[1];
                r[1] = q[3] * o[1] - q[0] * o[2] + q[1] * o[3] + q[2] * o[0];
                r[2] = q[3] * o[2] + q[0] * o[1] - q[1] * o[0] + q[2] * o[3];
                r[3] = q[3] * o[3] - q[0] * o[0] - q[1] * o[1] - q[2] * o[2];
                std::copy(r, r + 4, fp.local[size_t(arm)].r);
                computeWorld(f, fp);
                std::printf("figure: %zu nodes, hand y %.1f -> %.1f mm\n", f.nodes.size(), y0, fp.worldOf(hand)[13]);
                CHECK(fp.worldOf(hand)[13] > y0 + 10);
            }
        }
    }
    std::remove(path.c_str());
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("anim tests passed\n");
    return 0;
}
