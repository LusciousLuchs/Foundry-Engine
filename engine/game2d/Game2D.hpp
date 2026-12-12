#pragma once
// Game-side 2D building blocks on top of the raylib-style API: sprite sheets, frame animation, tile maps with
// tile collision, camera follow. The logic (animation, collision, cameras) is pure and unit-tested; the draw calls
// go through the batched sprite pipeline, so a whole tile map costs a few draw commands.
#include "compat/raylib.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace foundry::game2d {
using namespace foundry::compat;

// A texture cut into a grid of equally sized frames (row-major, frame 0 top-left).
struct SpriteSheet {
    Texture2D texture{};
    int frameW = 0, frameH = 0, columns = 1, rows = 1;
    SpriteSheet() = default;
    SpriteSheet(Texture2D t, int fw, int fh) : texture(t), frameW(fw), frameH(fh), columns(fw > 0 ? t.width / fw : 1), rows(fh > 0 ? t.height / fh : 1) {}
    int frameCount() const { return columns * rows; }
    Rectangle frame(int i) const {
        i = std::clamp(i, 0, std::max(0, frameCount() - 1));
        return {float((i % columns) * frameW), float((i / columns) * frameH), float(frameW), float(frameH)};
    }
    // origin is the pivot inside the frame in pixels; flipX mirrors horizontally.
    void draw(int frameIndex, Vector2 position, Vector2 origin = {0, 0}, float rotation = 0, float scale = 1, bool flipX = false, Color tint = WHITE) const {
        Rectangle src = frame(frameIndex);
        if (flipX) src.width = -src.width;
        DrawTexturePro(texture, src, {position.x, position.y, float(frameW) * scale, float(frameH) * scale}, {origin.x * scale, origin.y * scale}, rotation, tint);
    }
};

// Plays frames [first, last] at `fps`. Deterministic: advance with update(dt).
struct Animation {
    int first = 0, last = 0;
    float fps = 8;
    bool loop = true;
};
struct AnimPlayer {
    Animation anim;
    float time = 0;
    bool finished = false;
    void play(const Animation& a, bool restart = false) {
        if (restart || a.first != anim.first || a.last != anim.last || a.fps != anim.fps || a.loop != anim.loop) { anim = a; time = 0; finished = false; }
    }
    void update(float dt) {
        if (finished) return;
        time += dt;
        const int n = anim.last - anim.first + 1;
        if (!anim.loop && time * anim.fps >= float(n)) { time = float(n) / anim.fps; finished = true; }
    }
    int frame() const {
        const int n = std::max(1, anim.last - anim.first + 1);
        int k = int(std::floor(time * anim.fps));
        k = anim.loop ? ((k % n) + n) % n : std::min(k, n - 1);
        return anim.first + k;
    }
};

// A grid of tile ids. id 0 = empty; ids >= 1 index the sprite sheet (frame id-1). `solid` decides collision.
struct TileMap {
    int width = 0, height = 0;
    float tileSize = 16;
    std::vector<int> tiles;
    std::vector<bool> solid;   // indexed by tile id; ids beyond the vector are not solid
    TileMap() = default;
    TileMap(int w, int h, float size) : width(w), height(h), tileSize(size), tiles(size_t(w) * size_t(h), 0) {}
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    int at(int x, int y) const { return inside(x, y) ? tiles[size_t(y) * size_t(width) + size_t(x)] : 0; }
    void set(int x, int y, int id) { if (inside(x, y)) tiles[size_t(y) * size_t(width) + size_t(x)] = id; }
    void setSolid(int id, bool s = true) { if (id >= 0) { if (size_t(id) >= solid.size()) solid.resize(size_t(id) + 1, false); solid[size_t(id)] = s; } }
    bool isSolidId(int id) const { return id > 0 && size_t(id) < solid.size() && solid[size_t(id)]; }
    // Outside the map counts as solid so nothing leaves it.
    bool isSolidAt(int x, int y) const { return !inside(x, y) || isSolidId(at(x, y)); }
    Rectangle bounds() const { return {0, 0, float(width) * tileSize, float(height) * tileSize}; }

