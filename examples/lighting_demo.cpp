// Lighting v2 showcase: procedural sky, height fog, 4 shadow cascades over a 150 m field, a PBR material chart
// (roughness x metallic), emissive blocks, a water pool, and 300 clustered point lights.
//   lighting_demo.exe [--frames N] [--screenshot out.png] [--cascades N] [--lights N] [--no-sky] [--night] [--view 0|1|2]
#include "compat/raylib.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace foundry::compat;

int main(int argc, char** argv) {
    int maxFrames = -1, cascades = 4, nLights = 300, view = 0;
    bool sky = true, night = false;
    const char* shot = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--cascades") && i + 1 < argc) cascades = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--lights") && i + 1 < argc) nLights = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--no-sky")) sky = false;
        else if (!std::strcmp(argv[i], "--night")) night = true;
        else if (!std::strcmp(argv[i], "--view") && i + 1 < argc) view = std::atoi(argv[++i]);
    }

    InitWindow(1280, 720, "Foundry - lighting");
    SetTargetFPS(60);
    if (night) {
        SetSunLight({-0.3f, -1.0f, -0.5f}, {120, 140, 200, 255}, 0.15f);
        SetAmbientLight({18, 22, 40, 255}, {8, 8, 10, 255});
        SetSky(sky, {6, 10, 26, 255}, {30, 36, 60, 255}, {10, 10, 12, 255});
    } else {
        SetSunLight({-0.55f, -0.6f, -0.58f}, {255, 240, 215, 255}, 2.6f);
        SetAmbientLight({95, 120, 165, 255}, {50, 44, 38, 255});
        SetSky(sky, {60, 110, 200, 255}, {185, 205, 230, 255}, {80, 75, 70, 255});
    }
    SetFog(0.006f, 25.0f, 0.85f, 0.04f);
    SetShadowCascades(cascades, 160.0f);
    SetDefaultMaterialPBR(0.65f, 0.0f);

    Mesh cube = GenMeshCube(1, 1, 1);
    Mesh sphere = GenMeshSphere(0.45f, 24, 32);
    Material plain = LoadMaterialDefault();

    // material chart: 6 roughness steps x 2 metallic rows
    Material chart[2][6];
    for (int m = 0; m < 2; ++m)
        for (int r = 0; r < 6; ++r) {
            chart[m][r] = LoadMaterialDefault();
            chart[m][r].maps[MATERIAL_MAP_ALBEDO].color = m ? Color{230, 190, 120, 255} : Color{200, 40, 40, 255};
            SetMaterialPBR(&chart[m][r], 0.05f + 0.19f * float(r), float(m), 0.0f);
        }
    Material glow = LoadMaterialDefault();
    SetMaterialPBR(&glow, 0.4f, 0.0f, 3.0f);

    // a field of pillars receding into the fog (instanced)
    std::vector<Matrix> pillars;
    std::vector<Color> pillarCol;
    for (int z = 0; z < 36; ++z)
        for (int x = -6; x <= 6; ++x) {
            if (x == 0 || x == 1 || x == -1) continue;   // a lane down the middle
            float h = 1.5f + float((x * 7 + z * 13) % 5) * 0.9f;
            float px = float(x) * 4.0f, pz = -8.0f - float(z) * 4.5f;
            pillars.push_back(MatrixMultiply(MatrixScale(1.2f, h, 1.2f), MatrixTranslate(px, h * 0.5f, pz)));
            unsigned char g = (unsigned char)(150 + (x * 31 + z * 17) % 80);
            pillarCol.push_back({g, (unsigned char)(g - 10), (unsigned char)(g - 25), 255});
        }

    Camera3D camera{{0, 6, 18}, {0, 2, -20}, {0, 1, 0}, 60.0f, CAMERA_PERSPECTIVE};
    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        float t = (maxFrames > 0) ? float(frame) / 60.0f : float(GetTime());
        camera.position = {std::sin(t * 0.1f) * 6.0f, 6.0f, 18.0f};
        if (view == 1) { camera.position = {2.0f, 3.2f, 13.0f}; camera.target = {5.0f, 0.5f, 5.0f}; }      // pool + chart
        if (view == 2) { camera.position = {0.0f, 2.5f, 2.0f}; camera.target = {0.0f, 0.5f, -40.0f}; }    // down the lane
        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);

        BeginDrawing();
        ClearBackground({22, 26, 36, 255});
        // point lights hovering over the pillar field
        for (int i = 0; i < nLights; ++i) {
            float a = float(i) * 2.399f;
            float px = std::sin(a * 3.1f) * 24.0f, pz = -6.0f - float(i % 60) * 2.6f;
            float py = 0.6f + 0.5f * std::sin(t * 2.0f + a);
            Color c = ColorFromHSV(std::fmod(float(i) * 37.0f, 360.0f), 0.8f, 1.0f);
            AddPointLight({px, py, pz}, 5.0f, c, night ? 6.0f : 3.0f);
        }

        BeginMode3D(camera);
        DrawPlane({0, 0, -60}, {200, 200}, {140, 135, 125, 255});
        DrawMeshInstancedColors(cube, plain, pillars.data(), pillarCol.data(), int(pillars.size()));

        // PBR chart on a plinth
        DrawCube({0, 0.25f, 4}, 8.0f, 0.5f, 3.0f, {90, 90, 95, 255});
        for (int m = 0; m < 2; ++m)
            for (int r = 0; r < 6; ++r)
                DrawMesh(sphere, chart[m][r], MatrixTranslate(-3.0f + 1.2f * float(r), 1.0f + 1.0f * float(m), 4.0f + float(m) * 0.6f));

        // emissive blocks
        for (int i = 0; i < 4; ++i) {
            glow.maps[MATERIAL_MAP_ALBEDO].color = ColorFromHSV(float(i) * 90.0f + 20.0f, 0.7f, 1.0f);
            DrawMesh(cube, glow, MatrixMultiply(MatrixScale(0.6f, 0.6f, 0.6f), MatrixTranslate(-6.0f + float(i) * 0.9f, 0.3f, 8.0f)));
        }

        // water pool: rim walls, a sandy floor below ground level, animated surface
        DrawCube({7, 0.2f, 2.75f}, 7.0f, 0.4f, 0.5f, {70, 70, 75, 255});
        DrawCube({7, 0.2f, 9.25f}, 7.0f, 0.4f, 0.5f, {70, 70, 75, 255});
        DrawCube({3.75f, 0.2f, 6}, 0.5f, 0.4f, 6.0f, {70, 70, 75, 255});
        DrawCube({10.25f, 0.2f, 6}, 0.5f, 0.4f, 6.0f, {70, 70, 75, 255});
        DrawCube({7, 0.01f, 6}, 6.0f, 0.02f, 6.0f, {170, 150, 110, 255});
        SetDrawMaterial(0.05f, 0.0f, 0.0f, true);
        DrawPlane({7, 0.3f, 6}, {6, 6}, {20, 60, 80, 170});
        ResetDrawMaterial();
        EndMode3D();

        DrawFPS(10, 10);
        DrawText(TextFormat("%d point lights, %d cascades", nLights, cascades), 10, 34, 20, RAYWHITE);
        EndDrawing();
        ++frame;
    }
    std::printf("ok: %d frames\n", frame);
    CloseWindow();
    return 0;
}
