// Instanced rendering demo: a brick city built from Polybrick's brick kit, drawn with one DrawMeshInstanced call per
// part type. Usage: brick_demo <art/bricks/export dir> [--grid N] [--frames N] [--screenshot out.ppm]
#include "compat/raylib.hpp"
#include "scene/Gltf.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace foundry::compat;

namespace {
// The kit is modelled at real-world scale (8 mm studs); Polybrick's lattice uses 0.30 m studs.
constexpr float kScale = 0.30f / 0.008f;
constexpr float kStud = 0.30f, kBrickH = 0.36f, kPlateH = 0.12f;

Mesh toMesh(const foundry::scene::ObjMesh& o) {
    Mesh m{};
    m.vertexCount = int(o.positions.size() / 3); m.triangleCount = m.vertexCount / 3;
    m.vertices = static_cast<float*>(std::malloc(o.positions.size() * 4));
    m.normals = static_cast<float*>(std::malloc(o.normals.size() * 4));
    for (size_t i = 0; i < o.positions.size(); ++i) m.vertices[i] = o.positions[i] * kScale;
    std::memcpy(m.normals, o.normals.data(), o.normals.size() * 4);
    UploadMesh(&m, false);
    return m;
}

uint32_t rng = 12345u;
uint32_t rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
}

