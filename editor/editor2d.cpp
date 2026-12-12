// 2D level editor: tile painting, free-placed sprites/spawns/triggers, play-test. Same philosophy as the 3D editor:
// every change is saved at once, the file is watched for outside edits, and a console accepts the Map2D command language.
#include "editor2d.hpp"
#include "compat/raylib.hpp"
#include "game2d/Map2D.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <map>
#include <set>

using namespace foundry::compat;
using namespace foundry::game2d;
namespace fs = std::filesystem;

namespace {

enum class Tool { Brush, Erase, Fill, Rect, Select, Place };
const char* toolName(Tool t) { switch (t) { case Tool::Brush: return "brush"; case Tool::Erase: return "erase"; case Tool::Fill: return "fill"; case Tool::Rect: return "rect"; case Tool::Select: return "select"; default: return "place"; } }
const char* kPlaceKinds[] = {"sprite", "spawn", "trigger", "marker"};

struct Log { std::string text; bool ok; double time; };

struct Ed {
    Map2D map;
    std::string path, dir;
    fs::file_time_type stamp{};
    double nextWatch = 0;
    bool holdSave = false;
    Camera2D cam{{0, 0}, {0, 0}, 0, 2};
    Tool tool = Tool::Brush;
    int tileId = 1, placeKind = 0, pickedTexIdx = 0;
    std::string selected;
    bool showSolid = false, showGrid = true, showHelp = false, console = false, snapObj = true;
    std::string input;
    std::vector<std::string> history; int histPos = -1;
    std::deque<Log> log;
    std::vector<Map2D> undo, redo;
    std::map<std::string, Texture2D> tex;
    Texture2D sheetTex{};
    std::string sheetLoaded;
    // interaction
    bool stroking = false, dragging = false, rectDrag = false;
    int rx0 = 0, ry0 = 0;
    Vector2 dragOff{};
    // play
    bool play = false;
    Mover2D mover;
    std::set<std::string> inTrig;
    float paletteScroll = 0;

