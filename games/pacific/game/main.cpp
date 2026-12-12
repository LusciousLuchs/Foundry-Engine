// Coral Strait: WW2 Pacific carrier flight sim on the Foundry engine.
//   pacific.exe                                   menu
//   pacific.exe --mission scramble [--autopilot]   straight into a mission
// Headless checks (Wine + Xvfb):
//   --frames N --screenshot out.ppm [--warp SECONDS] [--view chase|cockpit|orbit|padlock|tower|flyby|other]
//   [--other INDEX] [--damage] [--shot-every K] [--seed S]
#include "Gfx.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace gfx;
using namespace pac;

namespace {

enum class Mode { Menu, Flying, Debrief };

struct Game {
    World w; Mission m; CameraState cam; RenderState rs; HudState hs;
    Mode mode = Mode::Menu;
    int sel = 0; MissionType current = MissionType::Scramble; uint64_t seed = 1;
    float sp = 0, sr = 0, sy = 0;   // keyboard stick
    size_t lastMarks = 0;
    float menuTime = 0;
};

void flash(HudState& hs, const char* t) { hs.flash = t; hs.flashTime = 2.5f; }

void start(Game& g, MissionType t, bool autopilot) {
    g.w = World();
    g.m = Mission();
    setupMission(g.w, g.m, t, g.seed++);
    g.w.playerAutopilot = autopilot;
    g.current = t;
    const View keep = g.mode == Mode::Menu ? View::Chase : g.cam.view;
    g.cam = CameraState();
    g.cam.view = keep;
    g.rs = RenderState();
    g.hs.paused = false; g.hs.damagePanel = false; g.hs.flashTime = 0; g.hs.timeScale = 1;
    g.sp = g.sr = g.sy = 0; g.lastMarks = 0;
    g.mode = Mode::Flying;
}

void attract(Game& g) {
    g.w = World(); g.m = Mission();
    setupMission(g.w, g.m, MissionType::Intercept, 77);
    g.w.playerAutopilot = true;
    g.cam = CameraState(); g.cam.view = View::Chase; g.cam.dist = 26;
    g.rs = RenderState();
    g.mode = Mode::Menu;
}

float stickAxis(float cur, float target, float dt) {
    const float rate = target != 0 ? (std::fabs(target - cur) > 1 ? 5.0f : 2.4f) : 3.5f;
    return approach(cur, target, rate * dt);
}

void playerInput(Game& g, float dt) {
    Aircraft* a = g.w.playerAc();
    if (!a) return;
    HudState& hs = g.hs;
    Controls& c = a->ctl;
    if (IsKeyPressed(KEY_T)) {
        g.w.playerAutopilot = !g.w.playerAutopilot;
        if (!g.w.playerAutopilot) { g.sp = c.pitch; g.sr = c.roll; g.sy = c.yaw; c.fire = false; }
        flash(hs, g.w.playerAutopilot ? "Autopilot ON" : "Autopilot OFF: you have the aircraft");
    }
    if (!a->controllable()) return;
    if (IsKeyPressed(KEY_K)) { a->chargeGuns(); flash(hs, "Charging guns"); }
    if (IsKeyPressed(KEY_O)) {
        if (a->eng.extinguishers <= 0) flash(hs, "No extinguisher left");
        else flash(hs, a->useExtinguisher() ? "Engine fire out" : "Extinguisher fired");
    }
    if (IsKeyPressed(KEY_J)) {
        if (hs.bailConfirm > 0) { a->bailOut(); hs.bailConfirm = 0; g.cam.view = View::Chase; }
        else { hs.bailConfirm = 2.0f; flash(hs, "Press J again to bail out"); }
    }
    if (g.w.playerAutopilot) return;

    float tp = 0, tr = 0, ty = 0;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) tp += 1;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) tp -= 1;
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) tr -= 1;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) tr += 1;
    if (IsKeyDown(KEY_Q)) ty -= 1;
    if (IsKeyDown(KEY_E)) ty += 1;
    g.sp = stickAxis(g.sp, tp, dt); g.sr = stickAxis(g.sr, tr, dt); g.sy = stickAxis(g.sy, ty, dt);
    if (IsKeyPressed(KEY_M)) {
        hs.mouseStick = !hs.mouseStick; hs.stickX = hs.stickY = 0;
        if (hs.mouseStick) DisableCursor(); else EnableCursor();
    }
    if (hs.mouseStick) {
        const Vector2 d = GetMouseDelta();
        if (!IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            hs.stickX = clampf(hs.stickX + d.x * 0.004f, -1, 1);
            hs.stickY = clampf(hs.stickY + d.y * 0.004f, -1, 1);
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) hs.stickX = hs.stickY = 0;
    }
    c.pitch = clampf(g.sp + (hs.mouseStick ? hs.stickY : 0), -1, 1);
    c.roll = clampf(g.sr + (hs.mouseStick ? hs.stickX : 0), -1, 1);
    c.yaw = g.sy;
    // engine
    if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) c.throttle = clampf(c.throttle + 0.5f * dt, 0, 1);
    if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) c.throttle = clampf(c.throttle - 0.5f * dt, 0, 1);
    for (int k = 0; k <= 9; ++k) if (IsKeyPressed(KEY_ZERO + k)) c.throttle = k == 0 ? 1.0f : float(k) * 0.1f;
    if (IsKeyPressed(KEY_X)) { c.wep = !c.wep; flash(hs, c.wep ? "War emergency power (water injection)" : "Military power"); }
    if (IsKeyPressed(KEY_C)) c.cowlOpen = !c.cowlOpen;
    // systems
    if (IsKeyPressed(KEY_G)) { c.gearDown = !c.gearDown; flash(hs, c.gearDown ? "Gear down" : "Gear up"); }
    if (IsKeyPressed(KEY_F)) c.flaps = std::min(1.0f, c.flaps + 0.25f);
    if (IsKeyPressed(KEY_V)) c.flaps = std::max(0.0f, c.flaps - 0.25f);
    if (IsKeyPressed(KEY_H)) { c.hookDown = !c.hookDown; flash(hs, c.hookDown ? "Hook down" : "Hook up"); }
    c.brakes = IsKeyDown(KEY_B);
    if (IsKeyDown(KEY_LEFT_BRACKET)) c.trimPitch = clampf(c.trimPitch - 0.25f * dt, -1, 1);
    if (IsKeyDown(KEY_RIGHT_BRACKET)) c.trimPitch = clampf(c.trimPitch + 0.25f * dt, -1, 1);
    if (IsKeyDown(KEY_SEMICOLON)) c.trimYaw = clampf(c.trimYaw - 0.25f * dt, -1, 1);
    if (IsKeyDown(KEY_APOSTROPHE)) c.trimYaw = clampf(c.trimYaw + 0.25f * dt, -1, 1);
    // guns
    const bool lmbFire = IsMouseButtonDown(MOUSE_BUTTON_LEFT) && g.cam.view != View::Orbit;
    c.fire = IsKeyDown(KEY_SPACE) || lmbFire;
}