int main(int argc, char** argv) {
    const char* dir = nullptr; const char* shot = nullptr;
    int grid = 48, maxFrames = -1;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--grid") && i + 1 < argc) grid = std::atoi(argv[++i]);
        else dir = argv[i];
    }
    if (!dir) { std::fprintf(stderr, "usage: brick_demo <art/bricks/export dir> [--grid N] [--frames N] [--screenshot out.ppm]\n"); return 1; }

    InitWindow(1280, 720, "Foundry - instanced bricks");
    SetTargetFPS(60);
    struct Part { const char* file; int w, d; float h; Mesh mesh; std::vector<Matrix> xf; std::vector<Color> col; };
    Part parts[] = {{"brick_2x4", 2, 4, kBrickH, {}, {}, {}}, {"brick_2x2", 2, 2, kBrickH, {}, {}, {}},
                    {"brick_1x2", 1, 2, kBrickH, {}, {}, {}}, {"plate_2x4", 2, 4, kPlateH, {}, {}, {}},
                    {"slope_2x2", 2, 2, kBrickH, {}, {}, {}}, {"tile_2x2", 2, 2, kPlateH, {}, {}, {}}};
    for (Part& p : parts) {
        foundry::scene::ObjMesh o; std::string err;
        std::string path = std::string(dir) + "/glb/" + p.file + ".glb";
        foundry::scene::GltfModel model;
        if (foundry::scene::loadGltf(path, model, err)) foundry::scene::flattenGltf(model, o, 0.001f);   // kit .glb is in mm
        else {
            path = std::string(dir) + "/obj/" + p.file + ".obj";                                         // .obj is in metres
            if (!foundry::scene::loadMeshFile(path, o, err)) { std::fprintf(stderr, "%s\n", err.c_str()); CloseWindow(); return 1; }
        }
        p.mesh = toMesh(o);
        std::printf("%-10s %6zu tris  (%s)\n", p.file, o.triangleCount(), path.c_str());
    }

    // A city of brick towers on a grid of 4x4-stud lots.
    const Color palette[] = {{200, 40, 40, 255}, {240, 200, 40, 255}, {40, 90, 200, 255}, {240, 240, 240, 255},
                             {60, 60, 60, 255}, {40, 150, 70, 255}, {230, 120, 30, 255}, {150, 110, 80, 255}};
    const float lot = 5 * kStud, half = grid * lot * 0.5f;
    for (int gx = 0; gx < grid; ++gx)
        for (int gz = 0; gz < grid; ++gz) {
            const float x0 = gx * lot - half, z0 = gz * lot - half;
            const float dist = std::sqrt(x0 * x0 + z0 * z0) / half;
            const int floors = 1 + int((rnd() % 12) * std::max(0.1f, 1.0f - dist));
            Color c = palette[rnd() % 8];
            float y = 0;
            parts[3].xf.push_back(MatrixTranslate(x0 + kStud, y, z0 + 2 * kStud)); parts[3].col.push_back({90, 90, 90, 255});
            parts[3].xf.push_back(MatrixTranslate(x0 + 3 * kStud, y, z0 + 2 * kStud)); parts[3].col.push_back({90, 90, 90, 255});
            y += kPlateH;
            for (int f = 0; f < floors; ++f, y += kBrickH) {
                const bool turn = f & 1;
                Matrix r = turn ? MatrixRotateY(PI / 2) : MatrixIdentity();
                for (int k = 0; k < 2; ++k) {
                    Vector3 p = turn ? Vector3{x0 + 2 * kStud, y, z0 + (k ? 3 : 1) * kStud} : Vector3{x0 + (k ? 3 : 1) * kStud, y, z0 + 2 * kStud};
                    parts[0].xf.push_back(MatrixMultiply(r, MatrixTranslate(p.x, p.y, p.z)));
                    parts[0].col.push_back((rnd() % 7) ? c : palette[rnd() % 8]);
                }
            }
            Part& roof = parts[4 + rnd() % 2];
            for (int k = 0; k < 4; ++k) {
                roof.xf.push_back(MatrixMultiply(MatrixRotateY(float(k) * PI / 2), MatrixTranslate(x0 + (k & 1 ? 3 : 1) * kStud, y, z0 + (k & 2 ? 3 : 1) * kStud)));
                roof.col.push_back(c);
            }
        }
    size_t total = 0;
    for (Part& p : parts) total += p.xf.size();
    std::printf("%zu bricks in %zu instanced draws\n", total, sizeof parts / sizeof parts[0]);

    Material mat = LoadMaterialDefault();
    Camera3D cam{{half * 0.9f, half * 0.55f, half * 0.9f}, {0, 0, 0}, {0, 1, 0}, 50, CAMERA_PERSPECTIVE};
    SetSunLight({-0.55f, -0.75f, -0.35f}, {255, 244, 225, 255}, 2.4f);
    SetAmbientLight({120, 140, 170, 255}, {70, 60, 50, 255});
    SetShadowBounds({0, 0, 0}, half * 1.2f);
    float angle = 0.7f;
    for (int frame = 0; !WindowShouldClose(); ++frame) {
        angle += GetFrameTime() * 0.1f;
        const float r = half * 1.25f;
        cam.position = {std::cos(angle) * r, half * 0.6f, std::sin(angle) * r};
        BeginDrawing();
        ClearBackground({150, 190, 230, 255});
        BeginMode3D(cam);
        DrawPlane({0, -0.001f, 0}, {half * 2.4f, half * 2.4f}, {70, 120, 60, 255});
        for (Part& p : parts)
            if (!p.xf.empty()) DrawMeshInstancedColors(p.mesh, mat, p.xf.data(), p.col.data(), int(p.xf.size()));
        EndMode3D();
        RenderStats st = GetRenderStats();
        DrawRectangle(8, 8, 330, 70, {0, 0, 0, 150});
        DrawText(TextFormat("%d FPS", GetFPS()), 16, 14, 20, WHITE);
        DrawText(TextFormat("%u bricks  %u draw commands", st.instances, st.commands), 16, 38, 16, WHITE);
        DrawText("one DrawMeshInstanced per part type", 16, 58, 14, LIGHTGRAY);
        EndDrawing();
        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);
        if (maxFrames > 0 && frame + 1 >= maxFrames) break;
    }
    for (Part& p : parts) UnloadMesh(p.mesh);
    UnloadMaterial(mat);
    CloseWindow();
    return 0;
}