    void say(const std::string& t, bool ok = true) { log.push_back({t, ok, GetTime()}); while (log.size() > 30) log.pop_front(); }
    fs::file_time_type fileStamp() const { std::error_code ec; auto t = fs::last_write_time(path, ec); return ec ? fs::file_time_type{} : t; }
    void save() {
        if (holdSave) return;
        std::string e;
        if (map.save(path, e)) stamp = fileStamp(); else say(e, false);
    }
    void snapshot() { undo.push_back(map); if (undo.size() > 100) undo.erase(undo.begin()); redo.clear(); }
    void doUndo(bool re) {
        auto& from = re ? redo : undo; auto& to = re ? undo : redo;
        if (from.empty()) { say(re ? "nothing to redo" : "nothing to undo", false); return; }
        to.push_back(map); map = from.back(); from.pop_back(); save();
    }
    Result2D run(const std::string& cmd, bool echo = true) {
        Map2D before = map;
        Result2D r = map.exec(cmd);
        if (!r.ok) { if (echo) say(r.message, false); return r; }
        if (echo && !r.message.empty()) say(r.message);
        if (r.changed) { undo.push_back(before); if (undo.size() > 100) undo.erase(undo.begin()); redo.clear(); save(); }
        return r;
    }
    void reloadIfChanged() {
        if (GetTime() < nextWatch) return;
        nextWatch = GetTime() + 0.3;
        auto t = fileStamp();
        if (t == stamp) return;
        stamp = t;
        std::string e;
        if (map.load(path, e)) { holdSave = false; say("reloaded from disk"); }
        else { holdSave = true; say("not reloaded: " + e, false); }
    }
    std::string resolve(const std::string& p) const { return fs::path(p).is_absolute() ? p : dir + p; }
    const Texture2D* texture(const std::string& name) {
        if (name.empty()) return nullptr;
        auto it = tex.find(name);
        if (it == tex.end()) {
            Texture2D t = fs::exists(resolve(name)) ? LoadTexture(resolve(name).c_str()) : Texture2D{};
            if (t.id) SetTextureFilter(t, TEXTURE_FILTER_POINT);
            it = tex.emplace(name, t).first;
        }
        return it->second.id ? &it->second : nullptr;
    }
    const Texture2D* sheet() { return texture(map.sheet); }
    int frames() { const Texture2D* t = sheet(); return t ? (t->width / std::max(1, map.frameW)) * (t->height / std::max(1, map.frameH)) : 0; }
    Vector2 world(Vector2 s) const { return GetScreenToWorld2D(s, cam); }
};

bool in(Vector2 p, float x, float y, float w, float h) { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
void panel(float x, float y, float w, float h) { DrawRectangleRounded({x, y, w, h}, 0.03f, 8, {12, 14, 20, 225}); }
Rectangle frameRect(const Ed& e, const Texture2D& t, int idx) {
    int cols = std::max(1, t.width / std::max(1, e.map.frameW));
    return {float((idx % cols) * e.map.frameW), float((idx / cols) * e.map.frameH), float(e.map.frameW), float(e.map.frameH)};
}
Color kindColor(const Obj2D& o) { return o.kind == "sprite" ? o.color : o.color; }

void drawObject(Ed& e, const Obj2D& o, bool editorView) {
    Rectangle r = o.rect();
    if (o.kind == "sprite") {
        if (const Texture2D* t = e.texture(o.texture)) DrawTexturePro(*t, {0, 0, float(t->width), float(t->height)}, {o.pos.x, o.pos.y, o.size.x, o.size.y}, {o.size.x * 0.5f, o.size.y * 0.5f}, o.rot, o.color);
        else DrawRectanglePro({o.pos.x, o.pos.y, o.size.x, o.size.y}, {o.size.x * 0.5f, o.size.y * 0.5f}, o.rot, {255, 0, 255, 200});
        return;
    }
    if (!editorView) return;
    Color c = o.color;
    if (o.kind == "spawn") { if (const Texture2D* t = e.texture(o.texture)) DrawTexturePro(*t, {0, 0, float(t->width), float(t->height)}, {o.pos.x, o.pos.y, o.size.x, o.size.y}, {o.size.x * 0.5f, o.size.y * 0.5f}, 0, {255, 255, 255, 200}); DrawRectangleLinesEx(r, 1, c); DrawLine(int(o.pos.x - 4), int(o.pos.y), int(o.pos.x + 4), int(o.pos.y), c); DrawLine(int(o.pos.x), int(o.pos.y - 4), int(o.pos.x), int(o.pos.y + 4), c); }
    else if (o.kind == "trigger") { DrawRectangleRec(r, {c.r, c.g, c.b, 40}); DrawRectangleLinesEx(r, 1, c); }
    else { DrawCircleV(o.pos, 3, c); DrawLine(int(o.pos.x - 6), int(o.pos.y), int(o.pos.x + 6), int(o.pos.y), c); }
}

} // namespace

int run2D(const Editor2DOptions& opt) {
    Ed ed;
    ed.path = opt.path;
    { size_t sl = ed.path.find_last_of("/\\"); ed.dir = sl == std::string::npos ? "" : ed.path.substr(0, sl + 1); }
    const bool renderMode = !opt.renderOut.empty();
    if (fs::exists(ed.path)) {
        std::string e;
        if (!ed.map.load(ed.path, e)) { std::fprintf(stderr, "error: %s\n", e.c_str()); return 1; }
    }
    ed.stamp = ed.fileStamp();
    int rc = 0;
    for (const std::string& c : opt.cmds) {
        Result2D r = ed.map.exec(c);
        if (!r.message.empty() && c != "list") std::printf("%s: %s\n", r.ok ? "ok" : "error", r.message.c_str());
        if (!r.ok) rc = 1;
    }
    if (rc) return rc;
    {
        std::string e;
        if (!opt.cmds.empty() && (!renderMode || opt.saveInRender) && !ed.map.save(ed.path, e)) { std::fprintf(stderr, "error: %s\n", e.c_str()); return 1; }
        ed.stamp = ed.fileStamp();
    }
    ed.selected = opt.preselect;

    InitWindow(opt.width, opt.height, (std::string("Foundry 2D Editor - ") + fs::path(ed.path).filename().string()).c_str());
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);

