// Jolt vehicles, buoyancy and aerodynamics, 120 km from the origin: a car on autopilot (or WASD + SPACE handbrake)
// laps a course with a ramp and a crate stack, crates bob in a walled pool, and a glider with lift surfaces flies
// overhead. Usage: vehicle_demo [--frames N] [--screenshot out.ppm]
#include "compat/raylib.hpp"
#include "physics/JoltWorld.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace foundry::compat;
namespace ph = foundry::physics;

namespace {
// Synthesized sounds (no assets): an engine loop (buzzy harmonics) and a short thump for impacts.
Sound synth(float seconds, bool engine) {
    const unsigned rate = 44100, n = unsigned(seconds * rate);
    short* d = static_cast<short*>(std::malloc(n * sizeof(short)));
    uint32_t r = 1;
    for (unsigned i = 0; i < n; ++i) {
        const float t = float(i) / rate;
        float v;
        if (engine) { const float f = 55.0f; v = 0.5f * std::sin(6.2831853f * f * t) + 0.3f * std::sin(6.2831853f * 2 * f * t) + 0.15f * std::sin(6.2831853f * 3 * f * t); }
        else { r = r * 1664525u + 1013904223u; v = (float(r >> 9) / float(1 << 23) - 0.5f) * std::exp(-t * 30.0f) + 0.6f * std::sin(6.2831853f * 90 * t) * std::exp(-t * 18.0f); }
        d[i] = short(std::clamp(v, -1.0f, 1.0f) * 12000);
    }
    Wave w{n, rate, 16, 1, d};
    Sound s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

Matrix toMatrix(ph::DV3 p, ph::Quat q, ph::DV3 origin) {
    ph::V3 x = q.rotate({1, 0, 0}), y = q.rotate({0, 1, 0}), z = q.rotate({0, 0, 1});
    Matrix m{};
    m.m0 = x.x; m.m1 = x.y; m.m2 = x.z;
    m.m4 = y.x; m.m5 = y.y; m.m6 = y.z;
    m.m8 = z.x; m.m9 = z.y; m.m10 = z.z;
    m.m12 = float(p.x - origin.x); m.m13 = float(p.y - origin.y); m.m14 = float(p.z - origin.z); m.m15 = 1;
    return m;
}

struct Box { ph::BodyId body; Vector3 half; Color color; };
}

int main(int argc, char** argv) {
    const char* shot = nullptr; int maxFrames = -1;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
    }
    InitWindow(1280, 720, "Foundry - vehicles, buoyancy, aero");
    SetTargetFPS(60);
    SetSunLight({-0.45f, -0.8f, 0.4f}, {255, 244, 225, 255}, 2.4f);
    SetAmbientLight({120, 140, 170, 255}, {70, 60, 50, 255});

    const ph::DV3 O{120000.0, 0.0, 40000.0};   // render origin: physics in doubles far from 0
    ph::JoltWorld w;
    std::vector<Box> boxes;
    auto addBox = [&](ph::V3 at, Vector3 half, Color c, ph::Motion motion, float density = 400, ph::Quat rot = {}) {
        ph::JoltBodyDesc d; d.shape = w.createBox({half.x, half.y, half.z}, density); d.position = O + at; d.motion = motion;
        d.rotation = rot; d.layer = motion == ph::Motion::Static ? 0 : 1;
        ph::BodyId id = w.addBody(d); w.releaseShape(d.shape);
        boxes.push_back({id, half, c});
        return id;
    };
    addBox({0, -0.5f, 0}, {80, 0.5f, 80}, {110, 140, 105, 255}, ph::Motion::Static);
    addBox({0, 0.35f, 14}, {3, 0.15f, 4}, {150, 150, 160, 255}, ph::Motion::Static, 400, ph::Quat::axisAngle({1, 0, 0}, -0.18f));   // ramp
    // (the autopilot's circle passes over the ramp's low end)
    const Color crateCol[] = {{200, 60, 50, 255}, {240, 200, 50, 255}, {50, 100, 210, 255}, {235, 235, 235, 255}};
    for (int k = 0; k < 10; ++k) addBox({-6.0f + (k % 4) * 0.62f - (k / 4) * 0.3f, 0.3f + float(k / 4) * 0.6f, -10}, {0.3f, 0.3f, 0.3f}, crateCol[k % 4], ph::Motion::Dynamic);
    // pool: walls around a 10 x 8 basin, water at 0.9 m
    const float water = 0.9f; const ph::V3 poolC{16, 0, 0};
    addBox(poolC + ph::V3{0, 0.6f, 4.2f}, {5.4f, 0.6f, 0.2f}, {170, 170, 175, 255}, ph::Motion::Static);
    addBox(poolC + ph::V3{0, 0.6f, -4.2f}, {5.4f, 0.6f, 0.2f}, {170, 170, 175, 255}, ph::Motion::Static);
    addBox(poolC + ph::V3{5.2f, 0.6f, 0}, {0.2f, 0.6f, 4.0f}, {170, 170, 175, 255}, ph::Motion::Static);
    addBox(poolC + ph::V3{-5.2f, 0.6f, 0}, {0.2f, 0.6f, 4.0f}, {170, 170, 175, 255}, ph::Motion::Static);
    std::vector<ph::BodyId> floaters;
    for (int k = 0; k < 6; ++k)
        floaters.push_back(addBox(poolC + ph::V3{-3.0f + k * 1.2f, 2.0f + k * 0.4f, (k % 2) ? 1.5f : -1.5f}, {0.4f, 0.25f, 0.5f}, crateCol[k % 4],
                                  ph::Motion::Dynamic, 450, ph::Quat::axisAngle({1, 0.3f, 0}, 0.4f * k)));

