// glTF models: a carrier through raylib's LoadModel/DrawModel (node transforms baked) and fighters as node-tree models
// whose control surfaces and propeller are posed per draw. The parked aircraft are one instanced draw per part.
//   model_demo.exe --models <dir with cv_usn.glb and f4u.glb> [--frames N] [--screenshot out.ppm]
#include "compat/raylib.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace foundry::compat;

int main(int argc, char** argv) {
    int maxFrames = -1;
    const char* shot = nullptr;
    std::string dir = ".";
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--models") && i + 1 < argc) dir = argv[++i];
    }
    InitWindow(1280, 720, "Foundry - glTF models");
    SetTargetFPS(60);
    SetShadowBounds({0, 17, 85}, 70.0f);
    SetSunLight({-0.45f, -0.8f, 0.35f}, {255, 244, 225, 255}, 2.4f);
    SetAmbientLight({120, 150, 190, 255}, {40, 55, 70, 255});
    SetFog({150, 175, 200, 255}, 0.0025f);

    Model carrier = LoadModel((dir + "/cv_usn.glb").c_str());
    NodeModel* f4u = LoadNodeModel((dir + "/f4u.glb").c_str());
    if (!IsModelValid(carrier) || !f4u) { std::printf("could not load the models from %s\n", dir.c_str()); CloseWindow(); return 1; }
    std::printf("carrier: %d meshes; f4u: %d nodes\n", carrier.meshCount, GetNodeCount(f4u));
    const int prop = FindModelNode(f4u, "Prop"), disc = FindModelNode(f4u, "PropDisc");
    const int ailL = FindModelNode(f4u, "AileronL"), ailR = FindModelNode(f4u, "AileronR");
    const int elevL = FindModelNode(f4u, "ElevatorL"), elevR = FindModelNode(f4u, "ElevatorR"), rudder = FindModelNode(f4u, "Rudder");
    std::printf("nodes: prop %d disc %d ailerons %d %d elevators %d %d rudder %d\n", prop, disc, ailL, ailR, elevL, elevR, rudder);
    const BoundingBox fb = GetNodeModelBoundingBox(f4u);

    // Parked on the after deck, noses to the bow (-z).
    std::vector<Matrix> parked;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 2; ++col)
            parked.push_back(MatrixTranslate(col ? 6.8f : -6.8f, 17.0f - fb.min.y, 98.0f + 12.0f * float(row)));

    Camera3D camera{{-48, 38, 165}, {0, 18, 85}, {0, 1, 0}, 45.0f, CAMERA_PERSPECTIVE};
    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        const float t = (maxFrames > 0) ? float(frame) / 30.0f : float(GetTime());
        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);
        BeginDrawing();
        ClearBackground({150, 175, 200, 255});
        BeginMode3D(camera);
        DrawPlane({0, -0.5f, 0}, {2000, 2000}, {28, 62, 92, 255});
        DrawModel(carrier, {0, 0, 0}, 1.0f, WHITE);

        // One fighter in a rolling turn off the port quarter: surfaces deflected, propeller turning, disc hidden.
        const float roll = 0.5f * std::sin(t * 0.8f), defl = 0.35f * std::sin(t * 2.0f);
        SetNodeTransform(f4u, prop, MatrixMultiply(MatrixRotateX(t * 25.0f), GetNodeRestTransform(f4u, prop)));
        SetNodeVisible(f4u, disc, false);
        SetNodeTransform(f4u, ailL, MatrixMultiply(MatrixRotateX(defl), GetNodeRestTransform(f4u, ailL)));
        SetNodeTransform(f4u, ailR, MatrixMultiply(MatrixRotateX(-defl), GetNodeRestTransform(f4u, ailR)));
        SetNodeTransform(f4u, elevL, MatrixMultiply(MatrixRotateX(defl), GetNodeRestTransform(f4u, elevL)));
        SetNodeTransform(f4u, elevR, MatrixMultiply(MatrixRotateX(defl), GetNodeRestTransform(f4u, elevR)));
        SetNodeTransform(f4u, rudder, MatrixMultiply(MatrixRotateX(defl), GetNodeRestTransform(f4u, rudder)));
        DrawNodeModel(f4u, MatrixMultiply(MatrixMultiply(MatrixRotateZ(roll), MatrixRotateY(0.5f)), MatrixTranslate(-30, 34, 122)), WHITE);

        // The parked aircraft in the rest pose (the pose is captured when a draw is made).
        ResetNodeTransforms(f4u);
        DrawNodeModelInstanced(f4u, parked.data(), int(parked.size()), WHITE);
        EndMode3D();
        DrawText("cv_usn.glb: LoadModel + DrawModel", 20, 20, 20, RAYWHITE);
        DrawText("f4u.glb: LoadNodeModel, posed + instanced", 20, 46, 20, RAYWHITE);
        EndDrawing();
        ++frame;
    }
    UnloadNodeModel(f4u);
    UnloadModel(carrier);
    CloseWindow();
    return 0;
}
