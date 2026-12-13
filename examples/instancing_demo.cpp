// Instanced lit meshes: the left field is one DrawMeshInstanced call per mesh (GPU-transformed), the right field is
// the same transforms through the CPU-transformed lit path. Both halves should look the same.
//   instancing_demo.exe [--frames N] [--screenshot out.ppm] [--count N]
#include "compat/raylib.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace foundry::compat;

int main(int argc, char** argv) {
    int maxFrames = -1, side = 12;
    const char* shot = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--count") && i + 1 < argc) side = std::atoi(argv[++i]);
    }
    InitWindow(1280, 720, "Foundry - instanced meshes");
    SetTargetFPS(60);
    SetShadowBounds({0, 0, 0}, 18.0f);
    SetSunLight({-0.6f, -0.8f, -0.35f}, {255, 242, 220, 255}, 2.2f);

    Mesh sphere = GenMeshSphere(0.35f, 16, 24);
    Mesh cube = GenMeshCube(0.5f, 0.5f, 0.5f);
    UploadMesh(&sphere, false);
    UploadMesh(&cube, false);
    Mesh sphereCpu = sphere; sphereCpu.vaoId = 0;   // same data, not resident: CPU-transformed every draw
    Mesh cubeCpu = cube; cubeCpu.vaoId = 0;
    Material red = LoadMaterialDefault(); red.maps[MATERIAL_MAP_ALBEDO].color = {220, 90, 70, 255};
    Material blue = LoadMaterialDefault(); blue.maps[MATERIAL_MAP_ALBEDO].color = {90, 140, 230, 255};

    Camera3D camera{{0, 9, 16}, {0, 0, 0}, {0, 1, 0}, 50.0f, CAMERA_PERSPECTIVE};
    std::vector<Matrix> spheres, cubes;
    double gpuUs = 0, cpuUs = 0; int timed = 0;
    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        const float t = (maxFrames > 0) ? float(frame) * 0.05f : float(GetTime());
        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);

        // One field of side x side objects; mirrored to x < 0 (GPU) and x > 0 (CPU).
        spheres.clear(); cubes.clear();
        const float step = 6.5f / float(side);
        for (int z = 0; z < side; ++z)
            for (int x = 0; x < side; ++x) {
                const float px = 0.6f + (float(x) + 0.5f) * step, pz = -3.25f + (float(z) + 0.5f) * step;
                const float h = 0.45f + 0.25f * std::sin(t + float(x + z) * 0.6f);
                if ((x + z) % 2 == 0)   // squashed spheres: a non-uniform scale tests the normal matrix
                    spheres.push_back(MatrixMultiply(MatrixScale(1.0f, 0.6f, 1.0f), MatrixTranslate(px, h, pz)));
                else
                    cubes.push_back(MatrixMultiply(MatrixMultiply(MatrixScale(0.8f, 1.4f, 0.8f), MatrixRotateY(t + float(x) * 0.3f)),
                                                   MatrixTranslate(px, h, pz)));
            }
        auto mirrored = [](std::vector<Matrix> v) { for (Matrix& m : v) m.m12 = -m.m12; return v; };

        BeginDrawing();
        ClearBackground({22, 26, 36, 255});
        BeginMode3D(camera);
        DrawPlane({0, 0, 0}, {20, 12}, {150, 150, 155, 255});
        DrawCube({0, 0.5f, 0}, 0.08f, 1.0f, 8.0f, {240, 200, 60, 255});   // divider

        auto t0 = std::chrono::steady_clock::now();
        const std::vector<Matrix> sl = mirrored(spheres), cl = mirrored(cubes);
        DrawMeshInstanced(sphere, red, sl.data(), int(sl.size()));
        DrawMeshInstanced(cube, blue, cl.data(), int(cl.size()));
        auto t1 = std::chrono::steady_clock::now();
        for (const Matrix& m : spheres) DrawMesh(sphereCpu, red, m);
        for (const Matrix& m : cubes) DrawMesh(cubeCpu, blue, m);
        auto t2 = std::chrono::steady_clock::now();
        gpuUs += std::chrono::duration<double, std::micro>(t1 - t0).count();
        cpuUs += std::chrono::duration<double, std::micro>(t2 - t1).count();
        ++timed;
        EndMode3D();
        DrawText("GPU instanced", 40, 30, 24, RAYWHITE);
        DrawText("CPU transformed", 1280 - 240, 30, 24, RAYWHITE);
        EndDrawing();
        ++frame;
    }
    std::printf("%d objects per side: submit %.1f us instanced vs %.1f us CPU-transformed per frame\n",
                side * side, gpuUs / timed, cpuUs / timed);
    UnloadMaterial(red); UnloadMaterial(blue);
    UnloadMesh(sphere); UnloadMesh(cube);
    CloseWindow();
    return 0;
}
