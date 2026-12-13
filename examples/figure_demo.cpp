// Model demo: Polybrick's jointed figures (rigid parts on a node hierarchy) walking with procedural posing, next to a
// skinned, animated tail written here as a .gltf (joints, weights, a LINEAR rotation track) and played with
// LoadModelAnimations / UpdateModelAnimation.
// Usage: figure_demo <art/figures/export dir> [--frames N] [--screenshot out.ppm]
#include "compat/raylib.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
using namespace foundry::compat;

namespace {
constexpr float kScale = 0.30f / 8.0f;   // the figures are in mm at real toy size (8 mm studs); Polybrick studs are 0.30 m

std::string base64(const std::vector<uint8_t>& d) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < d.size(); i += 3) {
        uint32_t v = uint32_t(d[i]) << 16 | (i + 1 < d.size() ? uint32_t(d[i + 1]) << 8 : 0) | (i + 2 < d.size() ? d[i + 2] : 0);
        o += T[v >> 18 & 63]; o += T[v >> 12 & 63];
        o += i + 1 < d.size() ? T[v >> 6 & 63] : '='; o += i + 2 < d.size() ? T[v & 63] : '=';
    }
    return o;
}

// A tapered tube 3 m tall on 4 joints (one per metre), skinned with linear weights, plus a 2 s swaying animation.
void writeTail(const std::string& path) {
    constexpr int kSeg = 16, kRings = 25, kJoints = 4;
    std::vector<float> pos, nrm, wts; std::vector<uint16_t> jnt, idx;
    for (int r = 0; r < kRings; ++r) {
        const float y = 3.0f * float(r) / float(kRings - 1), rad = 0.35f - 0.08f * y;
        const float jf = std::min(y, 2.999f); const int j0 = int(jf); const float w1 = jf - float(j0);
        for (int s = 0; s < kSeg; ++s) {
            const float a = 6.2831853f * float(s) / kSeg;
            pos.insert(pos.end(), {std::cos(a) * rad, y, std::sin(a) * rad});
            nrm.insert(nrm.end(), {std::cos(a), 0.0f, std::sin(a)});
            jnt.insert(jnt.end(), {uint16_t(j0), uint16_t(std::min(j0 + 1, kJoints - 1)), 0, 0});
            wts.insert(wts.end(), {1 - w1, w1, 0, 0});
        }
    }
    for (int r = 0; r + 1 < kRings; ++r)
        for (int s = 0; s < kSeg; ++s) {
            uint16_t a = uint16_t(r * kSeg + s), b = uint16_t(r * kSeg + (s + 1) % kSeg), c = uint16_t(a + kSeg), d = uint16_t(b + kSeg);
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    std::vector<float> ibm;
    for (int j = 0; j < kJoints; ++j) ibm.insert(ibm.end(), {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -float(j), 0, 1});
    std::vector<float> times = {0, 0.5f, 1, 1.5f, 2}, rots;
    for (float t : times) { const float ang = 0.35f * std::sin(t * 3.14159265f), s = std::sin(ang * 0.5f), c = std::cos(ang * 0.5f); rots.insert(rots.end(), {0, 0, s, c}); }

    std::vector<uint8_t> buf;
    std::string views;
    auto add = [&](const void* p, size_t n) {
        while (buf.size() % 4) buf.push_back(0);
        views += std::string(views.empty() ? "" : ",") + "{\"buffer\":0,\"byteOffset\":" + std::to_string(buf.size()) + ",\"byteLength\":" + std::to_string(n) + "}";
        buf.insert(buf.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
    };
    add(pos.data(), pos.size() * 4); add(nrm.data(), nrm.size() * 4); add(jnt.data(), jnt.size() * 2);
    add(wts.data(), wts.size() * 4); add(idx.data(), idx.size() * 2); add(ibm.data(), ibm.size() * 4);
    add(times.data(), times.size() * 4); add(rots.data(), rots.size() * 4);
    const std::string nv = std::to_string(pos.size() / 3);
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,4]}],
 "nodes":[{"name":"j0","children":[1]},{"name":"j1","translation":[0,1,0],"children":[2]},{"name":"j2","translation":[0,1,0],"children":[3]},
          {"name":"j3","translation":[0,1,0]},{"name":"tail","mesh":0,"skin":0}],
 "materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0.95,0.55,0.15,1],"metallicFactor":0,"roughnessFactor":0.6}}],
 "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"JOINTS_0":2,"WEIGHTS_0":3},"indices":4,"material":0}]}],
 "skins":[{"joints":[0,1,2,3],"inverseBindMatrices":5}],
 "animations":[{"name":"sway","samplers":[{"input":6,"output":7}],
   "channels":[{"sampler":0,"target":{"node":1,"path":"rotation"}},{"sampler":0,"target":{"node":2,"path":"rotation"}},{"sampler":0,"target":{"node":3,"path":"rotation"}}]}],
 "accessors":[{"bufferView":0,"componentType":5126,"count":)" + nv + R"(,"type":"VEC3","min":[-0.35,0,-0.35],"max":[0.35,3,0.35]},
   {"bufferView":1,"componentType":5126,"count":)" + nv + R"(,"type":"VEC3"},
   {"bufferView":2,"componentType":5123,"count":)" + nv + R"(,"type":"VEC4"},
   {"bufferView":3,"componentType":5126,"count":)" + nv + R"(,"type":"VEC4"},
   {"bufferView":4,"componentType":5123,"count":)" + std::to_string(idx.size()) + R"(,"type":"SCALAR"},
   {"bufferView":5,"componentType":5126,"count":4,"type":"MAT4"},
   {"bufferView":6,"componentType":5126,"count":5,"type":"SCALAR","min":[0],"max":[2]},
   {"bufferView":7,"componentType":5126,"count":5,"type":"VEC4"}],
 "bufferViews":[)" + views + R"(],
 "buffers":[{"byteLength":)" + std::to_string(buf.size()) + R"(,"uri":"data:application/octet-stream;base64,)" + base64(buf) + R"("}]})";
    std::ofstream(path, std::ios::binary) << json;
}

