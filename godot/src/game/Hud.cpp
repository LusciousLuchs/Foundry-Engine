#include "Hud.hpp"
#include "Camera.hpp"

#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <cstdio>
#include <vector>

namespace fd {
using namespace godot;
using namespace pac;

// ============================================================ drawing kit
void FdHud::text(const char* s, float x, float y, int size, Color c) {
    if (font_.is_null()) return;
    size += 2;   // the fallback font is drawn a little larger than raylib's bitmap font for the same layout
    draw_string(font_, Vector2(x, y + float(font_->get_ascent(size))), String::utf8(s), HORIZONTAL_ALIGNMENT_LEFT, -1, size, c);
}
float FdHud::measure(const char* s, int size) {
    if (font_.is_null()) return 0;
    return font_->get_string_size(String::utf8(s), HORIZONTAL_ALIGNMENT_LEFT, -1, size + 2).x;
}
void FdHud::textC(const char* s, float x, float y, int size, Color c) { text(s, x - measure(s, size) * 0.5f, y, size, c); }
void FdHud::shadowText(const char* s, float x, float y, int size, Color c) {
    text(s, x + 1, y + 1, size, Color(0, 0, 0, c.a * 0.8f));
    text(s, x, y, size, c);
}
void FdHud::roundRect(float x, float y, float w, float h, float radius, Color c) {
    if (box_.is_null()) box_.instantiate();
    box_->set_bg_color(c);
    box_->set_corner_radius_all(int(radius));
    box_->set_anti_aliased(true);
    draw_style_box(box_, Rect2(x, y, w, h));
}
void FdHud::triangle(Vector2 a, Vector2 b, Vector2 c, Color k) {
    PackedVector2Array p; p.push_back(a); p.push_back(b); p.push_back(c);
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::fabs(area) < 0.01f) return;   // degenerate triangles make the canvas complain
    draw_colored_polygon(p, k);
}
void FdHud::gradientV(float x, float y, float w, float h, Color top, Color bottom) {
    PackedVector2Array p; p.push_back({x, y}); p.push_back({x + w, y}); p.push_back({x + w, y + h}); p.push_back({x, y + h});
    PackedColorArray c; c.push_back(top); c.push_back(top); c.push_back(bottom); c.push_back(bottom);
    draw_polygon(p, c);
}

