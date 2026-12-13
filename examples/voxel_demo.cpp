// Streaming voxel terrain on Polybrick's lattice (cells 1 stud x 1 plate x 1 stud), 300 km from the world origin.
// Sections are generated and meshed on worker threads; studs are instanced on exposed tops near the camera.
// Controls: right mouse + move = look, WASD/QE = fly (shift = fast), left click = dig, F = place a brick-coloured cell.
// Usage: voxel_demo [--frames N] [--screenshot out.ppm] [--radius R]
#include "compat/raylib.hpp"
#include "core/Jobs.hpp"
#include "voxel/Voxel.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>
using namespace foundry::compat;
namespace vx = foundry::voxel;
using foundry::physics::DV3;
using foundry::physics::V3;

namespace {
enum : vx::Material { kGrass = 1, kDirt, kStone, kSand, kWater, kSnow, kBrick };
constexpr uint64_t kSeed = 20261213;
constexpr int64_t kStartX = 1000000, kStartZ = -400000;   // cells: 300 km x, 48 km z from the origin
constexpr int kSea = 30;                                  // plates

int terrainHeight(int64_t x, int64_t z) {   // plates
    const double s = 0.30 / 40.0;           // noise period in cells
    float base = vx::noise::fbm2(kSeed, double(x) * s, double(z) * s, 5);
    float ridges = 1.0f - std::fabs(vx::noise::perlin2(kSeed + 7, double(x) * s * 0.5, double(z) * s * 0.5));
    return int(36 + base * 40 + ridges * ridges * 30);
}

void generate(vx::SectionCoord sc, vx::Section& s) {
    const int64_t y0 = int64_t(sc.y) * s.sy();
    for (int z = 0; z < s.sz(); ++z)
        for (int x = 0; x < s.sx(); ++x) {
            const int64_t wx = sc.x * s.sx() + x, wz = sc.z * s.sz() + z;
            const int h = terrainHeight(wx, wz);
            for (int y = 0; y < s.sy(); ++y) {
                const int64_t wy = y0 + y;
                vx::Material m = vx::kAir;
                if (wy < h) {
                    if (wy < h - 6) m = kStone;
                    else if (h <= kSea + 2) m = kSand;
                    else if (wy < h - 1) m = kDirt;
                    else m = h > 95 ? kSnow : kGrass;
                } else if (wy < kSea) m = kWater;
                if (m != vx::kAir) s.set(x, y, z, m);
            }
        }
}

Mesh toMesh(const vx::VoxelMesh& v) {
    Mesh m{};
    m.vertexCount = int(v.positions.size() / 3); m.triangleCount = m.vertexCount / 3;
    m.vertices = static_cast<float*>(std::malloc(v.positions.size() * 4));
    m.normals = static_cast<float*>(std::malloc(v.normals.size() * 4));
    m.colors = static_cast<unsigned char*>(std::malloc(v.colors.size()));
    std::memcpy(m.vertices, v.positions.data(), v.positions.size() * 4);
    std::memcpy(m.normals, v.normals.data(), v.normals.size() * 4);
    std::memcpy(m.colors, v.colors.data(), v.colors.size());
    UploadMesh(&m, false);
    return m;
}

Matrix translation(DV3 p, DV3 origin) { return MatrixTranslate(float(p.x - origin.x), float(p.y - origin.y), float(p.z - origin.z)); }

struct Section { Mesh mesh{}; DV3 origin; std::vector<uint32_t> tops; std::vector<uint8_t> topColors; };
}