int nodeEndingWith(const Model& m, const char* suffix) {
    const size_t n = std::strlen(suffix);
    for (int i = 0; i < GetModelNodeCount(m); ++i) {
        const char* name = GetModelNodeName(m, i);
        const size_t l = std::strlen(name);
        if (l >= n && !std::strcmp(name + l - n, suffix)) return i;
    }
    return -1;
}

struct Walker {
    Model model{};
    int thigh[2]{-1, -1}, arm[2]{-1, -1}, head = -1;
    Quaternion rest[5]{};
    void init() {
        thigh[0] = nodeEndingWith(model, "_thigh_L"); thigh[1] = nodeEndingWith(model, "_thigh_R");
        arm[0] = nodeEndingWith(model, "_upperarm_L"); arm[1] = nodeEndingWith(model, "_upperarm_R");
        if (arm[0] < 0) { arm[0] = nodeEndingWith(model, "_arm_L"); arm[1] = nodeEndingWith(model, "_arm_R"); }
        head = nodeEndingWith(model, "_head");
        const int ids[5] = {thigh[0], thigh[1], arm[0], arm[1], head};
        for (int k = 0; k < 5; ++k) rest[k] = GetModelNodeLocal(model, ids[k]).rotation;
    }
    void pose(float t) {
        const float swing = 0.55f * std::sin(t * 4.0f);
        const int ids[5] = {thigh[0], thigh[1], arm[0], arm[1], head};
        const float ang[5] = {swing, -swing, -0.8f * swing, 0.8f * swing, 0.25f * std::sin(t * 1.3f)};
        const Vector3 axis[5] = {{1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        for (int k = 0; k < 5; ++k)
            if (ids[k] >= 0) SetModelNodeRotation(model, ids[k], QuaternionMultiply(QuaternionFromAxisAngle(axis[k], ang[k]), rest[k]));
    }
};
}

int main(int argc, char** argv) {
    const char* dir = nullptr; const char* shot = nullptr;
    int maxFrames = -1;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else dir = argv[i];
    }
    InitWindow(1280, 720, "Foundry - models and animation");
    SetTargetFPS(60);
    SetShadowBounds({0, 1, 0}, 6.0f);
    SetSunLight({-0.5f, -0.8f, -0.35f}, {255, 244, 226, 255}, 2.4f);