namespace {

FdHud* H = nullptr;   // the HUD being drawn (the helpers below draw into it)
float SW = 1280, SH = 720;

const Color kPanel = rgba(34, 36, 34), kFace = rgba(14, 14, 14), kInk = rgba(236, 232, 214), kNeedle = rgba(240, 236, 220);
const Color kAmber = rgba(255, 190, 60), kRed = rgba(235, 60, 50), kGreen = rgba(110, 220, 110), kDim = rgba(160, 160, 150);
const Color kWhite(1, 1, 1, 1);

Color withA(Color c, float a) { c.a = clampf(a, 0, 1); return c; }
Color mixc(Color a, Color b, float t) { return a.lerp(b, clampf(t, 0, 1)); }

Vector2 polar(float cx, float cy, float r, float angDeg) {   // 0 = up, clockwise
    const float a = angDeg * kDeg;
    return {cx + std::sin(a) * r, cy - std::cos(a) * r};
}
void needle(float cx, float cy, float r, float angDeg, float thick, Color c) {
    H->line(polar(cx, cy, -r * 0.15f, angDeg), polar(cx, cy, r, angDeg), thick, c);
}
void bezel(float cx, float cy, float r, const char* label) {
    H->disc({cx, cy}, r + 4, rgba(58, 58, 56));
    H->disc({cx, cy}, r + 1, rgba(20, 20, 20));
    H->disc({cx, cy}, r, kFace);
    if (label) H->textC(label, cx, cy + r * 0.38f, 9, kDim);
}
void scale(float cx, float cy, float r, float v0, float v1, float a0, float a1, float major, int minorPer, float labelDiv, bool labels = true, float labelStep = 0) {
    const int n = int(std::round((v1 - v0) / major));
    for (int i = 0; i <= n * minorPer; ++i) {
        const float v = v0 + major * float(i) / float(minorPer);
        const float a = a0 + (a1 - a0) * (v - v0) / (v1 - v0);
        const bool maj = i % minorPer == 0;
        H->line(polar(cx, cy, r * (maj ? 0.78f : 0.87f), a), polar(cx, cy, r * 0.97f, a), maj ? 2.0f : 1.0f, kInk);
        const float rel = labelStep > 0 ? std::fmod(std::fabs(v - v0) + 1e-3f, labelStep) : 0.0f;
        if (maj && labels && rel < 2e-3f) {
            char b[16]; std::snprintf(b, sizeof b, "%g", v / labelDiv);
            const Vector2 p = polar(cx, cy, r * 0.6f, a);
            H->textC(b, p.x, p.y - 6, 9, kInk);
        }
    }
}
float mapA(float v, float v0, float v1, float a0, float a1) { return a0 + (a1 - a0) * clampf((v - v0) / (v1 - v0), 0, 1); }

// ---------------- flight instruments ----------------
void airspeed(float cx, float cy, float r, float kt) {
    bezel(cx, cy, r, "KNOTS");
    scale(cx, cy, r, 0, 450, -150, 150, 50, 5, 1, true, 100);
    needle(cx, cy, r * 0.92f, mapA(kt, 0, 450, -150, 150), 2.5f, kNeedle);
}
void altimeter(float cx, float cy, float r, float ft) {
    bezel(cx, cy, r, nullptr);
    scale(cx, cy, r, 0, 10, 0, 360, 1, 5, 1);
    needle(cx, cy, r * 0.92f, std::fmod(std::max(ft, 0.0f), 1000.0f) / 1000.0f * 360.0f, 2.0f, kNeedle);
    needle(cx, cy, r * 0.6f, std::fmod(std::max(ft, 0.0f), 10000.0f) / 10000.0f * 360.0f, 4.0f, kNeedle);
    needle(cx, cy, r * 0.98f, std::fmod(std::max(ft, 0.0f), 100000.0f) / 100000.0f * 360.0f, 1.0f, rgba(200, 200, 200));
    H->textC("ALT", cx, cy + r * 0.32f, 9, kDim);
}
void attitude(float cx, float cy, float r, float pitchDeg, float bankDeg, bool tumbled) {
    bezel(cx, cy, r, nullptr);
    if (tumbled) { H->textC("CAGED", cx, cy - 6, 10, kAmber); return; }
    const float b = bankDeg * kDeg;
    const Vector2 nUp{std::sin(b), -std::cos(b)};
    const float off = clampf(pitchDeg, -40, 40) / 40.0f * r * 0.8f;
    const Vector2 h0{cx - nUp.x * off, cy - nUp.y * off};
    const int N = 48;
    PackedVector2Array poly;
    auto side = [&](Vector2 p) { return (p.x - h0.x) * nUp.x + (p.y - h0.y) * nUp.y; };
    for (int i = 0; i < N; ++i) {
        const float a0 = 2 * kPi * float(i) / N, a1 = 2 * kPi * float(i + 1) / N;
        const Vector2 p0{cx + std::cos(a0) * r, cy + std::sin(a0) * r}, p1{cx + std::cos(a1) * r, cy + std::sin(a1) * r};
        const float s0 = side(p0), s1 = side(p1);
        if (s0 < 0) poly.push_back(p0);
        if ((s0 < 0) != (s1 < 0)) { const float t = s0 / (s0 - s1); poly.push_back({p0.x + (p1.x - p0.x) * t, p0.y + (p1.y - p0.y) * t}); }
    }
    H->disc({cx, cy}, r, rgba(70, 130, 200));
    if (poly.size() >= 3) {
        Vector2 c{0, 0}; for (int i = 0; i < poly.size(); ++i) c += poly[i]; c /= float(poly.size());
        for (int i = 0; i < poly.size(); ++i) H->triangle(c, poly[i], poly[(i + 1) % poly.size()], rgba(120, 85, 50));
    }
    const Vector2 along{std::cos(b), std::sin(b)};
    for (int k = -2; k <= 2; ++k) {
        const float o = off - float(k) * 10.0f / 40.0f * r * 0.8f;
        const Vector2 m{cx - nUp.x * o, cy - nUp.y * o};
        const float L = k == 0 ? r * 0.95f : r * 0.3f;
        if (std::fabs(o) > r * 0.85f && k != 0) continue;
        H->line({m.x - along.x * L, m.y - along.y * L}, {m.x + along.x * L, m.y + along.y * L}, k == 0 ? 2.0f : 1.0f, kWhite);
    }
    H->triangle(polar(cx, cy, r * 0.98f, -bankDeg), polar(cx, cy, r * 0.82f, -bankDeg - 6), polar(cx, cy, r * 0.82f, -bankDeg + 6), kWhite);
    H->line({cx - r * 0.55f, cy}, {cx - r * 0.18f, cy}, 3, kAmber);
    H->line({cx + r * 0.18f, cy}, {cx + r * 0.55f, cy}, 3, kAmber);
    H->disc({cx, cy}, 3, kAmber);
}
void gyro(float cx, float cy, float r, float hdgDeg) {
    bezel(cx, cy, r, nullptr);
    for (int d = 0; d < 360; d += 10) {
        const float a = float(d) - hdgDeg;
        const bool maj = d % 30 == 0;
        H->line(polar(cx, cy, r * (maj ? 0.75f : 0.85f), a), polar(cx, cy, r * 0.97f, a), maj ? 2.0f : 1.0f, kInk);
        if (maj) {
            char b[8];
            if (d == 0) std::snprintf(b, sizeof b, "N"); else if (d == 90) std::snprintf(b, sizeof b, "E");
            else if (d == 180) std::snprintf(b, sizeof b, "S"); else if (d == 270) std::snprintf(b, sizeof b, "W");
            else std::snprintf(b, sizeof b, "%d", d / 10);
            const Vector2 p = polar(cx, cy, r * 0.56f, a);
            H->textC(b, p.x, p.y - 6, 9, d % 90 == 0 ? kAmber : kInk);
        }
    }
    H->triangle({cx, cy - r + 2}, {cx + 5, cy - r - 6}, {cx - 5, cy - r - 6}, kAmber);
    H->line({cx, cy - r * 0.4f}, {cx, cy + r * 0.4f}, 2, kAmber);
    H->line({cx - r * 0.3f, cy - r * 0.05f}, {cx + r * 0.3f, cy - r * 0.05f}, 2, kAmber);
}
void turnSlip(float cx, float cy, float r, float turnRateDegS, float slip) {
    bezel(cx, cy, r, "TURN");
    for (int k = -1; k <= 1; k += 2) H->line(polar(cx, cy, r * 0.7f, float(k) * 18), polar(cx, cy, r * 0.95f, float(k) * 18), 2, kInk);
    H->line(polar(cx, cy, r * 0.7f, 0), polar(cx, cy, r * 0.95f, 0), 1, kInk);
    needle(cx, cy, r * 0.9f, clampf(turnRateDegS / 3.0f * 18.0f, -40, 40), 3, kNeedle);
    const float by = cy + r * 0.5f;
    H->roundRect(cx - r * 0.6f, by - 6, r * 1.2f, 12, 6, rgba(40, 40, 36));
    H->line({cx - 6, by - 6}, {cx - 6, by + 6}, 1, kInk);
    H->line({cx + 6, by - 6}, {cx + 6, by + 6}, 1, kInk);
    const Vector2 ball{cx + clampf(-slip / (8 * kDeg), -1, 1) * r * 0.5f, by};
    H->disc(ball, 5, rgba(20, 20, 20));
    H->circleLines(ball, 5, kInk);
}
void vsi(float cx, float cy, float r, float fpm) {
    bezel(cx, cy, r, nullptr);
    scale(cx, cy, r, -6000, 6000, -260, 80, 1000, 2, 1000, true, 2000);
    needle(cx, cy, r * 0.92f, mapA(fpm, -6000, 6000, -260, 80), 2.5f, kNeedle);
    H->textC("CLIMB", cx + r * 0.25f, cy + r * 0.25f, 8, kDim);
}
void gmeter(float cx, float cy, float r, float g, float gMax, float gMin) {
    bezel(cx, cy, r, "G");
    scale(cx, cy, r, -5, 12, -150, 150, 1, 1, 1, false);
    for (int v : {-4, 0, 4, 8, 12}) { char b[8]; std::snprintf(b, sizeof b, "%d", v); Vector2 p = polar(cx, cy, r * 0.6f, mapA(float(v), -5, 12, -150, 150)); H->textC(b, p.x, p.y - 6, 9, kInk); }
    needle(cx, cy, r * 0.85f, mapA(gMax, -5, 12, -150, 150), 1.0f, rgba(255, 150, 60));
    needle(cx, cy, r * 0.85f, mapA(gMin, -5, 12, -150, 150), 1.0f, rgba(255, 150, 60));
    needle(cx, cy, r * 0.92f, mapA(g, -5, 12, -150, 150), 2.5f, kNeedle);
}
void manifold(float cx, float cy, float r, float inHg) {
    bezel(cx, cy, r, "MP");
    scale(cx, cy, r, 10, 70, -150, 150, 10, 2, 1, true, 20);
    needle(cx, cy, r * 0.92f, mapA(inHg, 10, 70, -150, 150), 2.5f, kNeedle);
}
void tach(float cx, float cy, float r, float rpm, float redline) {
    bezel(cx, cy, r, "RPM");
    scale(cx, cy, r, 0, 35, -150, 150, 5, 5, 1, true, 10);
    H->line(polar(cx, cy, r * 0.8f, mapA(redline / 100, 0, 35, -150, 150)), polar(cx, cy, r * 0.97f, mapA(redline / 100, 0, 35, -150, 150)), 3, kRed);
    needle(cx, cy, r * 0.92f, mapA(rpm / 100, 0, 35, -150, 150), 2.5f, kNeedle);
}
void miniGauge(float cx, float cy, float r, const char* label, float v, float v0, float v1, float lo, float hi, bool alarm) {
    H->disc({cx, cy}, r + 2, rgba(58, 58, 56));
    H->disc({cx, cy}, r, kFace);
    H->draw_arc({cx, cy}, r * 0.885f, (mapA(lo, v0, v1, -120, 120) - 90) * kDeg, (mapA(hi, v0, v1, -120, 120) - 90) * kDeg, 16, rgba(60, 160, 60), r * 0.13f);
    needle(cx, cy, r * 0.9f, mapA(v, v0, v1, -120, 120), 2.0f, alarm ? kRed : kNeedle);
    H->textC(label, cx, cy + r * 0.3f, 8, alarm ? kRed : kDim);
}
void lamp(float x, float y, const char* label, bool on, Color c) {
    H->rect(x, y, 58, 17, rgba(20, 20, 20));
    H->rect(x + 1, y + 1, 56, 15, on ? c : rgba(50, 48, 44));
    H->textC(label, x + 29, y + 1, 9, on ? rgba(20, 20, 20) : rgba(110, 105, 95));
}

// ---------------- reflector gunsight ----------------
void gunsight(const Aircraft& a, const CameraState& cam) {
    Vector2 c;
    const V3 aimB = norm(V3{1, 0.012f, 0});
    if (!project(cam, {SW, SH}, a.toWorld(a.def->eye) + a.rot.rotate(aimB) * 300.0f, c)) return;
    const float mil = SH / (2 * std::tan(cam.fovy * 0.5f * kDeg)) * 0.001f;
    const Color sc = a.side == Nation::USN ? rgba(255, 150, 70, 200) : rgba(255, 200, 90, 200);
    H->circleLines(c, 50 * mil, sc, 1.5f);   // 100 mil ring
    H->disc(c, 2.5f, sc);
    for (int k = 0; k < 4; ++k) {
        const float an = float(k) * kPi * 0.5f;
        const Vector2 d{std::cos(an), std::sin(an)};
        H->line({c.x + d.x * 8, c.y + d.y * 8}, {c.x + d.x * 22 * mil, c.y + d.y * 22 * mil}, 1.5f, sc);
    }
    if (a.def->bombKg > 0 && a.bombAboard && !a.torpedoLoad) {   // dive bombers: the sight also gives the release cue
        const float alt = a.altitude / kFoot;
        if (alt < 3000 && a.vs < -20) H->textC("RELEASE", c.x, c.y + 60 * mil, 11, kAmber);
    }
}

// ---------------- labels ----------------
void labels(const World& w, const CameraState& cam, const Aircraft& me) {
    std::vector<Vector2> used;
    for (const auto& ap : w.aircraft) {
        const Aircraft& o = *ap;
        if (o.id == me.id || o.status == Status::Sunk || o.pos.y < -2 || o.parked) continue;
        const float d = len(o.pos - cam.eye);
        if (d > 12000) continue;
        Vector2 p;
        if (!project(cam, {SW, SH}, o.pos, p)) continue;
        const bool foe = o.side != me.side;
        Color c = foe ? rgba(255, 90, 80, 210) : rgba(120, 180, 255, 200);
        if (!o.alive()) c = rgba(150, 150, 150, 150);
        if (d > 3500) H->rect(p.x - 1, p.y - 1, 3, 3, rgba(20, 20, 20, 230));
        if (d < 150) continue;
        bool crowded = false;
        for (const Vector2& u : used) if (std::fabs(u.x - p.x) < 70 && std::fabs(u.y - p.y) < 14) crowded = true;
        if (crowded) { H->line({p.x + 2, p.y - 2}, {p.x + 5, p.y - 5}, 1, c); continue; }
        used.push_back(p);
        char b[64];
        std::snprintf(b, sizeof b, "%s %.1f", o.def->nickname, d / 1852.0f);
        H->text(b, p.x + 8, p.y - 16, 10, c);
        H->line({p.x + 2, p.y - 2}, {p.x + 7, p.y - 7}, 1, c);
    }
    // ships: the home carrier always, the others once in sight
    for (size_t i = 0; i < w.ships.size(); ++i) {
        const Ship& s = w.ships[i];
        const bool home = int(i) == w.homeCarrier(me);
        const V3 sp = s.toWorld({0, s.deckY, 0});
        const float d = len(sp - cam.eye);
        if ((!home && d > 25000) || d < 1500 || s.pos.y < -30) continue;
        const Color c = s.side == me.side ? rgba(200, 230, 255, 200) : rgba(255, 140, 120, 200);
        char b[64]; std::snprintf(b, sizeof b, "%s %.1f nm", s.name.c_str(), d / 1852.0f);
        Vector2 p;
        if (project(cam, {SW, SH}, sp, p)) { H->text(b, p.x + 8, p.y + 4, 10, c); continue; }
        if (!home) continue;
        const V3 rel = sp - cam.eye, right = norm(cross(cam.fwd, cam.up));
        const float an = std::atan2(-dot(rel, cam.up), dot(rel, right));
        const Vector2 e{SW * 0.5f + std::cos(an) * (SW * 0.45f), SH * 0.5f + std::sin(an) * (SH * 0.4f)};
        H->disc(e, 4, rgba(200, 230, 255, 180));
        H->text(b, e.x + 6, e.y - 8, 10, c);
    }
    // islands, once out past their shores
    for (const Island& isl : w.islands) {
        const V3 ip{isl.center.x, 60, isl.center.z};
        const float d = len(ip - cam.eye);
        if (d < isl.half * 1.2f || d > 70000) continue;
        Vector2 p;
        if (!project(cam, {SW, SH}, ip, p)) continue;
        const Color c = isl.owner == me.side ? rgba(190, 225, 190, 190) : rgba(240, 200, 150, 190);
        char b[96]; std::snprintf(b, sizeof b, "%s (%s) %.1f nm", isl.name.c_str(), isl.owner == Nation::USN ? "US" : "Japanese", d / 1852.0f);
        H->textC(b, p.x, p.y, 10, c);
    }
}

// ---------------- radio log ----------------
void radioLog(const World& w) {
    int shown = 0;
    for (auto it = w.radio.rbegin(); it != w.radio.rend() && shown < 7; ++it, ++shown)
        if (w.time - it->time > 22) break;
    float y = 10 + 17.0f * float(shown - 1);
    for (auto it = w.radio.rbegin(); it != w.radio.rend() && shown > 0; ++it, --shown) {
        const float age = w.time - it->time;
        Color c = it->kind == Msg::Good ? kGreen : it->kind == Msg::Bad ? rgba(255, 110, 90) : it->kind == Msg::Warn ? kAmber
                : it->kind == Msg::Radio ? rgba(170, 210, 255) : rgba(230, 230, 230);
        c.a = clampf(1.5f - age / 15.0f, 0, 1);
        char b[220]; std::snprintf(b, sizeof b, "%02d:%02d  %s", int(it->time) / 60, int(it->time) % 60, it->text.c_str());
        H->shadowText(b, 12, y, 12, c);
        y -= 17;
    }
}

// ---------------- LSO / deck lights ----------------
void lsoInset(const World& w) {
    if (!w.lso.active) return;
    const float x = SW - 170, y = 150;
    H->roundRect(x - 10, y - 10, 160, 176, 10, rgba(0, 0, 0, 120));
    const float cx = x + 70, cy = y + 70;
    if (w.lso.lights) {
        // IJN: a red lamp aft, a green lamp forward; on the glide path they line up
        H->textC("DECK LIGHTS", cx, y - 6, 10, kDim);
        const float dy = clampf(w.lso.heightErr * 7.0f, -55, 55);   // low: red rides above green
        H->rect(cx - 50, cy - 1, 100, 2, rgba(80, 80, 80));
        H->disc({cx, cy}, 9, rgba(80, 255, 110));
        H->disc({cx, cy + dy}, 9, rgba(255, 60, 40));
        H->circleLines({cx, cy + dy}, 12, rgba(255, 120, 100, 160), 1.5f);
        const char* call = w.lso.heightErr < -2 ? "LOW" : w.lso.heightErr > 2.5f ? "HIGH" : "ON GLIDE PATH";
        H->textC(call, cx, y + 132, 12, std::fabs(w.lso.heightErr) > 4 ? kRed : kInk);
        char b[48]; std::snprintf(b, sizeof b, "lineup %+.0f m", w.lso.lineup);
        H->textC(b, cx, y + 148, 10, std::fabs(w.lso.lineup) > 4 ? kAmber : kDim);
        return;
    }
    H->textC("LSO", cx, y - 6, 10, kDim);
    H->rect(cx - 8, cy - 10, 16, 50, rgba(200, 190, 140));
    H->disc({cx, cy - 20}, 9, rgba(200, 160, 120));
    float la = 0, ra = 0;
    const float wave = std::sin(w.time * 9) * 0.35f;
    switch (w.lso.signal) {
    case Lso::High: case Lso::TooHigh: la = ra = 0.75f; break;
    case Lso::Low: case Lso::TooLow: la = ra = -0.75f; break;
    case Lso::Fast: la = ra = -0.5f + wave; break;
    case Lso::Slow: la = ra = wave * 0.6f; break;
    case Lso::ComeLeft: la = 0.6f; ra = -0.6f; break;
    case Lso::ComeRight: la = -0.6f; ra = 0.6f; break;
    case Lso::Cut: la = -1.2f; ra = 1.0f; break;
    case Lso::WaveOff: la = ra = 1.3f + wave; break;
    default: break;
    }
    for (int sd = -1; sd <= 1; sd += 2) {   // as the pilot sees him: his right arm is on our left
        const float ang = sd < 0 ? ra : la;
        const Vector2 sh{cx + float(sd) * 8, cy - 6};
        const Vector2 hand{sh.x + float(sd) * std::cos(ang) * 40, sh.y - std::sin(ang) * 40};
        H->line(sh, hand, 4, rgba(200, 190, 140));
        H->rect(hand.x - 9, hand.y - 9, 18, 18, rgba(245, 120, 40));
        H->rectLines(hand.x - 9, hand.y - 9, 18, 18, 1, rgba(255, 240, 200));
    }
    const Lso s = w.lso.signal;
    const bool urgent = s == Lso::WaveOff || s == Lso::Cut;
    H->textC(lsoName(s), cx, y + 132, 12, urgent ? (s == Lso::Cut ? kGreen : kRed) : kInk);
}

// ---------------- damage panel ----------------
Color condColor(float c) {
    c = clampf(c, 0, 1);
    return c > 0.5f ? mixc(rgba(240, 210, 60), rgba(80, 200, 90), (c - 0.5f) * 2) : mixc(rgba(220, 50, 40), rgba(240, 210, 60), c * 2);
}
float partCond(const Aircraft& a, int p) {
    const PartState& s = a.parts[p];
    if (s.detached) return -1;
    float c = std::min(s.health, s.spar) - std::min(0.6f, s.holes * 3.0f);
    if (s.severed) c = std::min(c, 0.05f);
    if (s.jammed) c = std::min(c, 0.3f);
    return clampf(c, 0, 1);
}
void damagePanel(const World& w, const Aircraft& a) {
    const float x0 = 14, y0 = 150, W = 410, Hh = std::min(540.0f, SH - 170);
    H->roundRect(x0, y0, W, Hh, 10, rgba(8, 10, 12, 215));
    char hdr[96]; std::snprintf(hdr, sizeof hdr, "DAMAGE  %s (%s)", a.id == w.player ? "your aircraft" : a.callsign.c_str(), a.def->nickname);
    H->text(hdr, x0 + 10, y0 + 8, 12, kInk);
    const Shape& s = a.def->shape;
    const float sc = 150.0f / (s.semiSpan * 2 + 1.0f);
    const float cx = x0 + 100, cy = y0 + 40 + (s.noseX + 0.5f) * sc;
    const int order[] = {P_WING_IN_L, P_WING_IN_R, P_WING_OUT_L, P_WING_OUT_R, P_FUS_AFT, P_FUS_FWD, P_STAB_L, P_STAB_R, P_FIN,
                         P_AIL_L, P_AIL_R, P_ELEV_L, P_ELEV_R, P_RUDDER, P_ENGINE, P_OILTANK, P_FUEL_FUS, P_FUEL_L, P_FUEL_R, P_PILOT,
                         P_GEAR_L, P_GEAR_R, P_HOOK, P_GUNS_L, P_GUNS_R, P_GUNS_COWL, P_GUNNER};
    const bool blink = std::fmod(w.time, 0.6f) < 0.3f;
    for (int p : order) {
        const PartDef& pd = a.def->parts[p];
        if (!pd.present) continue;
        float zx0 = pd.box.lo.z, zx1 = pd.box.hi.z;
        if (p == P_FIN || p == P_RUDDER) { zx0 = -0.12f; zx1 = 0.12f; }
        const float rx = cx + zx0 * sc, ry = cy - pd.box.hi.x * sc;
        const float rw = std::max(2.0f, (zx1 - zx0) * sc), rh = std::max(2.0f, (pd.box.hi.x - pd.box.lo.x) * sc);
        const float c = partCond(a, p);
        const bool inner = pd.kind != PartKind::Panel && pd.kind != PartKind::Fuselage && pd.kind != PartKind::ControlSurface;
        bool burning = false;
        for (const Tank& t : a.tanks) if (t.part == p && t.fire > 0) burning = true;
        if (p == P_ENGINE && a.eng.fire > 0) burning = true;
        if (c < 0) { H->rectLines(rx, ry, rw, rh, 1, rgba(200, 60, 50, 160)); continue; }
        Color col = condColor(c);
        col.a = inner ? 0.9f : 0.47f;
        if (burning && blink) col = rgba(255, 120, 20);
        H->rect(rx, ry, rw, rh, col);
        H->rectLines(rx, ry, rw, rh, 1, rgba(0, 0, 0, 120));
    }
    float ty = y0 + 34;
    const float tx = x0 + 205;
    auto line = [&](const char* t, Color c) { H->text(t, tx, ty, 9, c); ty += 14; };
    char b[128];
    const EngineState& e = a.eng;
    std::snprintf(b, sizeof b, "ENGINE  %s", e.seized ? "SEIZED" : !e.running ? "STOPPED" : e.fire > 0 ? "FIRE" : e.wear > 0.5f ? "ROUGH" : "running");
    line(b, e.seized || e.fire > 0 ? kRed : !e.running || e.wear > 0.5f ? kAmber : kGreen);
    std::snprintf(b, sizeof b, " rpm %.0f  wear %.0f%%  cyl out %.0f", e.rpm, e.wear * 100, e.cylindersOut); line(b, kInk);
    std::snprintf(b, sizeof b, " CHT %.0fC  oil %.0fC %.0f psi", e.cht, e.oilT, e.oilP); line(b, e.cht > 260 || e.oilP < 40 ? kAmber : kInk);
    std::snprintf(b, sizeof b, " oil %.1f / %.0f L%s", e.oil, a.def->engine.oilL, e.oilLeakCm2 > 0 ? "  LEAKING" : ""); line(b, e.oilLeakCm2 > 0 ? kRed : kInk);
    if (e.propDamage > 0 || e.coolerDamage > 0) { std::snprintf(b, sizeof b, " prop dmg %.0f%%  cooler %.0f%%", e.propDamage * 100, e.coolerDamage * 100); line(b, kAmber); }
    ty += 4;
    const char* tn[3] = {"FUS TANK", "L WING", "R WING"};
    for (int i = 0; i < 3; ++i) {
        const Tank& t = a.tanks[i];
        if (t.cap <= 0) continue;
        if (a.parts[t.part].detached) std::snprintf(b, sizeof b, "%-8s shot away", tn[i]);
        else std::snprintf(b, sizeof b, "%-8s %4.0f/%3.0f L %s%s", tn[i], t.fuel, t.cap, t.fire > 0 ? "FIRE " : "",
                           t.leakCm2 > 0.01f ? "leak" : t.sealedCm2 > 0.01f ? "sealed" : "");
        line(b, t.fire > 0 ? kRed : t.leakCm2 > 0.01f ? kAmber : kInk);
    }
    ty += 4;
    if (a.pilot.dead) std::snprintf(b, sizeof b, "PILOT  KILLED");
    else std::snprintf(b, sizeof b, "PILOT  %s %.0f%%%s", a.pilot.health < 1 ? "wounded" : "ok", a.pilot.health * 100, a.pilot.bleed > 0 ? "  bleeding" : "");
    line(b, a.pilot.health < 0.5f ? kRed : a.pilot.health < 1 ? kAmber : kGreen);
    if (a.def->parts[P_GUNNER].present) {
        std::snprintf(b, sizeof b, "GUNNER %s  %d rds", a.parts[P_GUNNER].health <= 0 ? "KILLED" : a.parts[P_GUNNER].health < 1 ? "wounded" : "ok", a.gunnerAmmo);
        line(b, a.parts[P_GUNNER].health <= 0 ? kRed : kInk);
    }
    if (a.windscreenOil || a.windscreenCracks > 0) line(a.windscreenOil ? "WINDSCREEN oil-smeared" : "WINDSCREEN cracked", kAmber);
    ty += 4;
    std::snprintf(b, sizeof b, "WINGS  L %.0f%%  R %.0f%%", a.wingIntegrity(0) * 100, a.wingIntegrity(1) * 100);
    line(b, std::min(a.wingIntegrity(0), a.wingIntegrity(1)) < 0.5f ? kRed : kInk);
    std::snprintf(b, sizeof b, "SKIN holes %.0f cm2   hits %d", a.totalHoles() * 1e4f, int(a.marks.size())); line(b, kInk);
    const char* cn[4] = {"elevator", "rudder", "L aileron", "R aileron"};
    const int cp[4] = {P_CABLE_ELEV, P_CABLE_RUD, P_CABLE_AIL_L, P_CABLE_AIL_R};
    const int spp[4] = {P_ELEV_L, P_RUDDER, P_AIL_L, P_AIL_R};
    for (int i = 0; i < 4; ++i) {
        if (a.parts[cp[i]].severed) { std::snprintf(b, sizeof b, "CONTROLS %s cable CUT", cn[i]); line(b, kRed); }
        else if (a.parts[spp[i]].jammed) { std::snprintf(b, sizeof b, "CONTROLS %s jammed", cn[i]); line(b, kAmber); }
        else if (a.parts[spp[i]].detached) { std::snprintf(b, sizeof b, "CONTROLS %s gone", cn[i]); line(b, kRed); }
    }
    line(a.hydraulics ? "HYDRAULICS ok" : (a.emergencyGearUsed ? "HYDRAULICS out (bottle used)" : "HYDRAULICS out"), a.hydraulics ? kInk : kAmber);
    if (a.def->hasHook) line(a.hasPart(P_HOOK) ? (a.parts[P_HOOK].health < 0.5f ? "HOOK damaged" : "HOOK ok") : "HOOK shot away",
                             !a.hasPart(P_HOOK) ? kRed : a.parts[P_HOOK].health < 0.5f ? kAmber : kInk);
    ty += 4;
    for (size_t g = 0; g < a.def->guns.size(); ++g) {
        std::snprintf(b, sizeof b, "GUN %zu %-14s %4d %s", g + 1, partName(a.def->guns[g].part), a.ammo[g],
                      a.gunsJammed[g] ? "DAMAGED" : a.gunFeedJam[g] ? "JAMMED (K)" : a.ammo[g] <= 0 ? "empty" : "");
        line(b, a.gunUsable(int(g)) ? kInk : kAmber);
    }
    if (a.id != w.player) return;
    ty = std::max(ty + 6, y0 + 220);
    H->text("LOG", x0 + 10, ty, 9, kDim); ty += 14;
    int n = 0;
    for (auto it = w.radio.rbegin(); it != w.radio.rend() && n < 14 && ty < y0 + Hh - 14; ++it) {
        if (it->kind != Msg::Bad && it->kind != Msg::Warn) continue;
        char t[200]; std::snprintf(t, sizeof t, "%02d:%02d %s", int(it->time) / 60, int(it->time) % 60, it->text.c_str());
        H->text(t, x0 + 10, ty, 9, it->kind == Msg::Bad ? rgba(255, 140, 120) : kAmber);
        ty += 13; ++n;
    }
}

// ---------------- cockpit panel ----------------
void instrumentPanel(const Aircraft& a) {
    const float ph = 200, py = SH - ph;
    H->rect(0, py - 12, SW, 14, rgba(20, 22, 20));
    H->rect(0, py, SW, ph, kPanel);
    for (int k = 0; k < 6; ++k) H->disc({40.0f + float(k) * 245.0f, py + 8}, 2, rgba(80, 80, 76));
    const Euler e = toEuler(a.rot);
    static float gMax = 1, gMin = 1; static int who = -1;
    if (a.timeAlive < 0.1f || who != a.id) { gMax = gMin = 1; who = a.id; }
    gMax = std::max(gMax, a.gLoad); gMin = std::min(gMin, a.gLoad);
    const float cx = SW * 0.5f, y1 = py + 62, y2 = py + 152, r1 = 50, r2 = 34;
    airspeed(cx - 120, y1, r1, a.ias / kKnot);
    attitude(cx, y1, r1, e.pitch / kDeg, e.bank / kDeg, std::fabs(e.pitch / kDeg) > 70);
    altimeter(cx + 120, y1, r1, a.altitude / kFoot);
    turnSlip(cx - 120, y2, r2, -a.omega.y / kDeg, a.slip);
    gyro(cx, y2, r2, e.heading / kDeg);
    vsi(cx + 120, y2, r2, a.vs / kFoot * 60);
    const EngineState& en = a.eng;
    manifold(cx + 250, y1, 44, en.manifold);
    tach(cx + 360, y1, 44, en.rpm, a.def->engine.rpmMax);
    miniGauge(cx + 225, y2, 24, "OIL P", en.oilP, 0, 120, 60, 95, en.oilP < 40 && en.running);
    miniGauge(cx + 285, y2, 24, "OIL T", en.oilT, 0, 120, 60, 95, en.oilT > 100);
    miniGauge(cx + 345, y2, 24, "CYL", en.cht, 0, 300, 150, 232, en.cht > 260);
    const float fuelGal = a.fuelTotal() / 3.785f, capGal = (a.tanks[0].cap + a.tanks[1].cap + a.tanks[2].cap) / 3.785f;
    miniGauge(cx + 405, y2, 24, "FUEL", fuelGal, 0, capGal, capGal * 0.25f, capGal, fuelGal < capGal * 0.12f);
    gmeter(cx - 250, y1, 44, a.gLoad, gMax, gMin);
    const float lampX = cx - 580;
    float ly = py + 14;
    const bool unsafe = a.gearPos > 0.05f && a.gearPos < 0.95f;
    lamp(lampX, ly, "GEAR UP", a.gearPos < 0.05f, kGreen); lamp(lampX + 62, ly, "GEAR DN", a.gearPos > 0.95f, kGreen); ly += 20;
    lamp(lampX, ly, "UNSAFE", unsafe, kAmber); lamp(lampX + 62, ly, "HOOK", a.hookPos > 0.9f, kGreen); ly += 20;
    lamp(lampX, ly, "FIRE", a.onFire(), kRed); lamp(lampX + 62, ly, "OIL", en.oilP < 40 && en.running, kRed); ly += 20;
    lamp(lampX, ly, "WEP", a.ctl.wep && en.wepLeft > 0, kAmber); lamp(lampX + 62, ly, "COWL", a.ctl.cowlOpen, kAmber); ly += 20;
    lamp(lampX, ly, "BRAKE", a.ctl.brakes, kAmber); lamp(lampX + 62, ly, "STALL", a.stallWarning > 0.5f, kRed); ly += 26;
    char b[96];
    std::snprintf(b, sizeof b, "FLAPS %3.0f%%%s", a.flapPos * 100, a.diveBrakePos > 0.05f ? "  DIVE BRAKES" : ""); H->text(b, lampX, ly, 9, kInk); ly += 14;
    std::snprintf(b, sizeof b, "TRIM  %+.2f %+.2f", a.ctl.trimPitch, a.ctl.trimYaw); H->text(b, lampX, ly, 9, kInk); ly += 14;
    std::snprintf(b, sizeof b, "THROT %3.0f%%%s", a.ctl.throttle * 100, a.ctl.wep ? " WEP" : ""); H->text(b, lampX, ly, 9, kInk);
    float ax = cx - 410;
    for (size_t g = 0; g < a.def->guns.size(); ++g) {
        std::snprintf(b, sizeof b, "%d", a.ammo[g]);
        H->rect(ax, y2 - 8, 32, 17, rgba(10, 10, 10));
        H->textC(b, ax + 16, y2 - 7, 9, a.gunUsable(int(g)) ? kInk : kRed);
        ax += 35;
    }
    H->text("ROUNDS", cx - 410, y2 + 12, 9, kDim);
    if (a.def->bombKg > 0) {
        std::snprintf(b, sizeof b, "%s %s", a.torpedoLoad ? "TORPEDO" : "BOMB", a.bombAboard ? "ARMED" : "gone");
        H->text(b, cx - 410, y2 + 28, 9, a.bombAboard ? kAmber : kDim);
    }
}

void dataStrip(const Aircraft& a) {
    const Euler e = toEuler(a.rot);
    char b[300];
    std::snprintf(b, sizeof b, "IAS %3.0f kt   ALT %5.0f ft   HDG %03.0f   VS %+5.0f fpm   G %+4.1f   THR %3.0f%%%s   FUEL %3.0f gal   RPM %4.0f   %s%s%s%s",
                  a.ias / kKnot, a.altitude / kFoot, e.heading / kDeg, a.vs / kFoot * 60, a.gLoad, a.ctl.throttle * 100, a.ctl.wep ? " WEP" : "",
                  a.fuelTotal() / 3.785f, a.eng.rpm, a.gearPos > 0.95f ? "GEAR " : a.gearPos > 0.05f ? "gear " : "", a.flapPos > 0.05f ? "FLAPS " : "",
                  a.hookPos > 0.9f ? "HOOK " : "", a.ctl.brakes ? "BRAKES" : "");
    H->rect(0, SH - 28, SW, 28, rgba(0, 0, 0, 140));
    H->shadowText(b, 12, SH - 22, 12, kInk);
}

void windscreen(const Aircraft& a) {
    if (a.windscreenOil) {
        Rng r(uint64_t(a.id) * 31 + 5);
        for (int k = 0; k < 40; ++k) {
            const float x = SW * 0.5f + r.normal() * SW * 0.13f, y = SH * 0.38f + r.normal() * SH * 0.12f;
            H->disc({x, y}, r.range(18, 60), rgba(60, 42, 18, 70));
        }
        for (int k = 0; k < 20; ++k) {
            const float x = SW * 0.5f + r.normal() * SW * 0.15f, y = SH * 0.25f + r.uniform() * SH * 0.3f;
            H->line({x, y}, {x + r.normal() * 10, y + r.range(30, 110)}, r.range(2, 6), rgba(50, 36, 14, 110));
        }
    }
    if (a.windscreenCracks > 0) {
        Rng r(uint64_t(a.id) * 17 + 3);
        const int n = int(1 + a.windscreenCracks * 3);
        for (int k = 0; k < n; ++k) {
            const Vector2 c{SW * 0.5f + r.normal() * 120, SH * 0.36f + r.normal() * 60};
            H->disc(c, 5, rgba(230, 240, 255, 150));
            for (int j = 0; j < 9; ++j) {
                Vector2 p = c; float an = r.range(0, 2 * kPi);
                for (int s = 0; s < 4; ++s) {
                    const Vector2 q{p.x + std::cos(an) * r.range(15, 45), p.y + std::sin(an) * r.range(15, 45)};
                    H->line(p, q, 1.2f, rgba(235, 245, 255, 150));
                    p = q; an += r.normal() * 0.5f;
                }
            }
        }
    }
}

void gEffects(const Aircraft& a) {
    const Vector2 c{SW * 0.5f, SH * 0.5f};
    const float R = std::sqrt(SW * SW + SH * SH) * 0.55f;
    if (a.pilot.dead) { H->rect(0, 0, SW, SH, rgba(0, 0, 0)); return; }
    const float bo = clampf(a.pilot.blackout, 0, 1), ro = clampf(a.pilot.redout, 0, 1);
    if (bo > 0.02f) {   // grey-out narrows to a tunnel, then blackout
        const float inner = R * (1 - bo * 0.95f);
        for (int k = 0; k < 10; ++k) {
            const float r0 = inner + (R - inner) * float(k) / 10, r1 = inner + (R - inner) * float(k + 1) / 10;
            H->ring(c, r0, r1 + 1, Color(0, 0, 0, clampf(float(k + 1) / 6.0f, 0, 1) * std::min(1.0f, bo * 1.5f)));
        }
        H->rect(0, 0, SW, SH, Color(0.08f, 0.08f, 0.08f, smooth01((bo - 0.5f) * 2)));
    }
    if (ro > 0.02f) H->rect(0, 0, SW, SH, Color(0.55f, 0, 0, 0.78f * ro));
    if (a.pilot.health < 0.98f) {   // wounds: a red vignette that pulses with the heart
        const float hurt = 1 - a.pilot.health;
        const float pulse = 0.6f + 0.4f * std::sin(a.timeAlive * (6 + hurt * 4));
        for (int k = 0; k < 6; ++k)
            H->ring(c, R * (0.65f + 0.07f * float(k)), R * (0.72f + 0.07f * float(k)), Color(0.47f, 0, 0, 0.235f * hurt * pulse * float(k + 1) / 6));
        if (a.pilot.health < 0.35f) H->rect(0, 0, SW, SH, Color(0, 0, 0, 0.47f * (0.35f - a.pilot.health) / 0.35f));
    }
}

void wrapText(const std::string& words, float x, float y, float maxW, int size, Color c, float lineH) {
    std::string line;
    size_t pos = 0;
    while (pos < words.size()) {
        size_t sp = words.find(' ', pos);
        if (sp == std::string::npos) sp = words.size();
        const std::string word = words.substr(pos, sp - pos);
        const std::string next = line.empty() ? word : line + " " + word;
        if (H->measure(next.c_str(), size) > maxW && !line.empty()) { H->shadowText(line.c_str(), x, y, size, c); y += lineH; line = word; }
        else line = next;
        pos = sp + 1;
    }
    if (!line.empty()) H->shadowText(line.c_str(), x, y, size, c);
}

// ================= screens =================
void drawHud(const Game& g) {
    const World& w = g.w;
    const Mission& m = g.m;
    const CameraState& cam = g.cam;
    const HudState& hs = g.hs;
    if (w.player < 0) return;
    const Aircraft& a = w.ac(w.player);
    const bool cockpit = (cam.view == View::Cockpit || cam.view == View::Padlock) && !a.pilot.bailedOut;
    if (hs.inCloud > 0) H->rect(0, 0, SW, SH, rgba(235, 238, 242, int(230 * clampf(hs.inCloud * 1.6f, 0, 1))));
    if (hs.labels) labels(w, cam, a);
    if (cockpit) {
        windscreen(a);
        if (a.controllable()) gunsight(a, cam);
        instrumentPanel(a);
    } else {
        dataStrip(a);
    }
    radioLog(w);
    lsoInset(w);
    char b[200];
    std::snprintf(b, sizeof b, "%s  %02d:%02d   %s   [%s]%s%s", m.title.c_str(), int(m.time) / 60, int(m.time) % 60, a.def->name, viewName(cam.view),
                  w.playerAutopilot ? "  AUTOPILOT" : "", hs.mouseStick ? "  MOUSE STICK" : "");
    H->shadowText(b, SW - H->measure(b, 12) - 12, 10, 12, kInk);
    float wy = 30;
    if (!m.objectiveText.empty()) {
        std::snprintf(b, sizeof b, "%s%s", m.objective ? "DONE: " : "", m.objectiveText.c_str());
        H->shadowText(b, SW - H->measure(b, 11) - 12, wy, 11, m.objective ? kGreen : rgba(200, 215, 230)); wy += 18;
    }
    if (hs.timeScale > 1) { std::snprintf(b, sizeof b, "TIME x%d", hs.timeScale); H->shadowText(b, SW - H->measure(b, 12) - 12, wy, 12, kAmber); }
    wy = std::max(wy + 22, 56.0f);
    auto warn = [&](const char* t, Color c) { H->shadowText(t, SW - H->measure(t, 12) - 12, wy, 12, c); wy += 17; };
    const bool blink = std::fmod(w.time, 0.7f) < 0.45f;
    if (a.alive()) {
        if (a.onFire() && blink) warn("FIRE", kRed);
        if (a.stallWarning > 0.5f && a.status == Status::Flying) warn("STALL", kRed);
        if (a.ias > a.def->vne * 0.95f) warn("OVERSPEED", kRed);
        if (a.eng.running && a.eng.oilP < 40) warn("OIL PRESSURE", kAmber);
        if (a.eng.cht > 260) warn("CYLINDER HEAD TEMP", kAmber);
        if (a.eng.seized) warn("ENGINE SEIZED", kRed);
        if (a.fuelTotal() < 40) warn("FUEL LOW", kAmber);
        bool jam = false; for (size_t k = 0; k < a.def->guns.size(); ++k) jam |= a.gunFeedJam[k] && a.ammo[k] > 0;
        if (jam) warn("GUNS JAMMED - K to charge", kAmber);
        if (a.status == Status::Flying && a.altitude < 150 && a.gearPos < 0.5f && a.vs < -3 && a.ias < 110 * kKnot) warn("GEAR UP", kAmber);
        if (w.lso.active && a.status == Status::Flying && a.def->hasHook && a.hookPos < 0.5f && w.lso.distance < 1500) warn("HOOK UP", kAmber);
        if (a.status == Status::Trapped) warn("TRAPPED - throttle back", kGreen);
    }
    if (hs.damagePanel) {
        const bool other = cam.view == View::Other && cam.otherIdx >= 0 && cam.otherIdx < int(w.aircraft.size());
        damagePanel(w, other ? w.ac(cam.otherIdx) : a);
    }
    if (hs.flashTime > 0 && !hs.flash.empty()) {
        const Color c = withA(kAmber, clampf(hs.flashTime, 0, 1));
        H->shadowText(hs.flash.c_str(), SW * 0.5f - H->measure(hs.flash.c_str(), 22) * 0.5f, SH * 0.22f, 22, c);
    }
    if (cockpit || a.pilot.dead) gEffects(a);
    if (hs.paused) {
        H->rect(0, 0, SW, SH, rgba(0, 0, 0, 90));
        H->textC("PAUSED", SW * 0.5f, SH * 0.42f, 34, kInk);
        H->textC("P to resume   F9 controls   Esc menu", SW * 0.5f, SH * 0.42f + 50, 12, kDim);
    }
    if (hs.help) {
        static const char* lines[] = {
            "FLIGHT  W/S or Up/Down pitch   A/D or Left/Right roll   Q/E rudder   M mouse stick   (gamepad: sticks, triggers)",
            "ENGINE  Shift/Ctrl throttle   1-9,0 throttle %   X war emergency power   C cowl flaps   O fire extinguisher",
            "SYSTEMS G gear   F/V flaps down/up   H hook   B wheel brakes   Z dive brakes   [ ] pitch trim   ; ' rudder trim",
            "WEAPONS Space or left mouse: guns   Enter: drop bomb / torpedo   K charge guns (clears jams)",
            "VIEWS   F1 cockpit  F2 chase  F3 orbit  F4 padlock  F5 tower/LSO  F6 fly-by  F7 other (N next)",
            "        right mouse: look / orbit   wheel: zoom",
            "OTHER   Tab damage panel   L labels   T autopilot   PgUp/PgDn time   P pause   J bail out (twice)",
            "        F12 screenshot   F10 hide HUD   Esc menu",
        };
        H->roundRect(SW * 0.5f - 430, SH * 0.5f - 110, 860, 196, 10, rgba(0, 0, 0, 200));
        float y = SH * 0.5f - 98;
        for (const char* l : lines) { H->text(l, SW * 0.5f - 415, y, 11, kInk); y += 22; }
    }
}

void drawMenu(const Game& g) {
    H->gradientV(0, 0, SW, SH, rgba(0, 0, 0, 50), rgba(0, 0, 0, 175));
    H->shadowText("FLIGHT DECK", 60, 44, 46, rgba(245, 240, 220));
    H->shadowText("Carrier aviation in the Pacific, 1944", 64, 108, 13, rgba(220, 215, 190));
    // aircraft
    float y = 150;
    H->shadowText("AIRCRAFT", 64, y, 11, kDim);
    y += 22;
    for (int t = 0; t < int(Type::COUNT); ++t) {
        const AircraftDef& d = aircraftDef(Type(t));
        const bool sel = t == g.acSel;
        char b[96]; std::snprintf(b, sizeof b, "%s  (%s)", d.name, d.nation == Nation::USN ? "USN" : "IJN");
        if (sel) H->roundRect(50, y - 4, 390, 26, 8, rgba(120, 180, 255, int(60 + 30 * std::sin(g.menuTime * 4))));
        H->shadowText(b, 64, y, 14, sel ? rgba(190, 225, 255) : rgba(210, 210, 200));
        y += 30;
    }
    y += 14;
    H->shadowText("MISSION", 64, y, 11, kDim);
    y += 22;
    const int n = int(MissionType::COUNT);
    for (int i = 0; i < n; ++i) {
        const MissionType mt = MissionType(i);
        const bool sel = i == g.sel;
        const char* title = mt == MissionType::Sortie ? sortieTitle(Type(g.acSel)) : missionInfo(mt).title;
        if (sel) H->roundRect(50, y - 5, 390, 32, 8, rgba(255, 200, 90, int(60 + 30 * std::sin(g.menuTime * 4))));
        H->shadowText(title, 64, y, 19, sel ? rgba(255, 220, 140) : rgba(220, 220, 210));
        y += 38;
    }
    const MissionType mt = MissionType(g.sel);
    const char* title = mt == MissionType::Sortie ? sortieTitle(Type(g.acSel)) : missionInfo(mt).title;
    const char* brief = mt == MissionType::Sortie ? sortieBriefing(Type(g.acSel)) : missionInfo(mt).briefing;
    const float bx = 490, by = 170, bw = SW - bx - 50;
    H->roundRect(bx - 16, by - 16, bw + 32, 300, 10, rgba(0, 0, 0, 150));
    H->shadowText(title, bx, by, 22, rgba(255, 220, 140));
    const AircraftDef& d = aircraftDef(Type(g.acSel));
    char b[160]; std::snprintf(b, sizeof b, "%s  -  %s, %s", d.name, d.engine.name, d.nation == Nation::USN ? "off USS Coral Strait" : "off IJN Amagumo");
    H->shadowText(b, bx, by + 34, 11, rgba(190, 210, 230));
    wrapText(brief, bx, by + 62, bw, 12, rgba(230, 230, 220), 20);
    H->shadowText("Up/Down mission   Left/Right aircraft   Enter fly   A fly on autopilot   F9 controls   Esc quit", 60, SH - 40, 12, rgba(200, 200, 190));
    H->shadowText("Vought F4U-1D  /  Douglas SBD-5  /  Mitsubishi A6M5  /  Nakajima B5N2", SW - 520, SH - 64, 11, rgba(170, 170, 160));
}

void drawDebrief(const Game& g) {
    H->rect(0, 0, SW, SH, rgba(0, 0, 0, 150));
    const float x = SW * 0.5f - 340, y = SH * 0.5f - 190;
    H->roundRect(x - 20, y - 20, 720, 400, 10, rgba(10, 12, 14, 220));
    H->shadowText(g.m.success ? "MISSION SUCCESS" : "MISSION OVER", x, y, 34, g.m.success ? kGreen : kAmber);
    const std::string d = debrief(g.w, g.m);
    float ly = y + 56;
    size_t pos = 0;
    while (pos <= d.size() && ly < y + 330) {
        size_t nl = d.find('\n', pos);
        if (nl == std::string::npos) nl = d.size();
        H->shadowText(d.substr(pos, nl - pos).c_str(), x, ly, 12, kInk);
        ly += 19; pos = nl + 1;
    }
    H->shadowText("Enter: menu    R: fly again", x, y + 345, 12, kDim);
}

}  // namespace

void FdHud::_draw() {
    if (!game_) return;
    if (font_.is_null()) font_ = ThemeDB::get_singleton()->get_fallback_font();
    H = this;
    SW = get_size().x; SH = get_size().y;
    if (game_->hs.hidden) return;
    if (game_->mode == Mode::Menu) { drawMenu(*game_); return; }
    drawHud(*game_);
    if (game_->mode == Mode::Debrief) drawDebrief(*game_);
}

}  // namespace fd
