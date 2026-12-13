// Jolt physics + instanced rendering with Polybrick's brick kit: a staggered brick wall, a hinged see-saw and a
// ball that knocks the wall down (SPACE fires another, R resets).
// Usage: brick_physics <art/bricks/export dir> [--frames N] [--screenshot out.ppm] [--shot-frame N]
#include "compat/raylib.hpp"
#include "physics/JoltWorld.hpp"
#include "scene/Gltf.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace foundry::compat;
namespace ph = foundry::physics;

namespace {
constexpr float kScale = 0.30f / 0.008f;   // kit (8 mm studs) -> Polybrick lattice (0.30 m studs)
constexpr float kStud = 0.30f, kBrickH = 0.36f;

bool loadPart(const char* dir, const char* name, Mesh& out) {
    foundry::scene::ObjMesh o; std::string err;
    foundry::scene::GltfModel model;
    if (foundry::scene::loadGltf(std::string(dir) + "/glb/" + name + ".glb", model, err)) foundry::scene::flattenGltf(model, o, 0.001f);
    else if (!foundry::scene::loadMeshFile(std::string(dir) + "/obj/" + name + ".obj", o, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return false; }
    out = Mesh{};
    out.vertexCount = int(o.positions.size() / 3); out.triangleCount = out.vertexCount / 3;
    out.vertices = static_cast<float*>(std::malloc(o.positions.size() * 4));
    out.normals = static_cast<float*>(std::malloc(o.normals.size() * 4));
    for (size_t i = 0; i < o.positions.size(); ++i) out.vertices[i] = o.positions[i] * kScale;
    std::memcpy(out.normals, o.normals.data(), o.normals.size() * 4);
    UploadMesh(&out, false);
    return true;
}

// Rigid transform -> raylib matrix, relative to a render origin (camera-relative: doubles stay exact far away).
Matrix toMatrix(ph::DV3 p, ph::Quat q, ph::DV3 origin) {
    ph::V3 x = q.rotate({1, 0, 0}), y = q.rotate({0, 1, 0}), z = q.rotate({0, 0, 1});
    Matrix m{};
    m.m0 = x.x; m.m1 = x.y; m.m2 = x.z;
    m.m4 = y.x; m.m5 = y.y; m.m6 = y.z;
    m.m8 = z.x; m.m9 = z.y; m.m10 = z.z;
    m.m12 = float(p.x - origin.x); m.m13 = float(p.y - origin.y); m.m14 = float(p.z - origin.z); m.m15 = 1;
    return m;
}

struct Brick { ph::BodyId body; int part; Color color; };
}

int main(int argc, char** argv) {
    const char* dir = nullptr; const char* shot = nullptr;
    int maxFrames = -1, shotFrame = -1;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--shot-frame") && i + 1 < argc) shotFrame = std::atoi(argv[++i]);
        else dir = argv[i];
    }
    if (!dir) { std::fprintf(stderr, "usage: brick_physics <art/bricks/export dir> [--frames N] [--screenshot out.ppm]\n"); return 1; }

    InitWindow(1280, 720, "Foundry - Jolt bricks");
    SetTargetFPS(60);
    const char* partNames[] = {"brick_2x4", "brick_2x2", "plate_2x8"};
    Mesh parts[3];
    for (int i = 0; i < 3; ++i) if (!loadPart(dir, partNames[i], parts[i])) { CloseWindow(); return 1; }

    // Far from the world origin on purpose: physics in doubles, rendering relative to `origin`.
    const ph::DV3 origin{250000.0, 0.0, -180000.0};
    ph::JoltWorld* world = nullptr;
    std::vector<Brick> bricks;
    ph::BodyId ball = ph::kNoBody;
    ph::ShapeId brick24 = 0, brick22 = 0, plank = 0, ballShape = 0;