    std::vector<Walker> walkers;
    const char* files[3] = {"A_jointed.glb", "B_chunky.glb", "C_slim.glb"};
    for (int k = 0; dir && k < 3; ++k) {
        Walker w; w.model = LoadModel((std::filesystem::path(dir) / files[k]).string().c_str());
        if (!IsModelValid(w.model)) continue;
        w.model.transform = MatrixScale(kScale, kScale, kScale);
        w.init();
        walkers.push_back(w);
        BoundingBox b = GetModelBoundingBox(w.model);
        std::printf("%s: %d meshes, %d nodes, %.2f m tall\n", files[k], w.model.meshCount, GetModelNodeCount(w.model), b.max.y - b.min.y);
    }

    const std::string tailPath = (std::filesystem::temp_directory_path() / "foundry_tail.gltf").string();
    writeTail(tailPath);
    Model tail = LoadModel(tailPath.c_str());
    tail.transform = MatrixMultiply(MatrixScale(0.6f, 0.6f, 0.6f), MatrixTranslate(3.0f, 0, -0.5f));
    int animCount = 0;
    ModelAnimation* anims = LoadModelAnimations(tailPath.c_str(), &animCount);
    std::printf("tail: %d meshes, %d animation(s), valid %d\n", tail.meshCount, animCount, anims ? int(IsModelAnimationValid(tail, anims[0])) : 0);
    const int hand = walkers.empty() ? -1 : nodeEndingWith(walkers[0].model, "_hand_R");

    Camera3D cam{{0, 2.2f, 6.5f}, {0, 1.0f, 0}, {0, 1, 0}, 45, CAMERA_PERSPECTIVE};
    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        const float t = maxFrames > 0 ? float(frame) / 60.0f + 0.4f : float(GetTime());
        for (Walker& w : walkers) w.pose(t);
        if (anims) UpdateModelAnimation(tail, anims[0], frame);

        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);
        BeginDrawing();
        ClearBackground({30, 34, 44, 255});
        BeginMode3D(cam);
        DrawPlane({0, 0, 0}, {14, 14}, {120, 140, 120, 255});
        for (size_t k = 0; k < walkers.size(); ++k) {
            const float x = (float(k) - 1.0f) * 1.6f;
            DrawModelEx(walkers[k].model, {x, 0, 0}, {0, 1, 0}, 20.0f * std::sin(t * 0.5f + float(k)), {1, 1, 1}, WHITE);
        }
        if (hand >= 0) {   // a marker riding on figure A's right hand
            Matrix h = MatrixMultiply(GetModelNodeMatrix(walkers[0].model, hand), walkers[0].model.transform);
            const float a = 20.0f * std::sin(t * 0.5f) * 3.14159265f / 180.0f;
            Vector3 p = Vector3Transform({h.m12, h.m13, h.m14}, MatrixMultiply(MatrixRotateY(a), MatrixTranslate(-1.6f, 0, 0)));
            DrawSphere(p, 0.06f, {255, 220, 60, 255});
        }
        DrawModel(tail, {0, 0, 0}, 1.0f, WHITE);
        DrawBoundingBox(GetModelBoundingBox(tail), {255, 255, 255, 90});
        EndMode3D();
        DrawText("models: hierarchy posing + skinned animation", 16, 16, 20, RAYWHITE);
        EndDrawing();
        ++frame;
    }
    UnloadModelAnimations(anims, animCount);
    UnloadModel(tail);
    for (Walker& w : walkers) UnloadModel(w.model);
    std::remove(tailPath.c_str());
    CloseWindow();
    std::printf("ok: %d frames\n", frame);
    return 0;
}