    // car
    ph::JoltBodyDesc cd; cd.shape = w.createBox({0.9f, 0.3f, 2.0f}); cd.position = O + ph::V3{0, 1.0f, -4}; cd.mass = 1200; cd.layer = 1;
    const ph::BodyId car = w.addBody(cd); w.releaseShape(cd.shape);
    ph::VehicleDesc vd;
    for (int i = 0; i < 4; ++i) {
        ph::WheelDesc wd; wd.position = {i % 2 ? -0.9f : 0.9f, -0.1f, i < 2 ? 1.4f : -1.4f};
        wd.maxSteerAngle = i < 2 ? 0.5f : 0.0f; wd.maxHandBrakeTorque = i < 2 ? 0.0f : 4000.0f;
        vd.wheels.push_back(wd);
    }
    const ph::VehicleId veh = w.addVehicle(car, vd);

    // glider: a light board with a main wing and a tail
    ph::JoltBodyDesc gd; gd.shape = w.createBox({1.5f, 0.04f, 0.6f}, 40); gd.position = O + ph::V3{-30, 18, -20};
    gd.linearVelocity = {0, 0, 16}; gd.rotation = ph::Quat::axisAngle({1, 0, 0}, -0.06f); gd.layer = 2;
    const ph::BodyId glider = w.addBody(gd); w.releaseShape(gd.shape);
    ph::AeroSurface surf[2];
    surf[0].position = {0, 0, 0.25f}; surf[0].area = 3.0f;                                 // wing, just ahead of the centre
    surf[1].position = {0, 0, -1.6f}; surf[1].area = 0.6f; surf[1].liftSlope = 4.0f;       // tail (stabilises pitch)

    InitAudioDevice();
    const Sound engineSnd = synth(2.0f / 55.0f * 55.0f, true), thump = synth(0.35f, false);   // 2 s loop (whole cycles)
    Sound3DSettings eng; eng.loop = true; eng.volume = 0.5f; eng.minDistance = 4; eng.maxDistance = 80;
    const int engineVoice = PlaySound3DEx(engineSnd, {0, 0, 0}, {0, 0, 0}, eng);

