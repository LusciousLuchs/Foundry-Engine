#pragma once
// A 2D level: one tile layer (Game2D TileMap + the sprite sheet it indexes) plus free-placed objects (sprites,
// spawn points, triggers, markers). Stored as text (.fmap) so people and tools can edit it; `exec` is the same
// command language the 2D editor's console uses, so scripted edits and GUI edits behave identically.
//
//   map <w> <h> <tileSize>
//   sheet <path> <frameW> <frameH>
//   solid <id> <id> ...
//   tiles                      (then <h> rows of <w> ids, 0 = empty)
//   obj name=<n> kind=<sprite|spawn|trigger|marker> pos=x,y size=w,h rot=<deg> tex=<path> color=r,g,b,a prop.<k>=<v>
#include "Game2D.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace foundry::game2d {

struct Obj2D {
    std::string name, kind = "sprite", texture;
    Vector2 pos{0, 0}, size{16, 16};
    float rot = 0;
    Color color{255, 255, 255, 255};
    std::map<std::string, std::string> props;
    Rectangle rect() const { return {pos.x - size.x * 0.5f, pos.y - size.y * 0.5f, size.x, size.y}; }   // pos = centre
};

struct Result2D { bool ok = true, changed = false; std::string message; };

struct Map2D {
    TileMap tiles{30, 17, 16};
    std::string sheet;               // relative to the map file
    int frameW = 16, frameH = 16;
    std::vector<Obj2D> objs;

    Obj2D* find(const std::string& n) { for (auto& o : objs) if (o.name == n) return &o; return nullptr; }
    const Obj2D* find(const std::string& n) const { for (auto& o : objs) if (o.name == n) return &o; return nullptr; }
    const Obj2D* findSpawn() const { for (auto& o : objs) if (o.kind == "spawn") return &o; return nullptr; }
    std::string uniqueName(const std::string& base) const {
        if (!find(base)) return base;
        for (int i = 2;; ++i) { std::string n = base + std::to_string(i); if (!find(n)) return n; }
    }
    // topmost object containing the world point (last drawn wins); -1 if none
    int pick(Vector2 p) const {
        for (int i = int(objs.size()) - 1; i >= 0; --i) { Rectangle r = objs[size_t(i)].rect(); if (p.x >= r.x && p.y >= r.y && p.x < r.x + r.width && p.y < r.y + r.height) return i; }
        return -1;
    }
    // Objects of kind `kind` that overlap `r` (e.g. triggers under the player).
    std::vector<const Obj2D*> overlapping(Rectangle r, const std::string& kind) const {
        std::vector<const Obj2D*> v;
        for (auto& o : objs) { if (o.kind != kind) continue; Rectangle q = o.rect(); if (r.x < q.x + q.width && r.x + r.width > q.x && r.y < q.y + q.height && r.y + r.height > q.y) v.push_back(&o); }
        return v;
    }
    // 4-connected flood fill of the region containing (x,y) with `id`.
    int fill(int x, int y, int id) {
        if (!tiles.inside(x, y)) return 0;
        int from = tiles.at(x, y);
        if (from == id) return 0;
        int n = 0;
        std::vector<std::pair<int, int>> st{{x, y}};
        while (!st.empty()) {
            auto [cx, cy] = st.back(); st.pop_back();
            if (!tiles.inside(cx, cy) || tiles.at(cx, cy) != from) continue;
            tiles.set(cx, cy, id); ++n;
            st.push_back({cx + 1, cy}); st.push_back({cx - 1, cy}); st.push_back({cx, cy + 1}); st.push_back({cx, cy - 1});
        }
        return n;
    }
    // Resizes keeping the top-left content.
    void resize(int w, int h) {
        TileMap n(w, h, tiles.tileSize); n.solid = tiles.solid;
        for (int y = 0; y < std::min(h, tiles.height); ++y) for (int x = 0; x < std::min(w, tiles.width); ++x) n.set(x, y, tiles.at(x, y));
        tiles = n;
    }