void commonKeys(Game& g) {
    HudState& hs = g.hs;
    if (IsKeyPressed(KEY_P)) hs.paused = !hs.paused;
    if (IsKeyPressed(KEY_F9)) hs.help = !hs.help;
    if (IsKeyPressed(KEY_TAB)) hs.damagePanel = !hs.damagePanel;
    if (IsKeyPressed(KEY_L)) hs.labels = !hs.labels;
    if (IsKeyPressed(KEY_PAGE_UP)) hs.timeScale = std::min(8, hs.timeScale * 2);
    if (IsKeyPressed(KEY_PAGE_DOWN)) hs.timeScale = std::max(1, hs.timeScale / 2);
    const View views[] = {View::Cockpit, View::Chase, View::Orbit, View::Padlock, View::Tower, View::FlyBy, View::Other};
    for (int k = 0; k < 7; ++k)
        if (IsKeyPressed(KEY_F1 + k)) {
            g.cam.view = views[k]; g.cam.smoothInit = false; g.cam.flyByValid = false;
            if (views[k] == View::Cockpit) { g.cam.headYaw = g.cam.headPitch = 0; g.cam.fovy = 68; }
            if (views[k] == View::Chase || views[k] == View::Other) g.cam.dist = 22;
        }
    if (IsKeyPressed(KEY_N)) {
        const int n = int(g.w.aircraft.size());
        for (int k = 1; k <= n; ++k) {
            const int i = (std::max(g.cam.otherIdx, 0) + k) % n;
            if (i != g.w.player && g.w.ac(i).status != Status::Sunk) { g.cam.otherIdx = i; break; }
        }
        g.cam.view = View::Other; g.cam.smoothInit = false;
        if (g.cam.view == View::Padlock) g.cam.padlockTarget = -1;
    }
}

View viewFromName(const char* s) {
    const char* names[] = {"cockpit", "chase", "orbit", "padlock", "tower", "flyby", "other"};
    for (int i = 0; i < 7; ++i) if (!std::strcmp(s, names[i])) return View(i);
    return View::Chase;
}

} // namespace