    const float leftW = 232, consoleH = 26;
    bool fitted = false;
    auto fit = [&]() {
        float sw = float(GetScreenWidth()) - leftW, sh = float(GetScreenHeight()) - consoleH;
        Rectangle b = ed.map.tiles.bounds();
        ed.cam.zoom = std::clamp(std::min(sw / (b.width + 32), sh / (b.height + 32)), 0.25f, 16.0f);
        if (ed.cam.zoom > 1) ed.cam.zoom = std::floor(ed.cam.zoom * 2) / 2;
        ed.cam.target = {b.width * 0.5f, b.height * 0.5f};
    };
    auto startPlay = [&]() {
        const Obj2D* sp = ed.map.findSpawn();
        ed.mover = Mover2D{};
        ed.mover.pos = sp ? Vector2{sp->pos.x, sp->pos.y + sp->size.y * 0.5f} : Vector2{ed.map.tiles.tileSize, ed.map.tiles.tileSize * 2};
        ed.play = true; ed.inTrig.clear();
        ed.say(sp ? "play: started at the spawn point" : "play: no spawn object, starting near the top-left");
    };
    if (opt.play) {
        startPlay();
        if (renderMode) { for (int i = 0; i < 90; ++i) ed.mover.step(ed.map.tiles, i > 30 ? 1.0f : 0.0f, i == 40, 1 / 60.0f); ed.cam.zoom = 3; ed.cam.target = {ed.mover.pos.x, ed.mover.pos.y - 8}; fitted = true; }
    }
    int frame = 0;

    auto editorCmd = [&](const std::string& line) {
        std::istringstream is(line); std::string a, b; is >> a >> b;
        if (a == "tool") {
            static const char* names[] = {"brush", "erase", "fill", "rect", "select", "place"};
            for (int i = 0; i < 6; ++i) if (b == names[i]) { ed.tool = Tool(i); ed.say("tool " + b); return true; }
            ed.say("usage: tool brush|erase|fill|rect|select|place", false); return true;
        }
        if (a == "tile") { ed.tileId = std::max(0, std::atoi(b.c_str())); ed.say("tile " + std::to_string(ed.tileId)); return true; }
        if (a == "play") { if (ed.play) ed.play = false; else startPlay(); return true; }
        if (a == "assets") {
            std::error_code ec; int n = 0;
            for (auto& f : fs::recursive_directory_iterator(b.empty() ? (ed.dir.empty() ? "." : ed.dir) : ed.resolve(b), ec)) {
                std::string x = f.path().extension().string();
                if (x == ".png" || x == ".jpg" || x == ".bmp" || x == ".tga") { ed.say("  " + f.path().generic_string()); if (++n >= 15) break; }
            }
            return true;
        }
        if (a == "fit") { fit(); return true; }
        return false;
    };