    static std::string f(float v) { char b[32]; std::snprintf(b, sizeof b, "%.6g", double(v)); return b; }
    bool save(const std::string& path, std::string& err) const {
        std::ofstream o(path, std::ios::binary);
        if (!o) { err = "cannot write " + path; return false; }
        o << "# Foundry 2D map\nmap " << tiles.width << " " << tiles.height << " " << f(tiles.tileSize) << "\n";
        if (!sheet.empty()) o << "sheet " << sheet << " " << frameW << " " << frameH << "\n";
        std::string s; for (size_t i = 0; i < tiles.solid.size(); ++i) if (tiles.solid[i]) s += " " + std::to_string(i);
        if (!s.empty()) o << "solid" << s << "\n";
        o << "tiles\n";
        for (int y = 0; y < tiles.height; ++y) { for (int x = 0; x < tiles.width; ++x) o << (x ? " " : "") << tiles.at(x, y); o << "\n"; }
        for (auto& b : objs) {
            o << "obj name=" << b.name << " kind=" << b.kind << " pos=" << f(b.pos.x) << "," << f(b.pos.y) << " size=" << f(b.size.x) << "," << f(b.size.y)
              << " rot=" << f(b.rot) << " color=" << int(b.color.r) << "," << int(b.color.g) << "," << int(b.color.b) << "," << int(b.color.a);
            if (!b.texture.empty()) o << " tex=" << b.texture;
            for (auto& kv : b.props) o << " prop." << kv.first << "=" << kv.second;
            o << "\n";
        }
        return bool(o);
    }
    bool load(const std::string& path, std::string& err) {
        std::ifstream in(path, std::ios::binary);
        if (!in) { err = "cannot open " + path; return false; }
        Map2D m; m.tiles = TileMap(1, 1, 16);
        std::string line; int ln = 0, rowsLeft = 0, row = 0;
        auto fail = [&](const std::string& why) { err = path + ":" + std::to_string(ln) + ": " + why; return false; };
        while (std::getline(in, line)) {
            ++ln;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (rowsLeft > 0) {
                std::istringstream is(line);
                for (int x = 0; x < m.tiles.width; ++x) { int id; if (!(is >> id) || id < 0) return fail("bad tile row"); m.tiles.set(x, row, id); }
                ++row; --rowsLeft; continue;
            }
            std::istringstream is(line); std::string w; is >> w;
            if (w.empty() || w[0] == '#') continue;
            if (w == "map") { int tw, th; float ts; if (!(is >> tw >> th >> ts) || tw < 1 || th < 1 || tw > 4096 || th > 4096 || ts <= 0) return fail("map needs <w> <h> <tileSize>"); auto sol = m.tiles.solid; m.tiles = TileMap(tw, th, ts); m.tiles.solid = sol; }
            else if (w == "sheet") { if (!(is >> m.sheet >> m.frameW >> m.frameH) || m.frameW < 1 || m.frameH < 1) return fail("sheet needs <path> <frameW> <frameH>"); }
            else if (w == "solid") { int id; while (is >> id) m.tiles.setSolid(id); }
            else if (w == "tiles") { rowsLeft = m.tiles.height; row = 0; }
            else if (w == "obj") {
                Obj2D b; std::string t;
                while (is >> t) { auto r = setField(b, t); if (!r.empty()) return fail(r); }
                if (b.name.empty()) b.name = m.uniqueName(b.kind);
                m.objs.push_back(b);
            } else return fail("unknown line '" + w + "'");
        }
        if (rowsLeft > 0) { ln = 0; return fail("tile rows missing"); }
        *this = m;
        return true;
    }
    // "key=value" onto an object; returns an error string or "".
    static std::string setField(Obj2D& b, const std::string& t) {
        size_t eq = t.find('=');
        if (eq == std::string::npos) return "expected key=value, got '" + t + "'";
        std::string k = t.substr(0, eq), v = t.substr(eq + 1);
        auto two = [&](Vector2& out) { float a, c; if (std::sscanf(v.c_str(), "%f,%f", &a, &c) != 2) return false; out = {a, c}; return true; };
        if (k == "name") b.name = v;
        else if (k == "kind") { if (v != "sprite" && v != "spawn" && v != "trigger" && v != "marker") return "kind must be sprite|spawn|trigger|marker"; b.kind = v; }
        else if (k == "pos") { if (!two(b.pos)) return "pos needs x,y"; }
        else if (k == "size") { if (!two(b.size) || b.size.x <= 0 || b.size.y <= 0) return "size needs w,h > 0"; }
        else if (k == "rot") b.rot = float(std::atof(v.c_str()));
        else if (k == "tex") b.texture = v;
        else if (k == "color") { int r, g, bl, a = 255; if (std::sscanf(v.c_str(), "%d,%d,%d,%d", &r, &g, &bl, &a) < 3) return "color needs r,g,b[,a]"; b.color = {uint8_t(std::clamp(r, 0, 255)), uint8_t(std::clamp(g, 0, 255)), uint8_t(std::clamp(bl, 0, 255)), uint8_t(std::clamp(a, 0, 255))}; }
        else if (k.rfind("prop.", 0) == 0 && k.size() > 5) { if (v.empty()) b.props.erase(k.substr(5)); else b.props[k.substr(5)] = v; }
        else return "unknown field '" + k + "'";
        return "";
    }