    Mesh cube = GenMeshCube(1, 1, 1), wheel = GenMeshCylinder(0.35f, 0.2f, 20);
    Material mat = LoadMaterialDefault();
    Camera3D cam{{-6, 17, -27}, {3, 0, 1}, {0, 1, 0}, 55, CAMERA_PERSPECTIVE};
    SetShadowBounds({3, 0, 1}, 22.0f);
    SetSky(true, {70, 120, 205, 255}, {190, 210, 235, 255}, {90, 85, 80, 255});
    SetFog(0.004f, 40.0f, 0.7f, 0.0f);
    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        const float dt = 1.0f / 60.0f;
        // autopilot: chase a point ahead on a 13 m circle around the crates and ramp, at about 9 m/s
        const ph::DV3 cp = w.position(car);
        const float px = float(cp.x - O.x) + 2.0f, pz = float(cp.z - O.z) - 2.0f;
        const float ang = std::atan2(pz, px) + 0.5f;
        const ph::V3 aim{13.0f * std::cos(ang) - 2.0f - float(cp.x - O.x), 0, 13.0f * std::sin(ang) + 2.0f - float(cp.z - O.z)};
        const ph::V3 local = w.rotation(car).inverseRotate(aim);
        const float err = std::atan2(-local.x, local.z);   // + = target to the right (-X)
        float fwd = length(w.linearVelocity(car)) < 9.0f ? 0.6f : 0.0f, steer = std::clamp(err * 2.0f, -1.0f, 1.0f), hand = 0;
        if (IsKeyDown(KEY_W) || IsKeyDown(KEY_S) || IsKeyDown(KEY_A) || IsKeyDown(KEY_D)) {
            fwd = float(IsKeyDown(KEY_W)) - float(IsKeyDown(KEY_S)); steer = float(IsKeyDown(KEY_D)) - float(IsKeyDown(KEY_A));
        }
        if (IsKeyDown(KEY_SPACE)) hand = 1;
        w.setVehicleInput(veh, fwd, steer, 0, hand);
        for (ph::BodyId f : floaters) w.applyBuoyancy(f, O + poolC + ph::V3{0, water, 0}, {0, 1, 0}, 2.2f, 1.0f, 0.3f, {0.4f, 0, 0}, dt);
        w.applyAero(glider, surf, 2);
        w.step(dt);
        // sound: the listener is the camera; the engine follows the car, pitched by rpm; impacts thump
        SetAudioListenerCamera(cam, {0, 0, 0});
        {
            const ph::DV3 cpos = w.position(car); const ph::V3 cv = w.linearVelocity(car);
            SetVoice3DPosition(engineVoice, {float(cpos.x - O.x), float(cpos.y - O.y), float(cpos.z - O.z)}, {cv.x, cv.y, cv.z});
            SetVoice3DPitch(engineVoice, 0.6f + w.vehicleEngineRpm(veh) / 4000.0f);
        }
        for (const ph::JoltContact& c : w.contactEvents())
            if (c.kind == ph::JoltContact::Begin && c.approachSpeed > 1.5f)
                PlaySound3D(thump, {float(c.point.x - O.x), float(c.point.y - O.y), float(c.point.z - O.z)}, std::min(1.0f, c.approachSpeed / 6.0f));
        UpdateAudio3D();
        if (w.position(glider).y - O.y < 0.5 || std::fabs(w.position(glider).z - O.z) > 60) {   // relaunch
            w.setTransform(glider, O + ph::V3{-30, 18, -20}, ph::Quat::axisAngle({1, 0, 0}, -0.06f));
            w.setLinearVelocity(glider, {0, 0, 16}); w.setAngularVelocity(glider, {0, 0, 0});
        }

        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);
        BeginDrawing();
        ClearBackground({150, 185, 220, 255});
        BeginMode3D(cam);
        for (const Box& b : boxes) {
            Matrix m = MatrixMultiply(MatrixScale(b.half.x * 2, b.half.y * 2, b.half.z * 2), toMatrix(w.position(b.body), w.rotation(b.body), O));
            mat.maps[MATERIAL_MAP_ALBEDO].color = b.color;
            DrawMesh(cube, mat, m);
        }
        mat.maps[MATERIAL_MAP_ALBEDO].color = {220, 60, 40, 255};
        SetDrawMaterial(0.3f, 0.6f, 0.0f, false);   // metallic paint
        DrawMesh(cube, mat, MatrixMultiply(MatrixScale(1.8f, 0.6f, 4.0f), toMatrix(w.position(car), w.rotation(car), O)));
        ResetDrawMaterial();
        mat.maps[MATERIAL_MAP_ALBEDO].color = {40, 40, 45, 255};
        for (int i = 0; i < 4; ++i) {
            ph::DV3 p; ph::Quat q; w.wheelTransform(veh, i, p, q);
            DrawMesh(wheel, mat, MatrixMultiply(MatrixTranslate(0, -0.1f, 0), toMatrix(p, q, O)));   // cylinder base -> centre
        }
        mat.maps[MATERIAL_MAP_ALBEDO].color = {250, 250, 250, 255};
        DrawMesh(cube, mat, MatrixMultiply(MatrixScale(3.0f, 0.08f, 1.2f), toMatrix(w.position(glider), w.rotation(glider), O)));
        DrawPlane({poolC.x, 0.02f, poolC.z}, {10.0f, 8.0f}, {60, 120, 140, 255});                 // pool floor
        SetDrawMaterial(0.05f, 0.0f, 0.0f, true);                                                  // water surface
        DrawPlane({poolC.x, water, poolC.z}, {10.0f, 8.0f}, {30, 80, 110, 170});
        ResetDrawMaterial();
        EndMode3D();
        DrawText(TextFormat("car %.1f m/s  gear %d  %.0f rpm", length(w.linearVelocity(car)), w.vehicleGear(veh), w.vehicleEngineRpm(veh)), 16, 16, 20, BLACK);
        EndDrawing();
        ++frame;
    }
    std::printf("car at (%.1f, %.1f) after %d frames, glider at height %.1f\n", w.position(car).x - O.x, w.position(car).z - O.z, frame,
                w.position(glider).y - O.y);
    std::printf("3D voices at exit: %d\n", GetVoice3DCount());
    ReleaseSound3D(engineSnd); ReleaseSound3D(thump);
    UnloadSound(engineSnd); UnloadSound(thump);
    CloseAudioDevice();
    UnloadMesh(cube); UnloadMesh(wheel); UnloadMaterial(mat);
    CloseWindow();
    return 0;
}