int main(int argc, char** argv) {
    const char* missionKey = nullptr; const char* shot = nullptr; const char* viewArg = nullptr;
    int maxFrames = -1, shotEvery = 0, otherIdx = -1; float warp = 0; bool autopilot = false, damage = false; uint64_t seed = 1;
    for (int i = 1; i < argc; ++i) {
        auto is = [&](const char* k) { return !std::strcmp(argv[i], k); };
        if (is("--mission") && i + 1 < argc) missionKey = argv[++i];
        else if (is("--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (is("--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (is("--warp") && i + 1 < argc) warp = float(std::atof(argv[++i]));
        else if (is("--view") && i + 1 < argc) viewArg = argv[++i];
        else if (is("--other") && i + 1 < argc) otherIdx = std::atoi(argv[++i]);
        else if (is("--shot-every") && i + 1 < argc) shotEvery = std::atoi(argv[++i]);
        else if (is("--seed") && i + 1 < argc) seed = uint64_t(std::atoll(argv[++i]));
        else if (is("--autopilot")) autopilot = true;
        else if (is("--damage")) damage = true;
    }

    InitWindow(1280, 720, "Coral Strait - WW2 Pacific carrier flight sim");
    SetTargetFPS(60);
    SetExitKey(0);
    EnableShadows(true);
    buildModels();

    static Game g;   // large: keep it off the stack
    g.seed = seed;
    attract(g);
    if (missionKey) {
        for (int t = 0; t < int(MissionType::COUNT); ++t)
            if (!std::strcmp(missionInfo(MissionType(t)).key, missionKey)) { g.sel = t; start(g, MissionType(t), autopilot); }
        if (viewArg) g.cam.view = viewFromName(viewArg);
        if (otherIdx >= 0) g.cam.otherIdx = otherIdx;
        g.hs.damagePanel = damage;
        // fast-forward the simulation (headless checks of later moments)
        const float step = 1.0f / 60.0f;
        for (float t = 0; t < warp; t += step) {
            g.w.update(step); updateMission(g.w, g.m, step);
            if (warp - t < 30) updateParticles(g.rs, g.w, step);
        }
    }

    int frame = 0;
    bool quit = false;
    while (!quit && !WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        const float frameDt = maxFrames > 0 ? 1.0f / 60.0f : std::min(GetFrameTime(), 0.1f);
        HudState& hs = g.hs;
        if (hs.flashTime > 0) hs.flashTime -= frameDt;
        if (hs.bailConfirm > 0) hs.bailConfirm -= frameDt;

        // ---- input and simulation ----
        if (g.mode == Mode::Menu) {
            g.menuTime += frameDt;
            const int n = int(MissionType::COUNT);
            if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) g.sel = (g.sel + 1) % n;
            if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) g.sel = (g.sel + n - 1) % n;
            if (IsKeyPressed(KEY_F9)) hs.help = !hs.help;
            if (IsKeyPressed(KEY_ENTER)) start(g, MissionType(g.sel), false);
            else if (IsKeyPressed(KEY_A)) start(g, MissionType(g.sel), true);
            else if (IsKeyPressed(KEY_ESCAPE)) quit = true;
            if (g.mode == Mode::Menu) {
                g.w.update(frameDt); updateMission(g.w, g.m, frameDt);
                if (g.m.over || g.m.time > 240) attract(g);
            }
        } else {
            if (IsKeyPressed(KEY_ESCAPE)) { EnableCursor(); hs.mouseStick = false; attract(g); }
            else {
                commonKeys(g);
                if (g.mode == Mode::Flying) playerInput(g, frameDt);
                if (g.mode == Mode::Debrief) {
                    if (IsKeyPressed(KEY_ENTER)) attract(g);
                    else if (IsKeyPressed(KEY_R)) start(g, g.current, g.w.playerAutopilot);
                }
                if (!hs.paused && g.mode != Mode::Menu) {
                    const float simDt = frameDt * float(hs.timeScale);
                    g.w.update(simDt);
                    updateMission(g.w, g.m, simDt);
                    if (g.m.over && g.mode == Mode::Flying && maxFrames < 0) { g.mode = Mode::Debrief; EnableCursor(); hs.mouseStick = false; }
                }
            }
        }
        if (IsKeyPressed(KEY_F12)) TakeScreenshot("pacific_screenshot.ppm");
        const float pdt = hs.paused ? 0.0f : frameDt * float(hs.timeScale);
        updateParticles(g.rs, g.w, pdt);
        if (g.w.player >= 0) {
            const Aircraft& pl = g.w.ac(g.w.player);
            if (pl.marks.size() > g.lastMarks) { g.cam.shake = std::min(0.05f, g.cam.shake + 0.012f * float(pl.marks.size() - g.lastMarks)); g.lastMarks = pl.marks.size(); }
        }
        updateCamera(g.cam, g.w, hs.paused ? 0.0f : frameDt);

        // ---- screenshots for headless runs ----
        if (shot && maxFrames > 0 && frame == maxFrames - 1) TakeScreenshot(shot);
        if (shot && shotEvery > 0 && frame > 0 && frame % shotEvery == 0) {
            char path[512]; std::snprintf(path, sizeof path, "%s_%04d.ppm", shot, frame);
            TakeScreenshot(path);
        }

        // ---- draw ----
        BeginDrawing();
        ClearBackground(sky().fog);
        hs.inCloud = renderScene(g.w, g.cam, g.rs);
        if (g.mode == Mode::Menu) {
            drawMenu(g.sel, g.menuTime);
            if (hs.help) { HudState h2 = hs; h2.labels = false; h2.inCloud = 0; (void)h2; }
        } else {
            drawHud(g.w, g.m, g.cam, hs);
            if (g.mode == Mode::Debrief || (maxFrames > 0 && g.m.over)) drawDebrief(g.w, g.m);
        }
        EndDrawing();
        ++frame;
    }
    CloseWindow();
    std::printf("ok: %d frames, mission time %.1f s\n", frame, g.m.time);
    return 0;
}