    auto reset = [&] {
        delete world;
        world = new ph::JoltWorld();
        ph::JoltWorld& w = *world;
        bricks.clear();
        // collision: a box for the brick body (studs ignored), origin at the bottom like the mesh
        ph::ShapeId b24 = w.createBox({kStud - 0.003f, kBrickH * 0.5f, 2 * kStud - 0.003f}, 600.0f);
        brick24 = w.createCompound({{b24, {0, kBrickH * 0.5f, 0}, {}}});
        ph::ShapeId b22 = w.createBox({kStud - 0.003f, kBrickH * 0.5f, kStud - 0.003f}, 600.0f);
        brick22 = w.createCompound({{b22, {0, kBrickH * 0.5f, 0}, {}}});
        ph::ShapeId p28 = w.createBox({kStud - 0.003f, 0.06f, 4 * kStud - 0.003f}, 600.0f, 0.01f);
        plank = w.createCompound({{p28, {0, 0.06f, 0}, {}}});
        w.releaseShape(b24); w.releaseShape(b22); w.releaseShape(p28);
        ballShape = w.createSphere(0.35f, 3000.0f);

        ph::JoltBodyDesc g; g.shape = w.createBox({60, 0.5f, 60}); g.motion = ph::Motion::Static; g.layer = 0;
        g.position = origin + ph::V3{0, -0.5f, 0};
        w.addBody(g);
        w.releaseShape(g.shape);

        const Color palette[] = {{200, 40, 40, 255}, {240, 200, 40, 255}, {40, 90, 200, 255}, {240, 240, 240, 255}, {40, 150, 70, 255}};
        // wall: 2x4 bricks turned along X, running bond
        const ph::Quat along = ph::Quat::axisAngle({0, 1, 0}, 1.5707963f);
        for (int row = 0; row < 10; ++row) {
            const float shift = (row & 1) ? 2 * kStud : 0;
            for (int i = 0; i < 7; ++i) {
                ph::JoltBodyDesc d; d.shape = brick24; d.rotation = along; d.friction = 0.7f;
                d.position = origin + ph::V3{-7 * kStud * 2 + kStud * 2 + i * 4 * kStud + shift, row * kBrickH, 0};
                d.allowSleep = true;
                bricks.push_back({w.addBody(d, false), 0, palette[(row + i) % 5]});
            }
        }
        // see-saw: a plank on a hinge, a 2x2 brick waiting on one end
        ph::JoltBodyDesc pv; pv.shape = brick22; pv.motion = ph::Motion::Static; pv.position = origin + ph::V3{6, 0, -3};
        ph::BodyId pivot = w.addBody(pv);
        bricks.push_back({pivot, 1, {60, 60, 60, 255}});
        ph::JoltBodyDesc pl; pl.shape = plank; pl.rotation = along; pl.position = origin + ph::V3{6, kBrickH + 0.01f, -3};
        ph::BodyId board = w.addBody(pl);
        bricks.push_back({board, 2, {230, 120, 30, 255}});
        w.addHinge(pivot, board, origin + ph::V3{6, kBrickH + 0.01f, -3}, {0, 0, 1}, -0.45f, 0.45f);
        for (int k = 0; k < 3; ++k) {
            ph::JoltBodyDesc d; d.shape = brick22; d.position = origin + ph::V3{5.1f, kBrickH + 0.13f + k * kBrickH, -3};
            bricks.push_back({w.addBody(d), 1, palette[k]});
        }
        ball = ph::kNoBody;
    };
    auto fire = [&](ph::V3 from, ph::V3 vel) {
        ph::JoltBodyDesc d; d.shape = ballShape; d.position = origin + from; d.linearVelocity = vel; d.continuous = true; d.restitution = 0.2f;
        ball = world->addBody(d);
    };
    reset();

    Material mat = LoadMaterialDefault();
    Camera3D cam{{9, 4.5f, -8}, {0, 1.4f, 1.5f}, {0, 1, 0}, 50, CAMERA_PERSPECTIVE};
    SetSunLight({-0.5f, -0.8f, 0.35f}, {255, 244, 225, 255}, 2.4f);
    SetAmbientLight({120, 140, 170, 255}, {70, 60, 50, 255});
    SetShadowBounds({0, 1, 2}, 9.0f);
    std::vector<Matrix> xf[3];
    std::vector<Color> col[3];
    for (int frame = 0; !WindowShouldClose(); ++frame) {
        if (IsKeyPressed(KEY_R)) reset();
        if (frame == 45 || IsKeyPressed(KEY_SPACE)) fire({1.0f, 1.6f, -6}, {-1.5f, 1.2f, 17});
        if (frame == 150) world->addImpulse(bricks.back().body, {0, -400, 0});   // nudge the see-saw stack
        world->step(1.0f / 60.0f);

        for (auto& v : xf) v.clear();
        for (auto& v : col) v.clear();
        for (const Brick& b : bricks) {
            xf[b.part].push_back(toMatrix(world->position(b.body), world->rotation(b.body), origin));
            col[b.part].push_back(b.color);
        }
        BeginDrawing();
        ClearBackground({150, 190, 230, 255});
        BeginMode3D(cam);
        DrawPlane({0, 0, 0}, {40, 40}, {70, 120, 60, 255});
        for (int p = 0; p < 3; ++p) if (!xf[p].empty()) DrawMeshInstancedColors(parts[p], mat, xf[p].data(), col[p].data(), int(xf[p].size()));
        if (ball != ph::kNoBody) {
            ph::DV3 bp = world->position(ball);
            DrawSphere({float(bp.x - origin.x), float(bp.y - origin.y), float(bp.z - origin.z)}, 0.35f, {50, 50, 60, 255});
        }
        EndMode3D();
        DrawRectangle(8, 8, 380, 50, {0, 0, 0, 150});
        DrawText(TextFormat("%d FPS  %d bodies (Jolt)", GetFPS(), int(world->bodyCount())), 16, 14, 20, WHITE);
        DrawText("SPACE fire   R reset   (250 km from the origin)", 16, 38, 14, LIGHTGRAY);
        EndDrawing();
        if (shot && frame == (shotFrame >= 0 ? shotFrame : maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);
        if (maxFrames > 0 && frame + 1 >= maxFrames) break;
    }
    delete world;
    for (Mesh& m : parts) UnloadMesh(m);
    UnloadMaterial(mat);
    CloseWindow();
    return 0;
}