    while (!WindowShouldClose()) {
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        if (!fitted) { fit(); fitted = true; }
        ed.cam.offset = {leftW + (float(sw) - leftW) * 0.5f, (float(sh) - consoleH) * 0.5f};
        Vector2 mouse = GetMousePosition();
        const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        const bool overUI = in(mouse, 0, 0, leftW, float(sh)) || in(mouse, 0, float(sh) - consoleH, float(sw), consoleH);
        const float ts = ed.map.tiles.tileSize;

        if (!renderMode) {
            if (!ed.stroking && !ed.dragging) ed.reloadIfChanged();
            int ch;
            while ((ch = GetCharPressed()) != 0) { if (ed.console) ed.input += char(ch); else if (ch == '/' && !ed.play) ed.console = true; }
            if (ed.play) {
                if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_P)) { ed.play = false; ed.say("play: stopped"); }
                else {
                    float dt = std::min(GetFrameTime(), 0.05f);
                    float mx = float(IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) - float(IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT));
                    ed.mover.step(ed.map.tiles, mx, IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_W) || IsKeyPressed(KEY_UP), dt);
                    Rectangle br = ed.mover.rect();
                    if (br.y > ed.map.tiles.bounds().height + 64) { const Obj2D* sp = ed.map.findSpawn(); ed.mover.pos = sp ? sp->pos : Vector2{ts, ts}; ed.mover.vel = {0, 0}; ed.say("fell out: back to the start"); }
                    std::set<std::string> now;
                    for (const Obj2D* o : ed.map.overlapping(br, "trigger")) now.insert(o->name);
                    for (const std::string& n : now) if (!ed.inTrig.count(n)) { std::string s = "trigger enter: " + n; if (const Obj2D* o = ed.map.find(n)) for (auto& kv : o->props) s += "  " + kv.first + "=" + kv.second; ed.say(s); }
                    for (const std::string& n : ed.inTrig) if (!now.count(n)) ed.say("trigger exit: " + n);
                    ed.inTrig = now;
                    Rectangle b = ed.map.tiles.bounds();
                    ed.cam = followCamera(ed.cam, {ed.mover.pos.x, ed.mover.pos.y - 8}, dt, 8.0f, &b, {float(sw) - leftW, float(sh) - consoleH});
                }
            } else if (ed.console) {
                if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !ed.input.empty()) ed.input.pop_back();
                if (IsKeyPressed(KEY_ENTER)) {
                    if (!ed.input.empty()) { ed.say("> " + ed.input); if (!editorCmd(ed.input)) ed.run(ed.input); ed.history.push_back(ed.input); }
                    ed.input.clear(); ed.histPos = -1;
                }
                if (IsKeyPressed(KEY_UP) && !ed.history.empty()) { ed.histPos = ed.histPos < 0 ? int(ed.history.size()) - 1 : std::max(0, ed.histPos - 1); ed.input = ed.history[size_t(ed.histPos)]; }
                if (IsKeyPressed(KEY_DOWN) && ed.histPos >= 0) { ++ed.histPos; if (ed.histPos >= int(ed.history.size())) { ed.histPos = -1; ed.input.clear(); } else ed.input = ed.history[size_t(ed.histPos)]; }
                if (IsKeyPressed(KEY_ESCAPE)) ed.console = false;
            } else {
                auto rep = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
                if (IsKeyPressed(KEY_TAB)) ed.console = true;
                if (IsKeyPressed(KEY_H)) ed.showHelp = !ed.showHelp;
                if (IsKeyPressed(KEY_G)) ed.showGrid = !ed.showGrid;
                if (!ctrl && IsKeyPressed(KEY_C)) ed.showSolid = !ed.showSolid;
                if (!ctrl && IsKeyPressed(KEY_P)) startPlay();
                if (IsKeyPressed(KEY_HOME)) fit();
                if (IsKeyPressed(KEY_F12)) { TakeScreenshot("foundry_shot.ppm"); ed.say("screenshot: foundry_shot.ppm"); }
                if (ctrl && IsKeyPressed(KEY_S)) { ed.holdSave = false; ed.save(); ed.say("saved " + ed.path); }
                if (ctrl && IsKeyPressed(KEY_Z)) ed.doUndo(shift);
                if (ctrl && IsKeyPressed(KEY_Y)) ed.doUndo(true);
                if (!ctrl) {
                    static const int keys[] = {KEY_B, KEY_X, KEY_F, KEY_R, KEY_V, KEY_O};
                    for (int i = 0; i < 6; ++i) if (IsKeyPressed(keys[i])) { ed.tool = Tool(i); ed.say(std::string("tool: ") + toolName(ed.tool)); }
                    if (IsKeyPressed(KEY_K)) { ed.placeKind = (ed.placeKind + 1) % 4; ed.say(std::string("place: ") + kPlaceKinds[ed.placeKind]); }
                    int nf = ed.frames();
                    if (nf > 0 && rep(KEY_LEFT_BRACKET)) ed.tileId = ed.tileId <= 1 ? nf : ed.tileId - 1;
                    if (nf > 0 && rep(KEY_RIGHT_BRACKET)) ed.tileId = ed.tileId >= nf ? 1 : ed.tileId + 1;
                    if (IsKeyPressed(KEY_T) && ed.tileId > 0) { bool s = !ed.map.tiles.isSolidId(ed.tileId); ed.run(std::string(s ? "solid " : "unsolid ") + std::to_string(ed.tileId), false); ed.say("tile " + std::to_string(ed.tileId) + (s ? " is solid" : " is not solid")); }
                }
                // selected object keys
                if (Obj2D* o = ed.selected.empty() ? nullptr : ed.map.find(ed.selected)) {
                    float st = shift ? 1.0f : ts;
                    auto mv = [&](float dx, float dy) { char b[64]; std::snprintf(b, sizeof b, "move %s %g,%g", o->name.c_str(), double(dx), double(dy)); ed.run(b, false); };
                    if (rep(KEY_LEFT)) mv(-st, 0); if (rep(KEY_RIGHT)) mv(st, 0);
                    if (rep(KEY_UP)) mv(0, -st);   if (rep(KEY_DOWN)) mv(0, st);
                    if (IsKeyPressed(KEY_DELETE)) { ed.run("delete " + ed.selected); ed.selected.clear(); }
                    else if (ctrl && IsKeyPressed(KEY_D)) { auto r = ed.run("duplicate " + ed.selected); if (r.ok) ed.selected = r.message.substr(r.message.rfind(' ') + 1); }
                }
                // camera
                if (!overUI || IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
                    Vector2 d = GetMouseDelta();
                    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || (IsKeyDown(KEY_SPACE) && IsMouseButtonDown(MOUSE_BUTTON_LEFT)))
                        ed.cam.target = {ed.cam.target.x - d.x / ed.cam.zoom, ed.cam.target.y - d.y / ed.cam.zoom};
                    float w = GetMouseWheelMove();
                    if (w != 0 && !overUI) {
                        Vector2 before = ed.world(mouse);
                        ed.cam.zoom = std::clamp(ed.cam.zoom * std::pow(1.15f, w), 0.2f, 32.0f);
                        Vector2 after = ed.world(mouse);
                        ed.cam.target = {ed.cam.target.x + before.x - after.x, ed.cam.target.y + before.y - after.y};
                    }
                }
                // palette
                if (in(mouse, 0, 0, leftW, float(sh))) {
                    ed.paletteScroll -= GetMouseWheelMove() * 40; if (ed.paletteScroll < 0) ed.paletteScroll = 0;
                    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                        const Texture2D* t = ed.sheet();
                        if (t && mouse.y >= 150) {
                            int col = int((mouse.x - 12) / 40), row = int((mouse.y - 150 + ed.paletteScroll) / 40);
                            int idx = row * 5 + col;
                            if (col >= 0 && col < 5 && idx >= 0 && idx < ed.frames()) { ed.tileId = idx + 1; if (ed.tool == Tool::Erase || ed.tool == Tool::Select) ed.tool = Tool::Brush; }
                        }
                        // tool buttons
                        for (int i = 0; i < 6; ++i) if (in(mouse, 12 + float(i % 3) * 70, 52 + float(i / 3) * 24, 66, 20)) ed.tool = Tool(i);
                    }
                }
                // canvas
                Vector2 w = ed.world(mouse);
                int tx = int(std::floor(w.x / ts)), ty = int(std::floor(w.y / ts));
                bool canvas = !overUI && !IsKeyDown(KEY_SPACE);
                if (canvas && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    if (ed.tool == Tool::Brush || ed.tool == Tool::Erase) { ed.snapshot(); ed.stroking = true; }
                    else if (ed.tool == Tool::Fill) { ed.snapshot(); int n = ed.map.fill(tx, ty, ed.tool == Tool::Erase ? 0 : ed.tileId); if (n) ed.save(); else ed.undo.pop_back(); }
                    else if (ed.tool == Tool::Rect) { ed.rectDrag = true; ed.rx0 = tx; ed.ry0 = ty; }
                    else if (ed.tool == Tool::Select) {
                        int i = ed.map.pick(w);
                        ed.selected = i >= 0 ? ed.map.objs[size_t(i)].name : "";
                        if (i >= 0) { ed.snapshot(); ed.dragging = true; ed.dragOff = {ed.map.objs[size_t(i)].pos.x - w.x, ed.map.objs[size_t(i)].pos.y - w.y}; }
                    } else if (ed.tool == Tool::Place) {
                        float g = shift ? 1.0f : ts * 0.5f;
                        Vector2 p{std::round(w.x / g) * g, std::round(w.y / g) * g};
                        std::string k = kPlaceKinds[ed.placeKind], cmd = "add " + k + " pos=" + std::to_string(p.x) + "," + std::to_string(p.y);
                        if (k == "sprite") { cmd += " size=" + std::to_string(int(ts)) + "," + std::to_string(int(ts)); if (!ed.map.objs.empty()) { for (auto it = ed.map.objs.rbegin(); it != ed.map.objs.rend(); ++it) if (!it->texture.empty()) { cmd += " tex=" + it->texture; break; } } }
                        auto r = ed.run(cmd);
                        if (r.ok) { ed.selected = r.message.substr(r.message.rfind(' ') + 1); ed.tool = Tool::Select; }
                    }
                }
                if (ed.stroking) {
                    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                        int id = ed.tool == Tool::Erase ? 0 : ed.tileId;
                        if (ed.map.tiles.inside(tx, ty) && ed.map.tiles.at(tx, ty) != id) ed.map.tiles.set(tx, ty, id);
                    } else { ed.stroking = false; ed.save(); }
                }
                if (ed.rectDrag && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    ed.rectDrag = false; ed.snapshot();
                    for (int y = std::min(ed.ry0, ty); y <= std::max(ed.ry0, ty); ++y) for (int x = std::min(ed.rx0, tx); x <= std::max(ed.rx0, tx); ++x) ed.map.tiles.set(x, y, shift ? 0 : ed.tileId);
                    ed.save();
                }
                if (ed.dragging) {
                    if (Obj2D* o = ed.selected.empty() ? nullptr : ed.map.find(ed.selected)) {
                        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                            float g = shift ? 1.0f : ts * 0.5f;
                            o->pos = {std::round((w.x + ed.dragOff.x) / g) * g, std::round((w.y + ed.dragOff.y) / g) * g};
                        } else { ed.dragging = false; ed.save(); }
                    } else ed.dragging = false;
                }
                // eyedropper: middle-less alternative, Alt+click
                if (canvas && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT)) && ed.map.tiles.inside(tx, ty)) ed.tileId = ed.map.tiles.at(tx, ty);
            }
        }

        // -------------------------------------------------------------- draw
        if (renderMode && frame == 3) TakeScreenshot(opt.renderOut.c_str());
        BeginDrawing();
        ClearBackground(ed.play ? Color{108, 170, 230, 255} : Color{34, 38, 50, 255});
        BeginMode2D(ed.cam);
        Rectangle b = ed.map.tiles.bounds();
        if (!ed.play) DrawRectangleRec(b, {48, 54, 70, 255});
        Vector2 a = GetScreenToWorld2D({leftW, 0}, ed.cam), z = GetScreenToWorld2D({float(sw), float(sh)}, ed.cam);
        Rectangle view{a.x, a.y, z.x - a.x, z.y - a.y};
        if (const Texture2D* t = ed.sheet()) {
            SpriteSheet sheet(*t, ed.map.frameW, ed.map.frameH);
            ed.map.tiles.draw(sheet, view);
        } else for (int y = 0; y < ed.map.tiles.height; ++y) for (int x = 0; x < ed.map.tiles.width; ++x) if (ed.map.tiles.at(x, y) > 0) DrawRectangleRec({x * ts, y * ts, ts, ts}, {200, 90, 200, 255});
        for (const Obj2D& o : ed.map.objs) drawObject(ed, o, !ed.play);
        if (!ed.play) {
            if (ed.showSolid) for (int y = std::max(0, int(view.y / ts)); y <= std::min(ed.map.tiles.height - 1, int((view.y + view.height) / ts)); ++y) for (int x = std::max(0, int(view.x / ts)); x <= std::min(ed.map.tiles.width - 1, int((view.x + view.width) / ts)); ++x) if (ed.map.tiles.isSolidId(ed.map.tiles.at(x, y))) DrawRectangleRec({x * ts, y * ts, ts, ts}, {255, 60, 60, 90});
            if (ed.showGrid && ed.cam.zoom >= 1.5f) {
                for (int x = 0; x <= ed.map.tiles.width; ++x) DrawLine(int(x * ts), 0, int(x * ts), int(b.height), {255, 255, 255, 28});
                for (int y = 0; y <= ed.map.tiles.height; ++y) DrawLine(0, int(y * ts), int(b.width), int(y * ts), {255, 255, 255, 28});
            }
            DrawRectangleLinesEx(b, 1.0f / ed.cam.zoom * 1.5f, {255, 210, 60, 255});
            if (const Obj2D* so = ed.selected.empty() ? nullptr : ed.map.find(ed.selected)) { Rectangle r = so->rect(); DrawRectangleLinesEx({r.x - 1, r.y - 1, r.width + 2, r.height + 2}, 1.5f / ed.cam.zoom, {255, 235, 90, 255}); }
            // brush preview
            if (!renderMode && !overUI && !ed.console) {
                Vector2 w = ed.world(mouse); int tx = int(std::floor(w.x / ts)), ty = int(std::floor(w.y / ts));
                if (ed.tool == Tool::Brush || ed.tool == Tool::Fill || ed.tool == Tool::Rect || ed.tool == Tool::Erase) {
                    if (ed.rectDrag) { int x0 = std::min(ed.rx0, tx), y0 = std::min(ed.ry0, ty), x1 = std::max(ed.rx0, tx), y1 = std::max(ed.ry0, ty); DrawRectangleLinesEx({x0 * ts, y0 * ts, (x1 - x0 + 1) * ts, (y1 - y0 + 1) * ts}, 1.5f / ed.cam.zoom, {255, 235, 90, 255}); }
                    else {
                        if (ed.tool != Tool::Erase && ed.tileId > 0) if (const Texture2D* t = ed.sheet()) DrawTexturePro(*t, frameRect(ed, *t, ed.tileId - 1), {tx * ts, ty * ts, ts, ts}, {0, 0}, 0, {255, 255, 255, 150});
                        DrawRectangleLinesEx({tx * ts, ty * ts, ts, ts}, 1.5f / ed.cam.zoom, {255, 235, 90, 255});
                    }
                }
            }
        } else {
            Rectangle r = ed.mover.rect();
            const Obj2D* spw = ed.map.findSpawn();
            if (const Texture2D* t = spw ? ed.texture(spw->texture) : nullptr) DrawTexturePro(*t, {0, 0, float(t->width), float(t->height)}, {r.x + r.width * 0.5f - 6, r.y - 0, 12, 14}, {0, 0}, 0, WHITE);
            else DrawRectangleRec(r, {255, 120, 80, 255});
        }
        EndMode2D();

        // UI
        if (!ed.play) {
            panel(0, 0, leftW, float(sh) - consoleH);
            DrawText(TextFormat("TILES  tile %d  %s", ed.tileId, ed.map.tiles.isSolidId(ed.tileId) ? "[solid]" : ""), 12, 10, 12, {255, 210, 60, 255});
            DrawText("[H] help  [Tab] console  [P] play", 12, 28, 12, {140, 146, 160, 255});
            for (int i = 0; i < 6; ++i) {
                float x = 12 + float(i % 3) * 70, y = 52 + float(i / 3) * 24;
                DrawRectangle(int(x), int(y), 66, 20, Tool(i) == ed.tool ? Color{60, 90, 150, 255} : Color{30, 34, 46, 255});
                DrawText(toolName(Tool(i)), int(x) + 6, int(y) + 4, 12, {225, 228, 235, 255});
            }
            DrawText(TextFormat("map %dx%d  tile %g  zoom %.1f", ed.map.tiles.width, ed.map.tiles.height, double(ts), double(ed.cam.zoom)), 12, 106, 12, {160, 166, 180, 255});
            DrawText(ed.tool == Tool::Place ? TextFormat("place: %s ([K] cycles)", kPlaceKinds[ed.placeKind]) : TextFormat("%d object(s)", int(ed.map.objs.size())), 12, 124, 12, {160, 166, 180, 255});
            if (const Texture2D* t = ed.sheet()) {
                BeginScissorMode(0, 146, int(leftW), sh - 146 - int(consoleH));
                for (int i = 0; i < ed.frames(); ++i) {
                    float x = 12 + float(i % 5) * 40, y = 150 + float(i / 5) * 40 - ed.paletteScroll;
                    DrawRectangle(int(x) - 1, int(y) - 1, 38, 38, i + 1 == ed.tileId ? Color{255, 210, 60, 255} : Color{60, 64, 80, 255});
                    DrawRectangle(int(x), int(y), 36, 36, {40, 44, 58, 255});
                    DrawTexturePro(*t, frameRect(ed, *t, i), {x, y, 36, 36}, {0, 0}, 0, WHITE);
                    if (ed.map.tiles.isSolidId(i + 1)) DrawRectangle(int(x) + 28, int(y) + 1, 7, 7, {255, 70, 70, 255});
                }
                EndScissorMode();
            } else DrawText("no sheet: sheet <path> <fw> <fh>", 12, 150, 12, {255, 130, 120, 255});
            if (const Obj2D* so = ed.selected.empty() ? nullptr : ed.map.find(ed.selected)) {
                float x = float(sw) - 250, y = 8; panel(x, y, 242, 92 + float(so->props.size()) * 16);
                DrawText(TextFormat("%s  [%s]", so->name.c_str(), so->kind.c_str()), int(x) + 10, 16, 12, {255, 210, 60, 255});
                DrawText(TextFormat("pos  %g, %g", double(so->pos.x), double(so->pos.y)), int(x) + 10, 34, 12, {225, 228, 235, 255});
                DrawText(TextFormat("size %g, %g  rot %g", double(so->size.x), double(so->size.y), double(so->rot)), int(x) + 10, 50, 12, {225, 228, 235, 255});
                DrawText(TextFormat("tex  %s", so->texture.empty() ? "(none)" : fs::path(so->texture).filename().string().c_str()), int(x) + 10, 66, 12, {225, 228, 235, 255});
                int py = 82; for (auto& kv : so->props) { DrawText(TextFormat(".%s = %s", kv.first.c_str(), kv.second.c_str()), int(x) + 10, py, 12, {120, 230, 150, 255}); py += 16; }
            }
        } else {
            panel(8, 8, 330, 40);
            DrawText("PLAY-TEST   A/D move   Space jump   Esc exit", 18, 16, 12, {255, 210, 60, 255});
            DrawText(TextFormat("pos %.0f, %.0f  %s", double(ed.mover.pos.x), double(ed.mover.pos.y), ed.mover.onGround ? "on ground" : "airborne"), 18, 32, 12, {225, 228, 235, 255});
        }
        double now = GetTime(); int ly = sh - int(consoleH) - 4, shown = 0;
        for (auto it = ed.log.rbegin(); it != ed.log.rend() && shown < 10; ++it) {
            if (now - it->time > 8.0 && !ed.console) break;
            std::string line = it->text.substr(0, it->text.find('\n')); ly -= 16;
            int lx = ed.play ? 18 : int(leftW) + 10;
            DrawRectangle(lx, ly, MeasureText(line.c_str(), 12) + 8, 16, {12, 14, 20, 190});
            DrawText(line.c_str(), lx + 4, ly, 12, it->ok ? Color{190, 220, 190, 255} : Color{255, 130, 120, 255}); ++shown;
        }
        DrawRectangle(0, sh - int(consoleH), sw, int(consoleH), {12, 14, 20, 235});
        if (ed.console) DrawText(TextFormat("> %s%s", ed.input.c_str(), (int(now * 2) % 2) ? "_" : " "), 12, sh - int(consoleH) + 6, 12, WHITE);
        else DrawText(TextFormat("%s%s   (Tab or / to type a command)", fs::path(ed.path).filename().string().c_str(), ed.holdSave ? "  [NOT SAVING: file has errors]" : ""), 12, sh - int(consoleH) + 6, 12, ed.holdSave ? Color{255, 130, 120, 255} : Color{140, 146, 160, 255});
        if (ed.showHelp && !ed.play) {
            static const char* h =
                "PAINT   left drag: paint with the selected tile    pick a tile in the palette ([ ] cycles, Alt+click picks from the map)\n"
                "TOOLS   B brush  X erase  F flood fill  R rectangle (Shift = erase)  V select/move objects  O place object (K: sprite/spawn/trigger/marker)\n"
                "OBJECTS V: click to select, drag to move (Shift = free), arrows nudge, Del delete, Ctrl+D duplicate\n"
                "TILES   T: toggle the current tile solid (collision)    C: show collision    G: grid\n"
                "VIEW    wheel zoom   right/middle drag or Space+drag: pan   Home: fit map   F12: screenshot\n"
                "FILE    every change is saved at once; Ctrl+Z / Ctrl+Y undo / redo; outside edits to the file reload live\n"
                "PLAY    P: run a platformer test from the spawn object (A/D, Space); triggers log enter/exit and their props\n"
                "CONSOLE Tab or /: resize, sheet, solid, paint, rect, fill, add, set, move, delete, list, help, tool, tile, assets, play";
            int hw = MeasureText("TOOLS   B brush  X erase  F flood fill  R rectangle (Shift = erase)  V select/move objects  O place object (K: sprite/spawn/trigger/marker)", 12) + 32;
            float hx = leftW + (float(sw) - leftW - float(hw)) * 0.5f;
            panel(hx, 60, float(hw), 140); DrawText(h, int(hx) + 16, 72, 12, {225, 228, 235, 255});
        }
        EndDrawing();
        ++frame;
        if (renderMode && frame > 4) break;
    }
    CloseWindow();
    return 0;
}