    bool overlapsSolid(Rectangle r) const {
        int x0 = int(std::floor(r.x / tileSize)), x1 = int(std::floor((r.x + r.width - 1e-4f) / tileSize));
        int y0 = int(std::floor(r.y / tileSize)), y1 = int(std::floor((r.y + r.height - 1e-4f) / tileSize));
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) if (isSolidAt(x, y)) return true;
        return false;
    }

    struct Move { Rectangle rect; bool hitX = false, hitY = false, onGround = false; };
    // Moves `r` by `delta`, one axis at a time, stopping flush against solid tiles. Works for any speed (it steps
    // through tiles rather than jumping them).
    Move moveAndCollide(Rectangle r, Vector2 delta) const {
        Move m{r};
        auto axis = [&](bool horizontal, float d) {
            if (d == 0) return;
            const float maxStep = tileSize * 0.5f;
            int steps = std::max(1, int(std::ceil(std::fabs(d) / maxStep)));
            float step = d / float(steps);
            for (int i = 0; i < steps; ++i) {
                Rectangle t = m.rect;
                (horizontal ? t.x : t.y) += step;
                if (!overlapsSolid(t)) { m.rect = t; continue; }
                // snap flush against the tile we hit
                if (horizontal) {
                    m.rect.x = step > 0 ? std::floor((m.rect.x + m.rect.width + step - 1e-4f) / tileSize) * tileSize - m.rect.width
                                        : (std::floor((m.rect.x + step) / tileSize) + 1) * tileSize;
                    m.hitX = true;
                } else {
                    if (step > 0) m.onGround = true;
                    m.rect.y = step > 0 ? std::floor((m.rect.y + m.rect.height + step - 1e-4f) / tileSize) * tileSize - m.rect.height
                                        : (std::floor((m.rect.y + step) / tileSize) + 1) * tileSize;
                    m.hitY = true;
                }
                return;
            }
        };
        axis(true, delta.x);
        axis(false, delta.y);
        return m;
    }

    // Draws visible tiles only (`view` in world units). Frame = id - 1 of the sheet.
    void draw(const struct SpriteSheet& sheet, Rectangle view, Color tint = WHITE) const {
        int x0 = std::max(0, int(std::floor(view.x / tileSize))), x1 = std::min(width - 1, int(std::floor((view.x + view.width) / tileSize)));
        int y0 = std::max(0, int(std::floor(view.y / tileSize))), y1 = std::min(height - 1, int(std::floor((view.y + view.height) / tileSize)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                int id = at(x, y);
                if (id <= 0) continue;
                DrawTexturePro(sheet.texture, sheet.frame(id - 1), {float(x) * tileSize, float(y) * tileSize, tileSize, tileSize}, {0, 0}, 0, tint);
            }
    }
};

// Smoothly follows `target`; `lerp` is the fraction closed per second (frame-rate independent), clamped to `bounds` if given.
inline Camera2D followCamera(Camera2D cam, Vector2 target, float dt, float lerp = 8.0f, const Rectangle* bounds = nullptr, Vector2 screen = {0, 0}) {
    float k = 1.0f - std::exp(-lerp * dt);
    cam.target = {cam.target.x + (target.x - cam.target.x) * k, cam.target.y + (target.y - cam.target.y) * k};
    if (bounds && screen.x > 0) {
        float hw = screen.x * 0.5f / cam.zoom, hh = screen.y * 0.5f / cam.zoom;
        cam.target.x = bounds->width <= 2 * hw ? bounds->x + bounds->width * 0.5f : std::clamp(cam.target.x, bounds->x + hw, bounds->x + bounds->width - hw);
        cam.target.y = bounds->height <= 2 * hh ? bounds->y + bounds->height * 0.5f : std::clamp(cam.target.y, bounds->y + hh, bounds->y + bounds->height - hh);
    }
    return cam;
}

} // namespace foundry::game2d
