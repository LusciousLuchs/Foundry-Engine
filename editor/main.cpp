// Foundry Editor: a map/scene editor driven by the same text commands as `fscene`.
//   foundry_editor.exe <scene.fscene> [-c "command"]... [--render out.ppm] [--size WxH] [--select name] [--save] [--play]
// Interactive: edits are saved to the file immediately and the file is watched, so changes made by another tool
// (fscene, a text editor, Claude) appear live. P toggles a first-person play-test with collision and trigger events.
// --render: applies -c commands, draws the scene through its saved camera, writes a screenshot and exits (nothing is
// saved unless --save).
#include "editor2d.hpp"
#include "compat/raylib.hpp"
#include "scene/Collision.hpp"
#include "scene/Scene.hpp"
#include "scene/ScenePhysics.hpp"
#include "module/ModuleHost.hpp"
#include "scene/SceneRender.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

using namespace foundry::compat;
using namespace foundry::scene;
namespace fs = std::filesystem;

namespace {

struct LogLine { std::string text; bool ok; double time; };
enum class Mode { Move, Rotate, Scale };
enum class Drag { None, Move, Rotate, ScaleAxis, ScaleUniform };

struct Orbit {
    Vector3 target{0, 1, 0};
    float yaw = 0.7f, pitch = 0.45f, dist = 14.0f;
    Vector3 position() const {
        return {target.x + dist * std::cos(pitch) * std::cos(yaw), target.y + dist * std::sin(pitch), target.z + dist * std::cos(pitch) * std::sin(yaw)};
    }
    void adopt(Vector3 pos, Vector3 tgt) {
        target = tgt;
        Vector3 d = Vector3Subtract(pos, tgt);
        dist = std::max(0.5f, Vector3Length(d));
        pitch = std::asin(std::clamp(d.y / dist, -1.0f, 1.0f));
        yaw = std::atan2(d.z, d.x);
    }
};

const Vector3 kAxisDir[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
const Color kAxisCol[3] = {{255, 60, 60, 255}, {80, 220, 80, 255}, {70, 130, 255, 255}};
const Color kHot{255, 235, 90, 255};

struct Editor {
    Scene scene;
    std::string path;
    Orbit orbit;
    std::string selected;                    // primary selection ("" = none)
    std::vector<std::string> others;         // additional selected entities
    Mode mode = Mode::Move;
    bool consoleFocus = false, showHelp = false, showGrid = true, holdSave = false;
    std::string input;
    std::vector<std::string> history;
    int histPos = -1;
    std::deque<LogLine> log;
    fs::file_time_type stamp{};
    double nextWatch = 0;
    float listScroll = 0;
    float snap = 0.5f;
    Vector3 lastCamPos{}, lastCamTarget{};
    // gizmo
    int hoverAxis = -1, dragAxis = -1;
    Drag drag = Drag::None;
    float dragS0 = 0;
    Vector3 dragCenter{};
    std::vector<Entity> dragOrig;
    // play mode
    bool play = false;
    Walker walker;
    float pYaw = 0, pPitch = 0;
    std::vector<AABB> solids;
    uint64_t solidsRev = ~0ull;
    std::set<std::string> inTriggers;
    ScenePhysics sim;
    foundry::module::ModuleHost mods;
    std::string exeDir;
    double nextModuleCheck = 0;
    std::vector<Entity> playBackup;   // entity state before play: restored on exit
    int proxy = -1;
    Vector3 lastProxy{};

    void say(const std::string& t, bool ok = true) {
        log.push_back({t, ok, GetTime()});
        while (log.size() > 40) log.pop_front();
    }
    fs::file_time_type fileStamp() const { std::error_code ec; auto t = fs::last_write_time(path, ec); return ec ? fs::file_time_type{} : t; }
    void adoptSceneCamera() { orbit.adopt(scene.env.camPos, scene.env.camTarget); lastCamPos = scene.env.camPos; lastCamTarget = scene.env.camTarget; }
    void saveNow(bool force = false) {
        if (holdSave && !force) return;
        std::string e;
        if (scene.save(path, e)) { stamp = fileStamp(); holdSave = false; } else say(e, false);
    }
    Result run(const std::string& cmd, bool echo = true) {
        Result r = scene.exec(cmd);
        if (!r.ok) { if (echo) say(r.message, false); return r; }
        if (echo && !r.message.empty()) say(r.message);
        if (r.changed) {
            saveNow();
            if (holdSave) say("not saved: the file on disk has errors (Ctrl+S overwrites it)", false);
            auto ne = [](Vector3 a, Vector3 b) { return a.x != b.x || a.y != b.y || a.z != b.z; };
            if (ne(scene.env.camPos, lastCamPos) || ne(scene.env.camTarget, lastCamTarget)) adoptSceneCamera();
        }
        prune();
        return r;
    }
    void reloadIfChanged() {
        if (GetTime() < nextWatch) return;
        nextWatch = GetTime() + 0.3;
        auto t = fileStamp();
        if (t == stamp) return;
        stamp = t;
        std::string e;
        if (scene.load(path, e)) { holdSave = false; adoptSceneCamera(); say("reloaded from disk"); }
        else { holdSave = true; say("not reloaded: " + e, false); }
        prune();
    }
    // ---- selection ----
    bool isSelected(const std::string& n) const { return n == selected || std::find(others.begin(), others.end(), n) != others.end(); }
    std::vector<std::string> all() const { std::vector<std::string> v; if (!selected.empty()) v.push_back(selected); v.insert(v.end(), others.begin(), others.end()); return v; }
    void selectOnly(const std::string& n) { selected = n; others.clear(); }
    void toggle(const std::string& n) {
        if (n == selected) { selected = others.empty() ? std::string() : others.front(); if (!others.empty()) others.erase(others.begin()); }
        else if (auto it = std::find(others.begin(), others.end(), n); it != others.end()) others.erase(it);
        else if (selected.empty()) selected = n; else others.push_back(n);
    }
    void prune() {
        auto gone = [&](const std::string& n) { return !scene.find(n); };
        others.erase(std::remove_if(others.begin(), others.end(), gone), others.end());
        if (!selected.empty() && gone(selected)) { selected.clear(); if (!others.empty()) { selected = others.front(); others.erase(others.begin()); } }
    }
    Entity* sel() { return selected.empty() ? nullptr : scene.find(selected); }
    void refreshSolids() { if (solidsRev != scene.revision()) { solids = solidBoxes(scene); solidsRev = scene.revision(); } }
};

bool inRect(Vector2 p, float x, float y, float w, float h) { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
float snapTo(float v, float s) { return std::round(v / s) * s; }
void panel(float x, float y, float w, float h) { DrawRectangleRounded({x, y, w, h}, 0.04f, 8, {12, 14, 20, 215}); }
std::string fmt(float v) { char b[32]; std::snprintf(b, sizeof b, "%.3g", double(v)); return b; }
std::string fmtp(float v) { char b[32]; std::snprintf(b, sizeof b, "%.5g", double(v)); return b; }
std::string fmt3(Vector3 v) { return fmt(v.x) + ", " + fmt(v.y) + ", " + fmt(v.z); }
std::string fmt3p(Vector3 v) { return fmtp(v.x) + "," + fmtp(v.y) + "," + fmtp(v.z); }
float axisOf(Vector3 v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }
void setAxis(Vector3& v, int a, float x) { (a == 0 ? v.x : a == 1 ? v.y : v.z) = x; }
float gizmoLen(Vector3 cam, Vector3 at) { return Vector3Length(Vector3Subtract(cam, at)) * 0.22f; }

// Closest approach between a ray (unit direction) and an axis line: position along the axis and the distance.
float rayAxis(Ray r, Vector3 p, Vector3 a, float& dist) {
    Vector3 w = Vector3Subtract(r.position, p);
    float b = Vector3DotProduct(r.direction, a), dw = Vector3DotProduct(r.direction, w), aw = Vector3DotProduct(a, w);
    float den = 1.0f - b * b;
    float s = std::fabs(den) < 1e-6f ? 0.0f : (aw - b * dw) / den;
    float t = std::max(0.0f, s * b - dw);
    dist = Vector3Distance(Vector3Add(r.position, Vector3Scale(r.direction, t)), Vector3Add(p, Vector3Scale(a, s)));
    return s;
}
// Ray vs the plane through `c` with normal `n`: the hit point (false if parallel or behind).
bool rayPlane(Ray r, Vector3 c, Vector3 n, Vector3& hit) {
    float den = Vector3DotProduct(r.direction, n);
    if (std::fabs(den) < 1e-5f) return false;
    float t = Vector3DotProduct(Vector3Subtract(c, r.position), n) / den;
    if (t < 0) return false;
    hit = Vector3Add(r.position, Vector3Scale(r.direction, t));
    return true;
}
// Angle (degrees) of point p around `axis` through c: increases right-handed, so it adds directly to an Euler angle.
float ringAngle(Vector3 p, Vector3 c, int axis) {
    Vector3 u = kAxisDir[(axis + 1) % 3], v = kAxisDir[(axis + 2) % 3], d = Vector3Subtract(p, c);
    return std::atan2(Vector3DotProduct(d, v), Vector3DotProduct(d, u)) * RAD2DEG;
}
float wrap180(float a) { while (a > 180) a -= 360; while (a < -180) a += 360; return a; }

const char* kHelp =
    "MOUSE   left click: select (Shift+click: add)    right drag: orbit    middle drag: pan    wheel: zoom\n"
    "GIZMO   W move   E rotate   R scale: drag a coloured handle on the selection (snaps; Shift = free)\n"
    "ADD     1 cube  2 sphere  3 cylinder  4 cone  5 plane  6 light  7 spawn  8 trigger  9 marker\n"
    "EDIT    arrows: move X/Z   PgUp/PgDn: move Y   , . : rotate   - / = : scale   Del: delete   Ctrl+D: duplicate\n"
    "        Ctrl+Z / Ctrl+Y: undo / redo   Ctrl+A: select all   [ ] : cycle selection\n"
    "PLAY    P: walk the map in first person (WASD, Space, Shift run, mouse look; triggers report events; Esc/P exits)\n"
    "VIEW    F: focus selection   C: save view as scene camera   G: grid   H: this help   F12: screenshot\n"
    "CONSOLE Tab or /: any scene command (see `help`) plus: snap <n>, mode move|rotate|scale, play, select <names>, assets [dir]";

std::vector<std::string> listAssets(const std::string& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto& e : fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string ext = e.path().extension().string();
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".obj" || ext == ".glb" || ext == ".gltf" || ext == ".blend")
            out.push_back(e.path().lexically_relative(dir).generic_string());
        if (out.size() > 200) break;
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

int main(int argc, char** argv) {
    Editor ed;
    std::vector<std::string> cmds;
    std::string renderOut, preselect;
    int W = 1280, H = 720;
    bool saveInRender = false, startPlay = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-c" && i + 1 < argc) cmds.push_back(argv[++i]);
        else if (a == "--render" && i + 1 < argc) renderOut = argv[++i];
        else if (a == "--select" && i + 1 < argc) preselect = argv[++i];
        else if (a == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &W, &H);
        else if (a == "--save") saveInRender = true;
        else if (a == "--play") startPlay = true;
        else if (a[0] != '-' && ed.path.empty()) ed.path = a;
        else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }
    if (ed.path.empty()) {
        std::fprintf(stderr, "usage: foundry_editor <scene.fscene | level.fmap> [-c cmd]... [--render out.ppm] [--size WxH] [--select name] [--save] [--play]\n");
        return 2;
    }
    if (ed.path.size() > 5 && ed.path.compare(ed.path.size() - 5, 5, ".fmap") == 0)
        return run2D({ed.path, renderOut, preselect, cmds, W, H, saveInRender, startPlay});   // 2D level
    const bool renderMode = !renderOut.empty();
    { size_t sl = ed.path.find_last_of("/\\"); ed.scene.setBaseDir(sl == std::string::npos ? "" : ed.path.substr(0, sl + 1)); }

    if (fs::exists(ed.path)) {
        std::string e;
        if (!ed.scene.load(ed.path, e)) { std::fprintf(stderr, "error: %s\n", e.c_str()); return 1; }
    }
    ed.stamp = ed.fileStamp();
    ed.adoptSceneCamera();
    int rc = 0;
    for (const std::string& c : cmds) {
        Result r = ed.scene.exec(c);
        if (!r.message.empty() && c != "list") std::printf("%s: %s\n", r.ok ? "ok" : "error", r.message.c_str());
        if (!r.ok) rc = 1;
    }
    if (rc) return rc;
    if (!cmds.empty()) ed.adoptSceneCamera();
    if (!cmds.empty() && (!renderMode || saveInRender)) ed.saveNow(true);
    ed.selected = preselect;

    InitWindow(W, H, (std::string("Foundry Editor - ") + fs::path(ed.path).filename().string()).c_str());
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);   // Esc leaves the console / play mode; close with the window button
    SceneRenderer sr;
    int frame = 0;
    { std::string a0 = argv[0]; size_t sl = a0.find_last_of("/\\"); ed.exeDir = sl == std::string::npos ? "" : a0.substr(0, sl + 1); }
    ed.mods.ctx.scene = &ed.scene;
    ed.mods.ctx.log = [&](const std::string& m) { ed.say(m); };
    {   // modules live in <exe dir>/modules and <scene dir>/modules
        int n = ed.mods.loadDirectory(ed.exeDir + "modules");
        std::string sd = ed.path.find_last_of("/\\") == std::string::npos ? "" : ed.path.substr(0, ed.path.find_last_of("/\\") + 1);
        if (sd != ed.exeDir) n += ed.mods.loadDirectory(sd + "modules");
        if (n) ed.say(std::to_string(n) + " module(s) loaded");
    }

    auto enterPlay = [&]() {
        ed.refreshSolids();
        ed.walker = Walker{};
        if (const Entity* sp = findSpawn(ed.scene)) { ed.walker.pos = sp->pos; ed.pYaw = sp->rot.y * DEG2RAD; ed.pPitch = 0; }
        else { Vector3 t = ed.orbit.target; ed.walker.pos = {t.x, t.y + 2.0f, t.z}; ed.pYaw = -ed.orbit.yaw - PI / 2; ed.pPitch = 0; }
        ed.playBackup = ed.scene.entities;
        ed.solidsRev = ~0ull; ed.refreshSolids();
        ed.sim.build(ed.scene);
        ed.mods.ctx.physics = &ed.sim; ed.mods.restart();
        ed.mods.ctx.playerPos[0] = ed.walker.pos.x; ed.mods.ctx.playerPos[1] = ed.walker.pos.y; ed.mods.ctx.playerPos[2] = ed.walker.pos.z; ed.mods.ctx.playerMoved = false;
        ed.mods.event("play_start", "", "");
        ed.proxy = ed.sim.addProxyBox({ed.walker.pos.x, ed.walker.pos.y + 0.9f, ed.walker.pos.z}, {ed.walker.radius, ed.walker.height * 0.5f, ed.walker.radius});
        ed.lastProxy = {ed.walker.pos.x, ed.walker.pos.y + 0.9f, ed.walker.pos.z};
        ed.play = true; ed.inTriggers.clear(); ed.consoleFocus = false;
        DisableCursor();
        ed.say(findSpawn(ed.scene) ? "play: started at the spawn point" : "play: no spawn entity, starting at the view target");
    };
    auto leavePlay = [&]() { ed.mods.event("play_stop", "", ""); ed.play = false; ed.scene.entities = ed.playBackup; ed.solidsRev = ~0ull; ed.sim.world.clear(); ed.mods.ctx.physics = nullptr; EnableCursor(); ed.say("play: stopped"); };
    if (startPlay) enterPlay();
    if (startPlay && renderMode) { for (int i = 0; i < 180; ++i) ed.sim.update(1.0f / 60.0f); ed.sim.writeBack(ed.scene); }   // let props settle for the screenshot

    // Editor-only console commands; returns true when handled.
    auto editorCommand = [&](const std::string& line) -> bool {
        std::vector<std::string> tk;
        { size_t i = 0; while (i < line.size()) { while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i; size_t j = i; while (j < line.size() && !std::isspace(static_cast<unsigned char>(line[j]))) ++j; if (j > i) tk.push_back(line.substr(i, j - i)); i = j; } }
        if (tk.empty()) return false;
        if (tk[0] == "snap") {
            float v = tk.size() > 1 ? float(std::atof(tk[1].c_str())) : 0;
            if (v > 0) { ed.snap = v; ed.say("snap " + fmt(v)); } else ed.say("usage: snap <size > 0>", false);
            return true;
        }
        if (tk[0] == "mode") {
            if (tk.size() > 1 && tk[1] == "move") ed.mode = Mode::Move;
            else if (tk.size() > 1 && tk[1] == "rotate") ed.mode = Mode::Rotate;
            else if (tk.size() > 1 && tk[1] == "scale") ed.mode = Mode::Scale;
            else { ed.say("usage: mode move|rotate|scale", false); return true; }
            ed.say("mode " + tk[1]);
            return true;
        }
        if (tk[0] == "play") { if (ed.play) leavePlay(); else enterPlay(); return true; }
        if (tk[0] == "select") {
            ed.selected.clear(); ed.others.clear();
            for (size_t i = 1; i < tk.size(); ++i) { if (ed.scene.find(tk[i])) ed.toggle(tk[i]); else ed.say("no entity named '" + tk[i] + "'", false); }
            return true;
        }
        if (tk[0] == "modules") {
            ed.say(std::to_string(ed.mods.moduleCount()) + " module(s) (drop .dll files into a modules/ folder next to the editor or the scene)");
            for (auto& n : ed.mods.moduleNames()) ed.say("  " + n);
            for (auto& h : ed.mods.commandHelp()) ed.say("  cmd " + h);
            return true;
        }
        if (tk[0] == "assets") {
            std::string dir = tk.size() > 1 ? ed.scene.resolvePath(tk[1]) : ed.scene.resolvePath(".");
            auto files = listAssets(dir);
            ed.say(std::to_string(files.size()) + " asset(s) under " + dir + " (paths are relative to it):");
            for (size_t i = 0; i < files.size() && i < 12; ++i) ed.say("  " + files[i]);
            return true;
        }
        return false;
    };

    while (!WindowShouldClose()) {
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        Vector2 mouse = GetMousePosition();
        const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        const float leftW = 240, rightW = 300, consoleH = 26;
        bool overUI = !ed.play && (inRect(mouse, 8, 8, leftW, float(sh) - consoleH - 16) || inRect(mouse, 0, float(sh) - consoleH, float(sw), consoleH) ||
                      (ed.sel() && inRect(mouse, float(sw) - rightW - 8, 8, rightW, 290)));

        if (!renderMode) {
            ed.reloadIfChanged();
            if (GetTime() > ed.nextModuleCheck) { ed.nextModuleCheck = GetTime() + 0.5; for (auto& n : ed.mods.reloadChanged()) ed.say("module reloaded: " + n); }
            int ch;
            while ((ch = GetCharPressed()) != 0) {
                if (ed.consoleFocus) ed.input += char(ch);
                else if (ch == '/' && !ed.play) ed.consoleFocus = true;
            }
            if (ed.play) {
                // ---- play mode: first-person walk ----
                if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_P)) leavePlay();
                else {
                    float dt = std::min(GetFrameTime(), 0.05f);
                    Vector2 md = GetMouseDelta();
                    ed.pYaw -= md.x * 0.0025f;
                    ed.pPitch = std::clamp(ed.pPitch - md.y * 0.0025f, -1.5f, 1.5f);
                    Vector3 f{-std::sin(ed.pYaw), 0, -std::cos(ed.pYaw)}, r{std::cos(ed.pYaw), 0, -std::sin(ed.pYaw)};
                    float fw = float(IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) - float(IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN));
                    float st = float(IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) - float(IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT));
                    float speed = shift ? 8.0f : 4.5f;
                    Vector3 wish = Vector3Scale(Vector3Add(Vector3Scale(f, fw), Vector3Scale(r, st)), speed);
                    float wl = Vector3Length(wish); if (wl > speed) wish = Vector3Scale(wish, speed / wl);
                    ed.refreshSolids();
                    stepWalker(ed.walker, ed.solids, wish, IsKeyPressed(KEY_SPACE), dt);
                    if (ed.walker.pos.y < -60) { if (const Entity* sp = findSpawn(ed.scene)) ed.walker.pos = sp->pos; else ed.walker.pos = {0, 3, 0}; ed.walker.vel = {0, 0, 0}; ed.say("fell out of the world: back to the start"); }
                    {   // rigid bodies: the player is a kinematic box that pushes them
                        Vector3 c{ed.walker.pos.x, ed.walker.pos.y + ed.walker.height * 0.5f, ed.walker.pos.z};
                        if (dt > 0) { ed.sim.world.setTransform(ed.proxy, {c.x, c.y, c.z}, {}); if (auto* pb = ed.sim.world.get(ed.proxy)) pb->velocity = {(c.x - ed.lastProxy.x) / dt, (c.y - ed.lastProxy.y) / dt, (c.z - ed.lastProxy.z) / dt}; }
                        ed.lastProxy = c;
                        ed.mods.ctx.playerPos[0] = ed.walker.pos.x; ed.mods.ctx.playerPos[1] = ed.walker.pos.y; ed.mods.ctx.playerPos[2] = ed.walker.pos.z;
                        ed.mods.update(dt);
                        if (ed.mods.ctx.playerMoved) { ed.walker.pos = {ed.mods.ctx.playerPos[0], ed.mods.ctx.playerPos[1], ed.mods.ctx.playerPos[2]}; ed.walker.vel = {0, 0, 0}; ed.mods.ctx.playerMoved = false; }
                        for (const PhysicsEvent& pe : ed.sim.update(dt)) {
                            const Entity *ea = ed.scene.find(pe.a), *eb = ed.scene.find(pe.b);
                            const bool aTrig = ea && ea->kind == Kind::Trigger, bTrig = eb && eb->kind == Kind::Trigger;
                            if (aTrig || bTrig) {   // always (trigger, other)
                                const std::string& trig = aTrig ? pe.a : pe.b; const std::string& who = aTrig ? pe.b : pe.a;
                                ed.mods.event(pe.begin ? "trigger_enter" : "trigger_exit", trig.c_str(), who.c_str());
                                ed.say("physics: " + who + (pe.begin ? " entered " : " left ") + trig);
                            } else if (pe.begin) ed.mods.event("collision", pe.a.c_str(), pe.b.c_str());
                        }
                        ed.sim.writeBack(ed.scene);
                    }
                    std::set<std::string> now;
                    for (int ti : triggersAt(ed.scene, {ed.walker.pos.x, ed.walker.pos.y + 0.9f, ed.walker.pos.z})) now.insert(ed.scene.entities[size_t(ti)].name);
                    for (const std::string& n : now) if (!ed.inTriggers.count(n)) {
                        const Entity* te = ed.scene.find(n);
                        std::string info = "trigger enter: " + n;
                        if (te) for (auto& kv : te->props) info += "  " + kv.first + "=" + kv.second;
                        ed.say(info);
                        ed.mods.event("trigger_enter", n.c_str(), "player");
                    }
                    for (const std::string& n : ed.inTriggers) if (!now.count(n)) { ed.say("trigger exit: " + n); ed.mods.event("trigger_exit", n.c_str(), "player"); }
                    ed.inTriggers = now;
                }
            } else {
                // ---- text console ----
                if (ed.consoleFocus) {
                    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !ed.input.empty()) ed.input.pop_back();
                    if (IsKeyPressed(KEY_ENTER)) {
                        if (!ed.input.empty()) {
                            ed.say("> " + ed.input);
                            std::string modOut;
                            if (editorCommand(ed.input)) {}
                            else if (ed.mods.runCommand(ed.input, modOut)) { if (!modOut.empty()) ed.say(modOut); if (!ed.play) ed.saveNow(); }
                            else {
                                Result r = ed.run(ed.input);
                                if (r.ok && r.message.rfind("added ", 0) == 0) { std::string n = r.message.substr(r.message.rfind(' ') + 1); if (ed.scene.find(n)) ed.selectOnly(n); }
                            }
                            ed.history.push_back(ed.input);
                        }
                        ed.input.clear(); ed.histPos = -1;
                    }
                    if (IsKeyPressed(KEY_UP) && !ed.history.empty()) { ed.histPos = ed.histPos < 0 ? int(ed.history.size()) - 1 : std::max(0, ed.histPos - 1); ed.input = ed.history[size_t(ed.histPos)]; }
                    if (IsKeyPressed(KEY_DOWN) && ed.histPos >= 0) {
                        ed.histPos++;
                        if (ed.histPos >= int(ed.history.size())) { ed.histPos = -1; ed.input.clear(); } else ed.input = ed.history[size_t(ed.histPos)];
                    }
                    if (IsKeyPressed(KEY_ESCAPE)) ed.consoleFocus = false;
                } else {
                    // ---- hotkeys ----
                    auto step = [&]() { return shift ? ed.snap * 0.2f : ed.snap; };
                    auto key = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
                    if (IsKeyPressed(KEY_TAB)) ed.consoleFocus = true;
                    if (IsKeyPressed(KEY_H)) ed.showHelp = !ed.showHelp;
                    if (IsKeyPressed(KEY_G)) ed.showGrid = !ed.showGrid;
                    if (IsKeyPressed(KEY_F12)) { TakeScreenshot("foundry_shot.ppm"); ed.say("screenshot: foundry_shot.ppm"); }
                    if (!ctrl && IsKeyPressed(KEY_P)) enterPlay();
                    if (!ctrl && IsKeyPressed(KEY_W)) { ed.mode = Mode::Move; ed.say("mode: move"); }
                    if (!ctrl && IsKeyPressed(KEY_E)) { ed.mode = Mode::Rotate; ed.say("mode: rotate"); }
                    if (!ctrl && IsKeyPressed(KEY_R)) { ed.mode = Mode::Scale; ed.say("mode: scale"); }
                    if (ctrl && IsKeyPressed(KEY_S)) { ed.saveNow(true); ed.say("saved " + ed.path); }
                    if (ctrl && IsKeyPressed(KEY_Z)) ed.run(shift ? "redo" : "undo");
                    if (ctrl && IsKeyPressed(KEY_Y)) ed.run("redo");
                    if (ctrl && IsKeyPressed(KEY_A)) { ed.selected.clear(); ed.others.clear(); for (auto& e : ed.scene.entities) ed.toggle(e.name); }
                    if (IsKeyPressed(KEY_C) && !ctrl) {
                        Vector3 p = ed.orbit.position();
                        ed.run("camera pos=" + fmt3p(p) + " target=" + fmt3p(ed.orbit.target) + " fov=" + fmt(ed.scene.env.camFov));
                        ed.say("view saved as scene camera");
                    }
                    static const char* kAdd[] = {"cube", "sphere", "cylinder", "cone", "plane", "light", "spawn", "trigger", "marker"};
                    static const float kAddY[] = {0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 3.0f, 0.0f, 1.0f, 1.0f};
                    for (int i = 0; i < 9; ++i)
                        if (!ctrl && IsKeyPressed(KEY_ONE + i)) {
                            Vector3 t = ed.orbit.target;
                            Result r = ed.run(std::string("add ") + kAdd[i] + " pos=" + fmt(snapTo(t.x, ed.snap)) + "," + fmt(kAddY[i]) + "," + fmt(snapTo(t.z, ed.snap)));
                            if (r.ok) ed.selectOnly(r.message.substr(r.message.rfind(' ') + 1));
                        }
                    if (IsKeyPressed(KEY_LEFT_BRACKET) || IsKeyPressed(KEY_RIGHT_BRACKET)) {
                        int n = int(ed.scene.entities.size());
                        if (n) {
                            int i = ed.selected.empty() ? -1 : ed.scene.indexOf(ed.selected);
                            i = IsKeyPressed(KEY_RIGHT_BRACKET) ? (i + 1) % n : (i <= 0 ? n - 1 : i - 1);
                            ed.selectOnly(ed.scene.entities[size_t(i)].name);
                        }
                    }
                    std::vector<std::string> names = ed.all();
                    if (!names.empty()) {
                        auto fv = [&](float x, float y, float z) { return fmt(x) + "," + fmt(y) + "," + fmt(z); };
                        float s = step();
                        for (const std::string& n : names) {
                            if (key(KEY_LEFT)) ed.run("move " + n + " " + fv(-s, 0, 0), false);
                            if (key(KEY_RIGHT)) ed.run("move " + n + " " + fv(s, 0, 0), false);
                            if (key(KEY_UP)) ed.run("move " + n + " " + fv(0, 0, -s), false);
                            if (key(KEY_DOWN)) ed.run("move " + n + " " + fv(0, 0, s), false);
                            if (key(KEY_PAGE_UP)) ed.run("move " + n + " " + fv(0, s, 0), false);
                            if (key(KEY_PAGE_DOWN)) ed.run("move " + n + " " + fv(0, -s, 0), false);
                            if (key(KEY_COMMA)) ed.run("rotate " + n + " 0," + fmt(shift ? -5.0f : -15.0f) + ",0", false);
                            if (key(KEY_PERIOD)) ed.run("rotate " + n + " 0," + fmt(shift ? 5.0f : 15.0f) + ",0", false);
                            if (key(KEY_MINUS)) ed.run("scale " + n + " 0.9", false);
                            if (key(KEY_EQUAL)) ed.run("scale " + n + " 1.1", false);
                        }
                        if (IsKeyPressed(KEY_DELETE)) { for (const std::string& n : names) ed.run("delete " + n); ed.selected.clear(); ed.others.clear(); }
                        else if (ctrl && IsKeyPressed(KEY_D)) {
                            std::vector<std::string> made;
                            for (const std::string& n : names) { Result r = ed.run("duplicate " + n); if (r.ok) made.push_back(r.message.substr(r.message.rfind(' ') + 1)); }
                            ed.selected.clear(); ed.others.clear();
                            for (auto& n : made) ed.toggle(n);
                        } else if (IsKeyPressed(KEY_F)) { if (Entity* e = ed.sel()) ed.orbit.target = e->pos; }
                    }
                }

                // ---- mouse: camera ----
                if (!overUI || IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
                    Vector2 d = GetMouseDelta();
                    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) { ed.orbit.yaw += d.x * 0.01f; ed.orbit.pitch = std::clamp(ed.orbit.pitch + d.y * 0.01f, -1.5f, 1.5f); }
                    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
                        Vector3 pos = ed.orbit.position();
                        Vector3 fwd = Vector3Normalize(Vector3Subtract(ed.orbit.target, pos));
                        Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, {0, 1, 0}));
                        Vector3 up = Vector3CrossProduct(right, fwd);
                        float k = ed.orbit.dist * 0.0016f;
                        ed.orbit.target = Vector3Add(ed.orbit.target, Vector3Add(Vector3Scale(right, -d.x * k), Vector3Scale(up, d.y * k)));
                    }
                    float wheel = GetMouseWheelMove();
                    if (wheel != 0 && !overUI) ed.orbit.dist = std::clamp(ed.orbit.dist * std::pow(0.9f, wheel), 0.8f, 200.0f);
                }

                // ---- gizmos ----
                bool gizmoBusy = false;
                if (Entity* ge = ed.sel()) {
                    Camera3D gc{ed.orbit.position(), ed.orbit.target, {0, 1, 0}, ed.scene.env.camFov, CAMERA_PERSPECTIVE};
                    Ray gr = GetScreenToWorldRay(mouse, gc);
                    const Vector3 c = ge->pos;
                    const float L = gizmoLen(gc.position, c);
                    auto hit = [&](int& axis, Drag& kind) {   // nearest handle under the mouse for the current mode
                        axis = -1; kind = Drag::None;
                        if (overUI) return;
                        float best = 1e9f;
                        if (ed.mode == Mode::Rotate) {
                            for (int a = 0; a < 3; ++a) {
                                Vector3 p;
                                if (!rayPlane(gr, c, kAxisDir[a], p)) continue;
                                float err = std::fabs(Vector3Distance(p, c) - L * 0.85f);
                                if (err < 0.07f * L && err < best) { best = err; axis = a; kind = Drag::Rotate; }
                            }
                        } else {
                            for (int a = 0; a < 3; ++a) {
                                float d, sp = rayAxis(gr, c, kAxisDir[a], d);
                                if (sp > 0.0f && sp < L * 1.15f && d < 0.07f * L && d < best) { best = d; axis = a; kind = ed.mode == Mode::Move ? Drag::Move : Drag::ScaleAxis; }
                            }
                            if (ed.mode == Mode::Scale) {   // the centre cube: uniform scale
                                float d, sp = rayAxis(gr, c, Vector3Normalize(Vector3Subtract(c, gc.position)), d);
                                (void)sp;
                                Vector3 toC = Vector3Subtract(c, gr.position);
                                float along = Vector3DotProduct(toC, gr.direction);
                                float off = Vector3Length(Vector3Subtract(toC, Vector3Scale(gr.direction, along)));
                                if (along > 0 && off < 0.12f * L && best > 0.12f * L) { axis = 3; kind = Drag::ScaleUniform; }
                            }
                        }
                    };
                    if (ed.drag == Drag::None) {
                        Drag k; hit(ed.hoverAxis, k);
                        if (ed.hoverAxis >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                            ed.drag = k; ed.dragAxis = ed.hoverAxis; ed.dragCenter = c;
                            ed.dragOrig.clear();
                            for (const std::string& n : ed.all()) if (Entity* e = ed.scene.find(n)) ed.dragOrig.push_back(*e);
                            if (k == Drag::Move || k == Drag::ScaleAxis) { float d; ed.dragS0 = rayAxis(gr, c, kAxisDir[ed.dragAxis], d); }
                            else if (k == Drag::Rotate) { Vector3 p; ed.dragS0 = rayPlane(gr, c, kAxisDir[ed.dragAxis], p) ? ringAngle(p, c, ed.dragAxis) : 0; }
                            else { Vector3 p; ed.dragS0 = rayPlane(gr, c, Vector3Normalize(Vector3Subtract(c, gc.position)), p) ? Vector3Distance(p, c) : 1; }
                        }
                    }
                    if (ed.drag != Drag::None) {
                        gizmoBusy = true;
                        const int ax = ed.dragAxis;
                        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                            // live preview on every selected entity, relative to the state at grab time
                            for (const Entity& o : ed.dragOrig) {
                                Entity* e = ed.scene.find(o.name);
                                if (!e) continue;
                                *e = o;
                                if (ed.drag == Drag::Move) {
                                    float d, sp = rayAxis(gr, ed.dragCenter, kAxisDir[ax], d);
                                    float v = axisOf(ed.dragCenter, ax) + (sp - ed.dragS0);
                                    if (!shift) v = snapTo(v, ed.snap);
                                    setAxis(e->pos, ax, axisOf(o.pos, ax) + (v - axisOf(ed.dragCenter, ax)));
                                } else if (ed.drag == Drag::Rotate) {
                                    Vector3 p;
                                    if (rayPlane(gr, ed.dragCenter, kAxisDir[ax], p)) {
                                        float dlt = wrap180(ringAngle(p, ed.dragCenter, ax) - ed.dragS0);
                                        if (!shift) dlt = snapTo(dlt, 15.0f);
                                        setAxis(e->rot, ax, axisOf(o.rot, ax) + dlt);
                                    }
                                } else if (ed.drag == Drag::ScaleAxis) {
                                    float d, sp = rayAxis(gr, ed.dragCenter, kAxisDir[ax], d);
                                    float ratio = std::clamp(std::fabs(sp) / std::max(std::fabs(ed.dragS0), 0.05f), 0.05f, 50.0f);
                                    float v = axisOf(o.scale, ax) * ratio;
                                    if (!shift) v = std::max(0.05f, snapTo(v, 0.05f));
                                    setAxis(e->scale, ax, v);
                                } else {
                                    Vector3 p;
                                    if (rayPlane(gr, ed.dragCenter, Vector3Normalize(Vector3Subtract(ed.dragCenter, gc.position)), p)) {
                                        float ratio = std::clamp(Vector3Distance(p, ed.dragCenter) / std::max(ed.dragS0, 0.05f), 0.05f, 50.0f);
                                        e->scale = {o.scale.x * ratio, o.scale.y * ratio, o.scale.z * ratio};
                                        if (!shift) { e->scale.x = std::max(0.05f, snapTo(e->scale.x, 0.05f)); e->scale.y = std::max(0.05f, snapTo(e->scale.y, 0.05f)); e->scale.z = std::max(0.05f, snapTo(e->scale.z, 0.05f)); }
                                    }
                                }
                            }
                        } else {
                            // released: restore, then commit each change as one undoable command
                            std::vector<std::pair<std::string, Entity>> finals;
                            for (const Entity& o : ed.dragOrig) if (Entity* e = ed.scene.find(o.name)) { finals.push_back({o.name, *e}); *e = o; }
                            for (auto& [n, f] : finals) {
                                const Entity* o = nullptr;
                                for (const Entity& q : ed.dragOrig) if (q.name == n) o = &q;
                                if (!o) continue;
                                std::string cmd = "set " + n;
                                if (f.pos.x != o->pos.x || f.pos.y != o->pos.y || f.pos.z != o->pos.z) cmd += " pos=" + fmt3p(f.pos);
                                if (f.rot.x != o->rot.x || f.rot.y != o->rot.y || f.rot.z != o->rot.z) cmd += " rot=" + fmt3p(f.rot);
                                if (f.scale.x != o->scale.x || f.scale.y != o->scale.y || f.scale.z != o->scale.z) cmd += " scale=" + fmt3p(f.scale);
                                if (cmd != "set " + n) ed.run(cmd, false);
                            }
                            ed.drag = Drag::None; ed.dragAxis = -1;
                        }
                    }
                } else { ed.hoverAxis = ed.dragAxis = -1; ed.drag = Drag::None; }

                // ---- mouse: selection ----
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !gizmoBusy) {
                    if (inRect(mouse, 8, 8, leftW, float(sh) - consoleH - 16)) {
                        int row = int((mouse.y - 8 - 40 + ed.listScroll) / 16);
                        if (row >= 0 && row < int(ed.scene.entities.size())) { const std::string& n = ed.scene.entities[size_t(row)].name; if (shift) ed.toggle(n); else ed.selectOnly(n); }
                    } else if (!overUI) {
                        Camera3D cam{ed.orbit.position(), ed.orbit.target, {0, 1, 0}, ed.scene.env.camFov, CAMERA_PERSPECTIVE};
                        Ray r = GetScreenToWorldRay(mouse, cam);
                        float t;
                        int hit = ed.scene.pick({r.position, r.direction}, t);
                        if (hit >= 0) { const std::string& n = ed.scene.entities[size_t(hit)].name; if (shift) ed.toggle(n); else ed.selectOnly(n); }
                        else if (!shift) ed.selectOnly("");
                    }
                }
                if (inRect(mouse, 8, 8, leftW, float(sh) - consoleH - 16)) {
                    ed.listScroll -= GetMouseWheelMove() * 48;
                    float maxScroll = std::max(0.0f, float(ed.scene.entities.size()) * 16 - (float(sh) - 140));
                    ed.listScroll = std::clamp(ed.listScroll, 0.0f, maxScroll);
                }
            }
        }

        // ---------------------------------------------------------------- draw
        Camera3D cam;
        if (ed.play) {
            Vector3 eye{ed.walker.pos.x, ed.walker.pos.y + ed.walker.eye, ed.walker.pos.z};
            float cp = std::cos(ed.pPitch);
            Vector3 dir{-std::sin(ed.pYaw) * cp, std::sin(ed.pPitch), -std::cos(ed.pYaw) * cp};
            cam = {eye, Vector3Add(eye, dir), {0, 1, 0}, 70.0f, CAMERA_PERSPECTIVE};
        } else {
            cam = {renderMode ? ed.scene.env.camPos : ed.orbit.position(), renderMode ? ed.scene.env.camTarget : ed.orbit.target, {0, 1, 0}, ed.scene.env.camFov, CAMERA_PERSPECTIVE};
        }
        if (renderMode && frame == 3) TakeScreenshot(renderOut.c_str());

        BeginDrawing();
        sr.applyEnvironment(ed.scene);
        BeginMode3D(cam);
        if (!ed.play && ed.showGrid) SceneRenderer::drawGrid(20, 1);
        sr.drawEntities(ed.scene, !ed.play);
        if (!ed.play) {
            for (const std::string& n : ed.all()) if (Entity* e = ed.scene.find(n)) {
                bool primary = n == ed.selected;
                SceneRenderer::drawOutline(*e, primary ? Color{255, 210, 60, 255} : Color{255, 140, 40, 255}, e->kind == Kind::Mesh ? ed.scene.model(e->file) : nullptr);
                if (primary && e->kind == Kind::Light) DrawSphereWires(e->pos, e->range, 10, 16, {120, 100, 40, 255});
            }
        }
        EndMode3D();

        if (!renderMode && !ed.play) if (Entity* e = ed.sel()) {   // the active gizmo, over everything
            BeginMode3DOverlay(cam);
            const float L = gizmoLen(cam.position, e->pos);
            auto handleCol = [&](int a) { return (Drag(a == ed.dragAxis ? 1 : 0) != Drag::None && ed.drag != Drag::None && a == ed.dragAxis) || a == ed.hoverAxis ? kHot : kAxisCol[a]; };
            if (ed.mode == Mode::Rotate) {
                for (int a = 0; a < 3; ++a) {
                    Color c = handleCol(a);
                    Vector3 u = kAxisDir[(a + 1) % 3], v = kAxisDir[(a + 2) % 3];
                    Vector3 prev = Vector3Add(e->pos, Vector3Scale(u, L * 0.85f));
                    for (int i = 1; i <= 48; ++i) {
                        float t = 2 * PI * float(i) / 48.0f;
                        Vector3 p = Vector3Add(e->pos, Vector3Add(Vector3Scale(u, std::cos(t) * L * 0.85f), Vector3Scale(v, std::sin(t) * L * 0.85f)));
                        DrawLine3D(prev, p, c); prev = p;
                    }
                }
            } else {
                for (int a = 0; a < 3; ++a) {
                    Color c = handleCol(a);
                    Vector3 tip = Vector3Add(e->pos, Vector3Scale(kAxisDir[a], L));
                    Vector3 u = kAxisDir[(a + 1) % 3], v = kAxisDir[(a + 2) % 3];
                    for (int i = -2; i <= 2; ++i)
                        for (int j = -2; j <= 2; ++j) {
                            if (std::abs(i) + std::abs(j) > 3) continue;
                            Vector3 off = Vector3Add(Vector3Scale(u, float(i) * 0.006f * L), Vector3Scale(v, float(j) * 0.006f * L));
                            DrawLine3D(Vector3Add(e->pos, off), Vector3Add(tip, off), c);
                        }
                    float tipSize = ed.mode == Mode::Scale ? 0.1f : 0.07f;
                    Vector3 box = ed.mode == Mode::Scale ? Vector3{tipSize * L * 2, tipSize * L * 2, tipSize * L * 2}
                                                          : Vector3Add(Vector3Scale(kAxisDir[a], 0.12f * L), Vector3{0.07f * L, 0.07f * L, 0.07f * L});
                    DrawCubeV(tip, box, c);
                }
                if (ed.mode == Mode::Scale) DrawCubeV(e->pos, {0.16f * L, 0.16f * L, 0.16f * L}, (ed.drag == Drag::ScaleUniform || ed.hoverAxis == 3) ? kHot : Color{230, 230, 235, 255});
            }
            EndMode3D();
        }

        if (ed.play) {
            // crosshair + HUD
            DrawLine(sw / 2 - 8, sh / 2, sw / 2 + 8, sh / 2, {255, 255, 255, 200}); DrawLine(sw / 2, sh / 2 - 8, sw / 2, sh / 2 + 8, {255, 255, 255, 200});
            panel(10, 10, 360, 56);
            DrawText("PLAY-TEST   WASD move   Space jump   Shift run   Esc exit", 20, 18, 12, {255, 210, 60, 255});
            DrawText(TextFormat("pos %.1f, %.1f, %.1f   %s", double(ed.walker.pos.x), double(ed.walker.pos.y), double(ed.walker.pos.z), ed.walker.onGround ? "on ground" : "airborne"), 20, 36, 12, {225, 228, 235, 255});
            int y = 76;
            for (const std::string& n : ed.inTriggers) {
                const Entity* te = ed.scene.find(n);
                std::string line = "in trigger: " + n;
                if (te) for (auto& kv : te->props) line += "  " + kv.first + "=" + kv.second;
                DrawRectangle(10, y - 2, MeasureText(line.c_str(), 12) + 16, 18, {12, 14, 20, 215});
                DrawText(line.c_str(), 18, y, 12, {120, 230, 150, 255});
                y += 20;
            }
        } else {
            // left: entity list
            panel(8, 8, leftW, float(sh) - consoleH - 16);
            const char* modeName = ed.mode == Mode::Move ? "move" : ed.mode == Mode::Rotate ? "rotate" : "scale";
            DrawText(TextFormat("ENTITIES (%d)  %s  snap %s", int(ed.scene.entities.size()), modeName, fmt(ed.snap).c_str()), 18, 16, 12, {255, 210, 60, 255});
            DrawText("[H] help  [Tab] console  [P] play", 18, 33, 12, {140, 146, 160, 255});
            for (size_t i = 0; i < ed.scene.entities.size(); ++i) {
                const Entity& e = ed.scene.entities[i];
                float y = 8 + 40 + float(i) * 16 - ed.listScroll;
                if (y < 44 || y > float(sh) - consoleH - 24) continue;
                if (ed.isSelected(e.name)) DrawRectangle(12, int(y) - 1, int(leftW) - 8, 16, e.name == ed.selected ? Color{60, 90, 150, 255} : Color{90, 70, 40, 255});
                DrawRectangle(18, int(y) + 3, 8, 8, e.color);
                DrawText(TextFormat("%-8s %s%s", kindName(e.kind), e.name.c_str(), e.visible ? "" : " (hidden)"), 32, int(y), 12, e.visible ? Color{225, 228, 235, 255} : Color{120, 124, 135, 255});
            }

            // right: properties of the primary selection
            if (Entity* e = ed.sel()) {
                float x = float(sw) - rightW - 8;
                panel(x, 8, rightW, 290);
                int tx = int(x) + 12, ty = 16;
                DrawText(TextFormat("%s  [%s]%s", e->name.c_str(), kindName(e->kind), ed.others.empty() ? "" : TextFormat("  +%d", int(ed.others.size()))), tx, ty, 12, {255, 210, 60, 255});
                auto row = [&](const char* k, const std::string& v) { ty += 18; DrawText(k, tx, ty, 12, {140, 146, 160, 255}); DrawText(v.c_str(), tx + 70, ty, 12, {225, 228, 235, 255}); };
                row("pos", fmt3(e->pos));
                if (e->kind != Kind::Light && e->kind != Kind::Marker) { row("rot", fmt3(e->rot)); row("scale", fmt3(e->scale)); }
                row("color", TextFormat("%d, %d, %d", e->color.r, e->color.g, e->color.b));
                DrawRectangle(tx + 70 + 100, ty + 1, 14, 12, e->color);
                if (e->kind == Kind::Light) { row("range", fmt(e->range)); row("intensity", fmt(e->intensity)); }
                if (isBrush(e->kind)) { row("texture", e->texture.empty() ? "(none)" : fs::path(e->texture).filename().string()); if (!e->texture.empty()) row("tile", fmt(e->tileU) + ", " + fmt(e->tileV)); row("solid", e->solid ? "yes" : "no"); }
                if (e->kind == Kind::Mesh) row("file", fs::path(e->file).filename().string());
                for (auto& kv : e->props) row(("." + kv.first).substr(0, 9).c_str(), kv.second);
                row("visible", e->visible ? "yes" : "no");
                DrawText(TextFormat("set %s pos=0,1,0", e->name.c_str()), tx, ty + 24, 12, {120, 200, 255, 255});
            }
        }

        // bottom: log + console
        double now = GetTime();
        int ly = sh - int(consoleH) - 4;
        int shown = 0;
        for (auto it = ed.log.rbegin(); it != ed.log.rend() && shown < 10; ++it) {
            if (now - it->time > 8.0 && !ed.consoleFocus) break;
            std::string line = it->text.substr(0, it->text.find('\n'));
            ly -= 16;
            Color c = it->ok ? Color{190, 220, 190, 255} : Color{255, 130, 120, 255};
            int lx = ed.play ? 18 : int(leftW) + 18;
            DrawRectangle(lx, ly, MeasureText(line.c_str(), 12) + 8, 16, {12, 14, 20, 190});
            DrawText(line.c_str(), lx + 4, ly, 12, c);
            ++shown;
        }
        if (!ed.play) {
            DrawRectangle(0, sh - int(consoleH), sw, int(consoleH), {12, 14, 20, 235});
            if (ed.consoleFocus) DrawText(TextFormat("> %s%s", ed.input.c_str(), (int(now * 2) % 2) ? "_" : " "), 12, sh - int(consoleH) + 6, 12, {255, 255, 255, 255});
            else DrawText(TextFormat("%s%s   (Tab or / to type a command)", fs::path(ed.path).filename().string().c_str(), ed.holdSave ? "  [NOT SAVING: file has errors]" : ""),
                          12, sh - int(consoleH) + 6, 12, ed.holdSave ? Color{255, 130, 120, 255} : Color{140, 146, 160, 255});
            if (ed.showHelp) {
                int hw = MeasureText("PLAY    P: walk the map in first person (WASD, Space, Shift run, mouse look; triggers report events; Esc/P exits)", 12) + 32;
                panel(float(sw) / 2 - float(hw) / 2, 60, float(hw), 150);
                DrawText(kHelp, sw / 2 - hw / 2 + 16, 72, 12, {225, 228, 235, 255});
            }
        }
        EndDrawing();
        ++frame;
        if (renderMode && frame > 4) break;
    }
    CloseWindow();
    return 0;
}
