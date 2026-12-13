// Opens any model Foundry can load (.blend, .glb, .gltf, .obj) and shows it lit, framed and animated.
//   model_viewer <file>[#Part] [--anim N] [--scale S] [--frames N] [--screenshot out.png]
// .blend files go through Blender (see engine/scene/BlendImport.hpp); the first open exports and caches, later opens are
// instant until the .blend changes. Mouse: left-drag orbits, wheel zooms. Keys: Space pauses, Tab cycles animations,
// R reloads the file (pick up a re-saved .blend without restarting).
#include "compat/raylib.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace foundry::compat;

int main(int argc, char** argv) {
    std::string file;
    int maxFrames = -1, animIndex = 0;
    float scale = 1.0f;
    const char* shot = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--anim") && i + 1 < argc) animIndex = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--scale") && i + 1 < argc) scale = float(std::atof(argv[++i]));
        else file = argv[i];
    }
    if (file.empty()) { std::printf("usage: model_viewer <file.blend[#Part] | .glb | .gltf | .obj> [--anim N] [--scale S] [--frames N] [--screenshot out.png]\n"); return 2; }

    InitWindow(1280, 720, "Foundry - model viewer");
    SetTargetFPS(60);
    SetSunLight({-0.5f, -0.8f, -0.35f}, {255, 245, 230, 255}, 2.4f);
    SetAmbientLight({110, 130, 170, 255}, {50, 45, 40, 255});
    SetSky(true, {70, 110, 180, 255}, {175, 190, 210, 255}, {60, 58, 55, 255});

    Model model{};
    ModelAnimation* anims = nullptr;
    int animCount = 0;
    Vector3 center{0, 0, 0};
    float radius = 1.0f;
    auto load = [&]() {
        if (anims) UnloadModelAnimations(anims, animCount);
        if (IsModelValid(model)) UnloadModel(model);
        anims = nullptr; animCount = 0;
        model = LoadModel(file.c_str());
        if (!IsModelValid(model)) return false;
        model.transform = MatrixScale(scale, scale, scale);
        anims = LoadModelAnimations(file.c_str(), &animCount);
        BoundingBox b = GetModelBoundingBox(model);
        center = Vector3Scale(Vector3Add(b.min, b.max), 0.5f);
        radius = std::max(0.01f, Vector3Length(Vector3Subtract(b.max, b.min)) * 0.5f);
        SetShadowBounds(center, radius * 2.5f);
        std::printf("%s: %d meshes, %d materials, %d animations, size %.3f x %.3f x %.3f\n", file.c_str(), model.meshCount,
                    model.materialCount, animCount, b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z);
        return true;
    };
    if (!load()) { std::printf("could not load %s\n", file.c_str()); CloseWindow(); return 1; }

    float yaw = 0.7f, pitch = 0.35f, dist = 2.6f, t = 0;
    bool paused = false;
    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        const float dt = maxFrames > 0 ? 1.0f / 60.0f : GetFrameTime();
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { Vector2 d = GetMouseDelta(); yaw -= d.x * 0.008f; pitch = std::clamp(pitch + d.y * 0.008f, -1.4f, 1.4f); }
        dist = std::clamp(dist * (1.0f - GetMouseWheelMove() * 0.1f), 0.3f, 50.0f);
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_TAB) && animCount > 0) { animIndex = (animIndex + 1) % animCount; t = 0; }
        if (IsKeyPressed(KEY_R)) load();
        if (!paused) t += dt;
        if (animCount > 0) UpdateModelAnimationTime(model, anims[animIndex % animCount], t);

        const float r = radius * dist;
        Camera3D cam{{center.x + std::cos(pitch) * std::sin(yaw) * r, center.y + std::sin(pitch) * r, center.z + std::cos(pitch) * std::cos(yaw) * r},
                     center, {0, 1, 0}, 45.0f, CAMERA_PERSPECTIVE};
        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);
        BeginDrawing();
        ClearBackground({30, 34, 42, 255});
        BeginMode3D(cam);
        DrawModel(model, {0, 0, 0}, 1.0f, WHITE);
        DrawGrid(20, radius * 0.25f);
        EndMode3D();
        DrawText(file.c_str(), 12, 12, 20, RAYWHITE);
        if (animCount > 0) DrawText(TextFormat("animation %d/%d: %s  (Tab: next, Space: pause)", animIndex % animCount + 1, animCount, anims[animIndex % animCount].name), 12, 38, 18, RAYWHITE);
        DrawText("drag: orbit   wheel: zoom   R: reload", 12, GetScreenHeight() - 28, 18, LIGHTGRAY);
        EndDrawing();
        ++frame;
    }
    if (anims) UnloadModelAnimations(anims, animCount);
    UnloadModel(model);
    CloseWindow();
    return 0;
}
