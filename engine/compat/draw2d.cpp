// 2D shapes, textured helpers and collision built on the compat primitives.
#include "compat/raylib.hpp"
#include <algorithm>
#include <cmath>

namespace foundry::compat {

// ---- textured helpers: all funnel into DrawTexturePro (batched sprites) ----
void DrawTexture(Texture2D t, int x, int y, Color tint) { DrawTextureV(t, {float(x), float(y)}, tint); }
void DrawTextureV(Texture2D t, Vector2 p, Color tint) { DrawTextureEx(t, p, 0.0f, 1.0f, tint); }
void DrawTextureEx(Texture2D t, Vector2 p, float rot, float scale, Color tint) {
    DrawTexturePro(t, {0, 0, float(t.width), float(t.height)}, {p.x, p.y, float(t.width) * scale, float(t.height) * scale}, {0, 0}, rot, tint);
}
void DrawTextureRec(Texture2D t, Rectangle src, Vector2 p, Color tint) {
    DrawTexturePro(t, src, {p.x, p.y, std::fabs(src.width), std::fabs(src.height)}, {0, 0}, 0.0f, tint);
}

// ---- shapes ----
void DrawPixel(int x, int y, Color c) { DrawRectangle(x, y, 1, 1, c); }
void DrawPixelV(Vector2 p, Color c) { DrawRectangle(int(p.x), int(p.y), 1, 1, c); }
void DrawRectangleLines(int x, int y, int w, int h, Color c) { DrawRectangleLinesEx({float(x), float(y), float(w), float(h)}, 1.0f, c); }
void DrawRectanglePro(Rectangle r, Vector2 o, float rot, Color c) {
    const float cs = std::cos(rot * DEG2RAD), sn = std::sin(rot * DEG2RAD);
    auto at = [&](float dx, float dy) { return Vector2{r.x + dx * cs - dy * sn, r.y + dx * sn + dy * cs}; };
    Vector2 tl = at(-o.x, -o.y), tr = at(-o.x + r.width, -o.y), bl = at(-o.x, -o.y + r.height), br = at(-o.x + r.width, -o.y + r.height);
    DrawTriangle(tl, bl, br, c); DrawTriangle(tl, br, tr, c);
}
void DrawEllipse(int cx, int cy, float rx, float ry, Color c) {
    const int n = std::max(16, int(std::max(rx, ry) * 0.8f) + 16);
    for (int i = 0; i < n; ++i) {
        float a0 = 2 * PI * float(i) / float(n), a1 = 2 * PI * float(i + 1) / float(n);
        DrawTriangle({float(cx), float(cy)}, {float(cx) + std::cos(a0) * rx, float(cy) + std::sin(a0) * ry},
                     {float(cx) + std::cos(a1) * rx, float(cy) + std::sin(a1) * ry}, c);
    }
}
void DrawEllipseLines(int cx, int cy, float rx, float ry, Color c) {
    const int n = std::max(24, int(std::max(rx, ry) * 0.8f) + 24);
    for (int i = 0; i < n; ++i) {
        float a0 = 2 * PI * float(i) / float(n), a1 = 2 * PI * float(i + 1) / float(n);
        DrawLineV({float(cx) + std::cos(a0) * rx, float(cy) + std::sin(a0) * ry}, {float(cx) + std::cos(a1) * rx, float(cy) + std::sin(a1) * ry}, c);
    }
}
void DrawCircleSector(Vector2 c, float r, float a0, float a1, int segs, Color col) {
    if (a1 < a0) std::swap(a0, a1);
    const int n = std::max(segs, 4);
    for (int i = 0; i < n; ++i) {
        float t0 = (a0 + (a1 - a0) * float(i) / float(n)) * DEG2RAD, t1 = (a0 + (a1 - a0) * float(i + 1) / float(n)) * DEG2RAD;
        DrawTriangle(c, {c.x + std::cos(t0) * r, c.y + std::sin(t0) * r}, {c.x + std::cos(t1) * r, c.y + std::sin(t1) * r}, col);
    }
}
void DrawPoly(Vector2 c, int sides, float r, float rot, Color col) {
    if (sides < 3) return;
    for (int i = 0; i < sides; ++i) {
        float a0 = (rot + 360.0f * float(i) / float(sides)) * DEG2RAD, a1 = (rot + 360.0f * float(i + 1) / float(sides)) * DEG2RAD;
        DrawTriangle(c, {c.x + std::cos(a0) * r, c.y + std::sin(a0) * r}, {c.x + std::cos(a1) * r, c.y + std::sin(a1) * r}, col);
    }
}
void DrawPolyLines(Vector2 c, int sides, float r, float rot, Color col) {
    if (sides < 3) return;
    for (int i = 0; i < sides; ++i) {
        float a0 = (rot + 360.0f * float(i) / float(sides)) * DEG2RAD, a1 = (rot + 360.0f * float(i + 1) / float(sides)) * DEG2RAD;
        DrawLineV({c.x + std::cos(a0) * r, c.y + std::sin(a0) * r}, {c.x + std::cos(a1) * r, c.y + std::sin(a1) * r}, col);
    }
}
void DrawLineStrip(const Vector2* pts, int n, Color c) { for (int i = 0; i + 1 < n; ++i) DrawLineV(pts[i], pts[i + 1], c); }
void DrawLineBezier(Vector2 a, Vector2 b, float thick, Color c) {
    const int n = 24;
    Vector2 prev = a;
    for (int i = 1; i <= n; ++i) {   // an S-curve: control points at the horizontal midpoint, like raylib's cubic Bezier
        float t = float(i) / float(n), u = 1 - t, mx = (a.x + b.x) * 0.5f;
        Vector2 p{u * u * u * a.x + 3 * u * u * t * mx + 3 * u * t * t * mx + t * t * t * b.x,
                  u * u * u * a.y + 3 * u * u * t * a.y + 3 * u * t * t * b.y + t * t * t * b.y};
        DrawLineEx(prev, p, thick, c); prev = p;
    }
}
void DrawTriangleLines(Vector2 a, Vector2 b, Vector2 c, Color col) { DrawLineV(a, b, col); DrawLineV(b, c, col); DrawLineV(c, a, col); }
void DrawTriangleFan(const Vector2* p, int n, Color c) { for (int i = 1; i + 1 < n; ++i) DrawTriangle(p[0], p[i], p[i + 1], c); }

// ---- collision ----
bool CheckCollisionRecs(Rectangle a, Rectangle b) {
    return a.x < b.x + b.width && a.x + a.width > b.x && a.y < b.y + b.height && a.y + a.height > b.y;
}
bool CheckCollisionCircles(Vector2 c1, float r1, Vector2 c2, float r2) {
    float dx = c2.x - c1.x, dy = c2.y - c1.y, r = r1 + r2;
    return dx * dx + dy * dy <= r * r;
}
bool CheckCollisionCircleRec(Vector2 c, float r, Rectangle rec) {
    float cx = std::clamp(c.x, rec.x, rec.x + rec.width), cy = std::clamp(c.y, rec.y, rec.y + rec.height);
    float dx = c.x - cx, dy = c.y - cy;
    return dx * dx + dy * dy <= r * r;
}
bool CheckCollisionPointCircle(Vector2 p, Vector2 c, float r) {
    float dx = p.x - c.x, dy = p.y - c.y;
    return dx * dx + dy * dy <= r * r;
}
bool CheckCollisionPointTriangle(Vector2 p, Vector2 a, Vector2 b, Vector2 c) {
    auto side = [](Vector2 p1, Vector2 p2, Vector2 p3) { return (p1.x - p3.x) * (p2.y - p3.y) - (p2.x - p3.x) * (p1.y - p3.y); };
    float d1 = side(p, a, b), d2 = side(p, b, c), d3 = side(p, c, a);
    bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(neg && pos);
}
Rectangle GetCollisionRec(Rectangle a, Rectangle b) {
    float l = std::max(a.x, b.x), t = std::max(a.y, b.y), r = std::min(a.x + a.width, b.x + b.width), bt = std::min(a.y + a.height, b.y + b.height);
    if (r <= l || bt <= t) return {0, 0, 0, 0};
    return {l, t, r - l, bt - t};
}

} // namespace foundry::compat