    static const char* help() {
        return "commands:\n"
               "  resize <w> <h>                 map size in tiles (keeps top-left)\n"
               "  tilesize <px>                  world units per tile\n"
               "  sheet <path> <frameW> <frameH> tile sheet; tile id N = frame N-1\n"
               "  solid <id>... | unsolid <id>.. which tile ids collide\n"
               "  paint <x> <y> <id> | rect <x0> <y0> <x1> <y1> <id> | fill <x> <y> <id> | clear\n"
               "  add <kind> [name=..] pos=x,y size=w,h rot= tex= color= prop.k=v   (kind: sprite spawn trigger marker)\n"
               "  set <name> key=value...        edit an object      move <name> dx,dy\n"
               "  delete <name> | duplicate <name> | list";
    }
    Result2D exec(const std::string& line) {
        std::vector<std::string> tk; { std::istringstream is(line); std::string t; while (is >> t) tk.push_back(t); }
        if (tk.empty()) return {};
        auto num = [&](size_t i, int& out) { if (i >= tk.size()) return false; char* e; long v = std::strtol(tk[i].c_str(), &e, 10); if (*e) return false; out = int(v); return true; };
        auto bad = [](const std::string& m) { return Result2D{false, false, m}; };
        const std::string& c = tk[0];
        if (c == "help") return {true, false, help()};
        if (c == "list") { std::string s; for (auto& o : objs) s += o.name + " [" + o.kind + "] " + f(o.pos.x) + "," + f(o.pos.y) + "\n"; return {true, false, s.empty() ? "(no objects)" : s}; }
        if (c == "resize") { int w, h; if (!num(1, w) || !num(2, h) || w < 1 || h < 1 || w > 4096 || h > 4096) return bad("usage: resize <w> <h>"); resize(w, h); return {true, true, "map is " + std::to_string(w) + "x" + std::to_string(h)}; }
        if (c == "tilesize") { float s = tk.size() > 1 ? float(std::atof(tk[1].c_str())) : 0; if (s <= 0) return bad("usage: tilesize <px>"); tiles.tileSize = s; return {true, true, ""}; }
        if (c == "sheet") { int fw, fh; if (tk.size() < 4 || !num(2, fw) || !num(3, fh) || fw < 1 || fh < 1) return bad("usage: sheet <path> <frameW> <frameH>"); sheet = tk[1]; frameW = fw; frameH = fh; return {true, true, ""}; }
        if (c == "solid" || c == "unsolid") { if (tk.size() < 2) return bad("usage: solid <id>..."); for (size_t i = 1; i < tk.size(); ++i) { int id; if (!num(i, id) || id < 1) return bad("bad tile id '" + tk[i] + "'"); tiles.setSolid(id, c == "solid"); } return {true, true, ""}; }
        if (c == "paint") { int x, y, id; if (!num(1, x) || !num(2, y) || !num(3, id) || id < 0) return bad("usage: paint <x> <y> <id>"); if (!tiles.inside(x, y)) return bad("outside the map"); tiles.set(x, y, id); return {true, true, ""}; }
        if (c == "rect") { int a, b, d, e, id; if (!num(1, a) || !num(2, b) || !num(3, d) || !num(4, e) || !num(5, id) || id < 0) return bad("usage: rect <x0> <y0> <x1> <y1> <id>"); for (int y = std::min(b, e); y <= std::max(b, e); ++y) for (int x = std::min(a, d); x <= std::max(a, d); ++x) tiles.set(x, y, id); return {true, true, ""}; }
        if (c == "fill") { int x, y, id; if (!num(1, x) || !num(2, y) || !num(3, id) || id < 0) return bad("usage: fill <x> <y> <id>"); int n = fill(x, y, id); return {true, n > 0, std::to_string(n) + " tiles"}; }
        if (c == "clear") { std::fill(tiles.tiles.begin(), tiles.tiles.end(), 0); return {true, true, ""}; }
        if (c == "add") {
            if (tk.size() < 2) return bad("usage: add <kind> ...");
            Obj2D b; b.kind = tk[1];
            if (b.kind == "spawn") b.color = {80, 220, 100, 255}; else if (b.kind == "trigger") { b.color = {255, 210, 60, 255}; b.size = {32, 32}; } else if (b.kind == "marker") { b.color = {90, 150, 255, 255}; b.size = {8, 8}; }
            for (size_t i = 2; i < tk.size(); ++i) { auto r = setField(b, tk[i]); if (!r.empty()) return bad(r); }
            if (b.kind != "sprite" && b.kind != "spawn" && b.kind != "trigger" && b.kind != "marker") return bad("kind must be sprite|spawn|trigger|marker");
            b.name = b.name.empty() ? uniqueName(b.kind) : b.name;
            if (find(b.name)) return bad("'" + b.name + "' already exists");
            objs.push_back(b); return {true, true, "added " + b.name};
        }
        if (c == "set") {
            if (tk.size() < 3) return bad("usage: set <name> key=value...");
            Obj2D* o = find(tk[1]); if (!o) return bad("no object named '" + tk[1] + "'");
            Obj2D t = *o;
            for (size_t i = 2; i < tk.size(); ++i) { auto r = setField(t, tk[i]); if (!r.empty()) return bad(r); }
            if (t.name != o->name && find(t.name)) return bad("'" + t.name + "' already exists");
            *o = t; return {true, true, ""};
        }
        if (c == "move") { Obj2D* o = tk.size() > 2 ? find(tk[1]) : nullptr; float dx, dy; if (!o || std::sscanf(tk[2].c_str(), "%f,%f", &dx, &dy) != 2) return bad("usage: move <name> dx,dy"); o->pos.x += dx; o->pos.y += dy; return {true, true, ""}; }
        if (c == "delete") { for (size_t i = 0; i < objs.size(); ++i) if (tk.size() > 1 && objs[i].name == tk[1]) { objs.erase(objs.begin() + long(i)); return {true, true, "deleted " + tk[1]}; } return bad("no object named '" + (tk.size() > 1 ? tk[1] : "") + "'"); }
        if (c == "duplicate") { Obj2D* o = tk.size() > 1 ? find(tk[1]) : nullptr; if (!o) return bad("usage: duplicate <name>"); Obj2D d = *o; d.name = uniqueName(o->name); d.pos.x += tiles.tileSize; objs.push_back(d); return {true, true, "added " + d.name}; }
        return bad("unknown command '" + c + "' (try help)");
    }
};

// Platformer-style mover for play-testing a map: gravity, run, jump, tile collision. Feet-centred box.
struct Mover2D {
    Vector2 pos{0, 0}, vel{0, 0};
    Vector2 size{10, 14};
    bool onGround = false;
    Rectangle rect() const { return {pos.x - size.x * 0.5f, pos.y - size.y, size.x, size.y}; }
    void step(const TileMap& m, float moveX, bool jump, float dt) {
        const float accel = 1400.0f, maxRun = 90.0f, grav = 900.0f, jumpV = 300.0f;
        float target = moveX * maxRun;
        float dv = accel * dt;
        vel.x += std::clamp(target - vel.x, -dv, dv);
        vel.y = std::min(vel.y + grav * dt, 600.0f);
        if (jump && onGround) vel.y = -jumpV * 0.62f;
        auto r = m.moveAndCollide(rect(), {vel.x * dt, vel.y * dt});
        pos = {r.rect.x + size.x * 0.5f, r.rect.y + size.y};
        if (r.hitX) vel.x = 0;
        if (r.hitY) vel.y = 0;
        onGround = r.onGround;
    }
};

} // namespace foundry::game2d