int main(int argc, char** argv) {
    const char* shot = nullptr;
    int maxFrames = -1, radius = 4;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--radius") && i + 1 < argc) radius = std::atoi(argv[++i]);
    }
    const bool automatic = maxFrames > 0;
    InitWindow(1280, 720, "Foundry - voxel terrain");
    SetTargetFPS(60);
    SetClipPlanes(0.05, 2500.0);   // long view distance; rendering is camera-relative (see core/LargeWorld.hpp)

    foundry::jobs::JobSystem js;
    vx::VoxelWorldConfig cfg;   // Polybrick: 64 x 64 stud chunks, sections 64 plates tall
    cfg.minSectionY = 0; cfg.maxSectionY = 2; cfg.viewRadius = radius;
    vx::MaterialTable mats(8);
    auto col = [&](vx::Material m, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) { mats[m].color[0] = r; mats[m].color[1] = g; mats[m].color[2] = b; mats[m].color[3] = a; };
    col(kGrass, 75, 151, 74); col(kDirt, 124, 88, 58); col(kStone, 130, 132, 138); col(kSand, 222, 198, 140);
    col(kWater, 60, 110, 200, 255); col(kSnow, 240, 244, 250); col(kBrick, 200, 40, 40);
    mats[kWater].opaque = false;
    vx::VoxelWorld world(cfg, js, generate, mats);

    const V3 cell = cfg.spec.cell;
    DV3 cam = vx::cellOrigin(cfg.spec, {kStartX, 0, kStartZ});
    cam.y = (terrainHeight(kStartX, kStartZ) + 40) * double(cell.y);
    float yaw = -2.3f, pitch = -0.3f;   // sun behind the camera
    std::map<std::tuple<int64_t, int32_t, int64_t>, Section> sections;
    Mesh stud = GenMeshCylinder(0.09f, 0.064f, 10);   // 4.8 mm x 1.7 mm at toy scale, x37.5
    Material mat = LoadMaterialDefault();
    std::vector<Matrix> studXf, meshXf(1);
    std::vector<Color> studCol;
    SetAmbientLight({160, 180, 210, 255}, {105, 95, 85, 255});
    SetSunLight({-0.45f, -0.8f, -0.35f}, {255, 242, 220, 255}, 2.3f);

    for (int frame = 0; !WindowShouldClose(); ++frame) {
        const float dt = automatic ? 1.0f / 60.0f : GetFrameTime();
        // ---- camera ----
        if (!automatic && IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            Vector2 d = GetMouseDelta();
            yaw += d.x * 0.003f; pitch = std::fmax(-1.5f, std::fmin(1.5f, pitch - d.y * 0.003f));
        }
        V3 fwd{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
        V3 right{std::cos(yaw), 0, -std::sin(yaw)};
        float speed = (IsKeyDown(KEY_LEFT_SHIFT) ? 40.0f : 10.0f) * dt;
        V3 move{};
        if (automatic) move = V3{std::sin(yaw), 0, std::cos(yaw)} * (12.0f * dt);
        if (IsKeyDown(KEY_W)) move += fwd * speed;
        if (IsKeyDown(KEY_S)) move -= fwd * speed;
        if (IsKeyDown(KEY_D)) move -= right * speed;
        if (IsKeyDown(KEY_A)) move += right * speed;
        if (IsKeyDown(KEY_E)) move.y += speed;
        if (IsKeyDown(KEY_Q)) move.y -= speed;
        cam = cam + move;
        if (automatic) {   // hover above the ground
            vx::CellCoord c = vx::cellAt(cfg.spec, cam);
            cam.y = (terrainHeight(c.x, c.z) + 45) * double(cell.y);
        }
        // ---- streaming ----
        world.update(cam);
        for (auto& u : world.takeMeshUpdates()) {
            auto key = std::make_tuple(u.coord.x, u.coord.y, u.coord.z);
            auto it = sections.find(key);
            if (it != sections.end()) { if (it->second.mesh.vaoId) UnloadMesh(it->second.mesh); sections.erase(it); }
            if (!u.mesh || u.mesh->empty()) continue;
            Section& s = sections[key];
            s.mesh = toMesh(*u.mesh);
            s.origin = u.origin;
            s.tops = u.mesh->tops;
        }
        // ---- edit ----
        vx::VoxelHit hit;
        bool aimed = world.raycast(cam, fwd, 60.0, hit);
        if (aimed && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) world.setCell(hit.cell, vx::kAir);
        if (aimed && IsKeyPressed(KEY_F)) world.setCell(hit.before, kBrick);
        if (automatic && frame == 20 && aimed)   // dig a trench in the automated run
            for (int i = -6; i <= 6; ++i)
                for (int d = 0; d < 8; ++d) world.setCell({hit.cell.x + i, hit.cell.y - d, hit.cell.z}, vx::kAir);

        // ---- draw (camera-relative: the render origin is the camera) ----
        const DV3 origin = cam;
        Camera3D c3{{0, 0, 0}, {fwd.x, fwd.y, fwd.z}, {0, 1, 0}, 60, CAMERA_PERSPECTIVE};
        SetShadowBounds({fwd.x * 25, fwd.y * 25 - 5, fwd.z * 25}, 45.0f);
        studXf.clear(); studCol.clear();
        size_t tris = 0;
        BeginDrawing();
        ClearBackground({155, 195, 235, 255});
        BeginMode3D(c3);
        for (auto& [key, s] : sections) {
            meshXf[0] = translation(s.origin, origin);
            DrawMeshInstanced(s.mesh, mat, meshXf.data(), 1);
            tris += size_t(s.mesh.triangleCount);
            // studs on exposed tops within 30 m
            DV3 rel = s.origin - origin;
            const double half = 64 * 0.15;
            if (std::fabs(rel.x + half) > 30 + half || std::fabs(rel.z + half) > 30 + half) continue;
            for (uint32_t t : s.tops) {
                const int x = int(t & 255), z = int((t >> 8) & 255), y = int(t >> 16);
                DV3 p = s.origin + V3{(x + 0.5f) * cell.x, (y + 1) * cell.y, (z + 0.5f) * cell.z};
                DV3 d = p - origin;
                if (d.x * d.x + d.z * d.z > 900) continue;
                vx::Material m = world.getCell(vx::cellAt(cfg.spec, p - V3{0, 0.06f, 0}));
                if (m == kWater || m == vx::kAir) continue;
                studXf.push_back(MatrixTranslate(float(d.x), float(d.y), float(d.z)));
                const uint8_t* mc = mats[m].color;
                studCol.push_back({mc[0], mc[1], mc[2], 255});
            }
        }
        if (!studXf.empty()) DrawMeshInstancedColors(stud, mat, studXf.data(), studCol.data(), int(studXf.size()));
        if (aimed) {
            DV3 hp = vx::cellOrigin(cfg.spec, hit.cell) - origin;
            DrawCubeWires({float(hp.x) + cell.x * 0.5f, float(hp.y) + cell.y * 0.5f, float(hp.z) + cell.z * 0.5f}, cell.x * 1.02f,
                          cell.y * 1.02f, cell.z * 1.02f, BLACK);
        }
        EndMode3D();
        DrawRectangle(8, 8, 520, 72, {0, 0, 0, 150});
        DrawText(TextFormat("%d FPS   %d columns  %d sections  %.1fk tris  %d studs", GetFPS(), int(world.loadedColumns()),
                            int(world.meshedSections()), double(tris) / 1000.0, int(studXf.size())), 16, 14, 18, WHITE);
        DrawText(TextFormat("jobs in flight %d   camera %.1f km, %.1f km from the origin", int(world.jobsInFlight()), cam.x / 1000.0, cam.z / 1000.0), 16, 38, 16, LIGHTGRAY);
        DrawText("RMB look  WASD/QE fly  LMB dig  F place", 16, 58, 14, LIGHTGRAY);
        EndDrawing();
        if (shot && frame == maxFrames - 1) TakeScreenshot(shot);
        if (automatic && frame + 1 >= maxFrames) break;
        // automated runs: let streaming catch up so the screenshot shows the full view distance
        if (automatic && frame < maxFrames - 2) js.waitAll();
    }
    for (auto& [k, s] : sections) UnloadMesh(s.mesh);
    UnloadMesh(stud);
    UnloadMaterial(mat);
    CloseWindow();
    return 0;
}
