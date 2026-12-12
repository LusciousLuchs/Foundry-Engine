// 2D overlay: instrument panel and reflector sight in the cockpit, a compact data strip outside, aircraft labels,
// the radio log, the LSO's paddles, the damage panel (Tab), grey-out / blackout / red-out, a smeared or cracked
// windscreen, and the menu / debrief screens.
#include "Gfx.hpp"
#include <cmath>
#include <cstdio>
#include <vector>

namespace gfx {
using namespace pac;

namespace {

const Color kPanel{34, 36, 34, 255}, kFace{14, 14, 14, 255}, kInk{236, 232, 214, 255}, kNeedle{240, 236, 220, 255};
const Color kAmber{255, 190, 60, 255}, kRed{235, 60, 50, 255}, kGreen{110, 220, 110, 255}, kDim{160, 160, 150, 255};

void text(const char* s, float x, float y, int size, Color c) { DrawText(s, int(x), int(y), size, c); }
void textC(const char* s, float x, float y, int size, Color c) { DrawText(s, int(x - MeasureText(s, size) * 0.5f), int(y), size, c); }
void shadowText(const char* s, float x, float y, int size, Color c) {
    DrawText(s, int(x) + 1, int(y) + 1, size, {0, 0, 0, (unsigned char)(c.a * 0.8f)});
    DrawText(s, int(x), int(y), size, c);
}
Vector2 polar(float cx, float cy, float r, float angDeg) {   // 0 = up, clockwise
    const float a = angDeg * kDeg;
    return {cx + std::sin(a) * r, cy - std::cos(a) * r};
}
void needle(float cx, float cy, float r, float angDeg, float thick, Color c) {
    DrawLineEx(polar(cx, cy, -r * 0.15f, angDeg), polar(cx, cy, r, angDeg), thick, c);
}
void bezel(float cx, float cy, float r, const char* label) {
    DrawCircleV({cx, cy}, r + 4, {58, 58, 56, 255});
    DrawCircleV({cx, cy}, r + 1, {20, 20, 20, 255});
    DrawCircleV({cx, cy}, r, kFace);
    if (label) textC(label, cx, cy + r * 0.38f, 10, kDim);
}
// Linear-scale dial: value v over [v0, v1] mapped to angles [a0, a1] (degrees, 0 up, clockwise).
void scale(float cx, float cy, float r, float v0, float v1, float a0, float a1, float major, int minorPer, float labelDiv, bool labels = true, float labelStep = 0) {
    const int n = int(std::round((v1 - v0) / major));
    for (int i = 0; i <= n * minorPer; ++i) {
        const float v = v0 + major * float(i) / float(minorPer);
        const float a = a0 + (a1 - a0) * (v - v0) / (v1 - v0);
        const bool maj = i % minorPer == 0;
        DrawLineEx(polar(cx, cy, r * (maj ? 0.78f : 0.87f), a), polar(cx, cy, r * 0.97f, a), maj ? 2.0f : 1.0f, kInk);
        const float rel = labelStep > 0 ? std::fmod(std::fabs(v - v0) + 1e-3f, labelStep) : 0.0f;
        if (maj && labels && rel < 2e-3f) {
            char b[16]; std::snprintf(b, sizeof b, "%g", v / labelDiv);
            const Vector2 p = polar(cx, cy, r * 0.6f, a);
            textC(b, p.x, p.y - 6, 10, kInk);
        }
    }
}
float mapA(float v, float v0, float v1, float a0, float a1) { return a0 + (a1 - a0) * clampf((v - v0) / (v1 - v0), 0, 1); }

void airspeed(float cx, float cy, float r, float kt) {
    bezel(cx, cy, r, "KNOTS");
    scale(cx, cy, r, 0, 450, -150, 150, 50, 5, 1, true, 100);
    needle(cx, cy, r * 0.92f, mapA(kt, 0, 450, -150, 150), 2.5f, kNeedle);
}
void altimeter(float cx, float cy, float r, float ft) {
    bezel(cx, cy, r, nullptr);
    scale(cx, cy, r, 0, 10, 0, 360, 1, 5, 1);
    needle(cx, cy, r * 0.92f, std::fmod(ft, 1000.0f) / 1000.0f * 360.0f, 2.0f, kNeedle);
    needle(cx, cy, r * 0.6f, std::fmod(ft, 10000.0f) / 10000.0f * 360.0f, 4.0f, kNeedle);
    needle(cx, cy, r * 0.98f, std::fmod(ft, 100000.0f) / 100000.0f * 360.0f, 1.0f, {200, 200, 200, 255});
    textC("ALT", cx, cy + r * 0.32f, 10, kDim);
}
void attitude(float cx, float cy, float r, float pitchDeg, float bankDeg, bool tumbled) {
    bezel(cx, cy, r, nullptr);
    if (tumbled) { textC("CAGED", cx, cy - 6, 10, kAmber); return; }
    const float b = bankDeg * kDeg;
    const Vector2 nUp{std::sin(b), -std::cos(b)};   // screen direction of "up" in the horizon frame
    const float off = clampf(pitchDeg, -40, 40) / 40.0f * r * 0.8f;
    const Vector2 h0{cx - nUp.x * off, cy - nUp.y * off};
    // ground fill: triangles from the circle points below the horizon line
    const int N = 48;
    std::vector<Vector2> poly;
    auto side = [&](Vector2 p) { return (p.x - h0.x) * nUp.x + (p.y - h0.y) * nUp.y; };
    for (int i = 0; i < N; ++i) {
        const float a0 = 2 * kPi * float(i) / N, a1 = 2 * kPi * float(i + 1) / N;
        const Vector2 p0{cx + std::cos(a0) * r, cy + std::sin(a0) * r}, p1{cx + std::cos(a1) * r, cy + std::sin(a1) * r};
        const float s0 = side(p0), s1 = side(p1);
        if (s0 < 0) poly.push_back(p0);
        if ((s0 < 0) != (s1 < 0)) { const float t = s0 / (s0 - s1); poly.push_back({p0.x + (p1.x - p0.x) * t, p0.y + (p1.y - p0.y) * t}); }
    }
    DrawCircleV({cx, cy}, r, {70, 130, 200, 255});
    if (poly.size() >= 3) {
        Vector2 c{0, 0}; for (auto& p : poly) { c.x += p.x; c.y += p.y; } c.x /= float(poly.size()); c.y /= float(poly.size());
        for (size_t i = 0; i < poly.size(); ++i) DrawTriangle(c, poly[i], poly[(i + 1) % poly.size()], {120, 85, 50, 255});
    }
    // horizon bar and pitch ladder
    const Vector2 along{std::cos(b), std::sin(b)};
    for (int k = -2; k <= 2; ++k) {
        const float o = off - float(k) * 10.0f / 40.0f * r * 0.8f;
        const Vector2 m{cx - nUp.x * o, cy - nUp.y * o};
        const float L = k == 0 ? r * 0.95f : r * 0.3f;
        if (std::fabs(o) > r * 0.85f && k != 0) continue;
        DrawLineEx({m.x - along.x * L, m.y - along.y * L}, {m.x + along.x * L, m.y + along.y * L}, k == 0 ? 2.0f : 1.0f, WHITE);
    }
    // bank index and the fixed miniature aircraft
    DrawTriangle(polar(cx, cy, r * 0.98f, -bankDeg), polar(cx, cy, r * 0.82f, -bankDeg - 6), polar(cx, cy, r * 0.82f, -bankDeg + 6), WHITE);
    DrawLineEx({cx - r * 0.55f, cy}, {cx - r * 0.18f, cy}, 3, kAmber);
    DrawLineEx({cx + r * 0.18f, cy}, {cx + r * 0.55f, cy}, 3, kAmber);
    DrawCircleV({cx, cy}, 3, kAmber);
}
void gyro(float cx, float cy, float r, float hdgDeg) {
    bezel(cx, cy, r, nullptr);
    for (int d = 0; d < 360; d += 10) {
        const float a = float(d) - hdgDeg;
        const bool maj = d % 30 == 0;
        DrawLineEx(polar(cx, cy, r * (maj ? 0.75f : 0.85f), a), polar(cx, cy, r * 0.97f, a), maj ? 2.0f : 1.0f, kInk);
        if (maj) {
            char b[8];
            if (d == 0) std::snprintf(b, sizeof b, "N"); else if (d == 90) std::snprintf(b, sizeof b, "E");
            else if (d == 180) std::snprintf(b, sizeof b, "S"); else if (d == 270) std::snprintf(b, sizeof b, "W");
            else std::snprintf(b, sizeof b, "%d", d / 10);
            const Vector2 p = polar(cx, cy, r * 0.56f, a);
            textC(b, p.x, p.y - 6, 10, d % 90 == 0 ? kAmber : kInk);
        }
    }
    DrawTriangle({cx, cy - r + 2}, {cx - 5, cy - r - 6}, {cx + 5, cy - r - 6}, kAmber);
    DrawLineEx({cx, cy - r * 0.4f}, {cx, cy + r * 0.4f}, 2, kAmber);
    DrawLineEx({cx - r * 0.3f, cy - r * 0.05f}, {cx + r * 0.3f, cy - r * 0.05f}, 2, kAmber);
}
void turnSlip(float cx, float cy, float r, float turnRateDegS, float slip) {
    bezel(cx, cy, r, "TURN");
    for (int k = -1; k <= 1; k += 2) DrawLineEx(polar(cx, cy, r * 0.7f, float(k) * 18), polar(cx, cy, r * 0.95f, float(k) * 18), 2, kInk);
    DrawLineEx(polar(cx, cy, r * 0.7f, 0), polar(cx, cy, r * 0.95f, 0), 1, kInk);
    needle(cx, cy, r * 0.9f, clampf(turnRateDegS / 3.0f * 18.0f, -40, 40), 3, kNeedle);
    // ball in the glass tube
    const float by = cy + r * 0.5f;
    DrawRectangleRounded({cx - r * 0.6f, by - 6, r * 1.2f, 12}, 1.0f, 6, {40, 40, 36, 255});
    DrawLine(int(cx - 6), int(by - 6), int(cx - 6), int(by + 6), kInk);
    DrawLine(int(cx + 6), int(by - 6), int(cx + 6), int(by + 6), kInk);
    DrawCircleV({cx + clampf(-slip / (8 * kDeg), -1, 1) * r * 0.5f, by}, 5, {20, 20, 20, 255});
    DrawCircleLinesV({cx + clampf(-slip / (8 * kDeg), -1, 1) * r * 0.5f, by}, 5, kInk);
}
void vsi(float cx, float cy, float r, float fpm) {
    bezel(cx, cy, r, nullptr);
    scale(cx, cy, r, -6000, 6000, -90 - 170, -90 + 170, 1000, 2, 1000, true, 2000);
    needle(cx, cy, r * 0.92f, mapA(fpm, -6000, 6000, -260, 80), 2.5f, kNeedle);

}
void gmeter(float cx, float cy, float r, float g, float gMax, float gMin) {
    bezel(cx, cy, r, "G");
    scale(cx, cy, r, -5, 12, -150, 150, 1, 1, 1, false);
    for (int v : {-4, 0, 4, 8, 12}) { char b[8]; std::snprintf(b, sizeof b, "%d", v); Vector2 p = polar(cx, cy, r * 0.6f, mapA(float(v), -5, 12, -150, 150)); textC(b, p.x, p.y - 6, 10, kInk); }
    needle(cx, cy, r * 0.85f, mapA(gMax, -5, 12, -150, 150), 1.0f, {255, 150, 60, 255});
    needle(cx, cy, r * 0.85f, mapA(gMin, -5, 12, -150, 150), 1.0f, {255, 150, 60, 255});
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
    DrawLineEx(polar(cx, cy, r * 0.8f, mapA(redline / 100, 0, 35, -150, 150)), polar(cx, cy, r * 0.97f, mapA(redline / 100, 0, 35, -150, 150)), 3, kRed);
    needle(cx, cy, r * 0.92f, mapA(rpm / 100, 0, 35, -150, 150), 2.5f, kNeedle);
}
// Engine gauge unit: three small needles (oil press, fuel press stand-in = fuel qty, oil temp) + CHT
void miniGauge(float cx, float cy, float r, const char* label, float v, float v0, float v1, float lo, float hi, bool alarm) {
    DrawCircleV({cx, cy}, r + 2, {58, 58, 56, 255});
    DrawCircleV({cx, cy}, r, kFace);
    // green arc
    for (float x = lo; x < hi; x += (v1 - v0) / 40) DrawLineEx(polar(cx, cy, r * 0.82f, mapA(x, v0, v1, -120, 120)), polar(cx, cy, r * 0.95f, mapA(x, v0, v1, -120, 120)), 2, {60, 160, 60, 255});
    needle(cx, cy, r * 0.9f, mapA(v, v0, v1, -120, 120), 2.0f, alarm ? kRed : kNeedle);
    textC(label, cx, cy + r * 0.3f, 10, alarm ? kRed : kDim);
}
void lamp(float x, float y, const char* label, bool on, Color c) {
    DrawRectangle(int(x), int(y), 54, 16, {20, 20, 20, 255});
    DrawRectangle(int(x) + 1, int(y) + 1, 52, 14, on ? c : Color{50, 48, 44, 255});
    textC(label, x + 27, y + 1, 10, on ? Color{20, 20, 20, 255} : Color{110, 105, 95, 255});
}

// ---------------- reflector gunsight ----------------
void gunsight(const World& w, const Aircraft& a, const CameraState& cam) {
    // the sight is fixed to the airframe: project the boresight (guns converge ~ 300 yd, sight depressed a little)
    Vector2 c;
    const V3 aimB = norm(V3{1, 0.012f, 0});
    if (!project(cam, a.toWorld(a.def->eye) + a.rot.rotate(aimB) * 300.0f, c)) return;
    const float H = float(GetScreenHeight());
    const float mil = H / (2 * std::tan(cam.fovy * 0.5f * kDeg)) * 0.001f;   // pixels per milliradian
    const bool usn = a.side == Nation::USN;
    const Color sc = usn ? Color{255, 150, 70, 200} : Color{255, 200, 90, 200};
    DrawCircleLinesV(c, 50 * mil, sc);   // 100 mil ring (Mk 8)
    DrawCircleLinesV(c, 50 * mil + 1, sc);
    DrawCircleV(c, 2.5f, sc);
    for (int k = 0; k < 4; ++k) {
        const float an = float(k) * kPi * 0.5f;
        const Vector2 d{std::cos(an), std::sin(an)};
        DrawLineEx({c.x + d.x * 8, c.y + d.y * 8}, {c.x + d.x * 22 * mil, c.y + d.y * 22 * mil}, 1.5f, sc);
    }
    // lead hint: where a target turning now would be if hit (only the computed point when locked on the padlock target)
    (void)w;
}

// ---------------- labels ----------------
void labels(const World& w, const CameraState& cam, const Aircraft& me) {
    std::vector<Vector2> used;
    for (const auto& ap : w.aircraft) {
        const Aircraft& o = *ap;
        if (o.id == me.id || o.status == Status::Sunk || o.pos.y < -2) continue;
        const float d = len(o.pos - cam.eye);
        if (d > 12000) continue;
        Vector2 p;
        if (!project(cam, o.pos, p)) continue;
        const bool foe = o.side != me.side;
        Color c = foe ? Color{255, 90, 80, 210} : Color{120, 180, 255, 200};
        if (!o.alive()) c = {150, 150, 150, 150};
        if (d > 3500) DrawRectangle(int(p.x) - 1, int(p.y) - 1, 3, 3, {20, 20, 20, 230});   // a speck at long range
        if (d < 150) continue;
        bool crowded = false;
        for (const Vector2& u : used) if (std::fabs(u.x - p.x) < 70 && std::fabs(u.y - p.y) < 14) crowded = true;
        if (crowded) { DrawLine(int(p.x) + 2, int(p.y) - 2, int(p.x) + 5, int(p.y) - 5, c); continue; }
        used.push_back(p);
        char b[64];
        std::snprintf(b, sizeof b, "%s %.1f", o.def->nickname, d / 1852.0f);
        text(b, p.x + 8, p.y - 14, 10, c);
        DrawLine(int(p.x) + 2, int(p.y) - 2, int(p.x) + 7, int(p.y) - 7, c);
    }
    const Ship& cv = w.ships[size_t(w.carrier)];
    Vector2 p;
    const V3 cvp = cv.toWorld({0, cv.deckY, 0});
    const float d = len(cvp - cam.eye);
    if (d > 1500 && project(cam, cvp, p)) {
        char b[48]; std::snprintf(b, sizeof b, "CV %.1f nm", d / 1852.0f);
        text(b, p.x + 8, p.y + 4, 10, {200, 230, 255, 200});
    } else if (d > 1500) {   // off-screen: an arrow at the screen edge toward the ship
        const V3 rel = cvp - cam.eye, right = norm(cross(cam.fwd, cam.up));
        const float x = dot(rel, right), y = dot(rel, cam.up);
        const float an = std::atan2(-y, x);
        const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
        const Vector2 e{W * 0.5f + std::cos(an) * (W * 0.45f), H * 0.5f + std::sin(an) * (H * 0.4f)};
        DrawCircleV(e, 4, {200, 230, 255, 180});
        text("CV", e.x + 6, e.y - 6, 10, {200, 230, 255, 200});
    }
}

// ---------------- radio log ----------------
void radioLog(const World& w) {
    float y = 10;
    int shown = 0;
    for (auto it = w.radio.rbegin(); it != w.radio.rend() && shown < 7; ++it, ++shown)
        if (w.time - it->time > 22) break;
    y = 10 + 16.0f * float(shown - 1);
    for (auto it = w.radio.rbegin(); it != w.radio.rend() && shown > 0; ++it, --shown) {
        const float age = w.time - it->time;
        const float a = clampf(1.5f - age / 15.0f, 0, 1);
        Color c = it->kind == Msg::Good ? kGreen : it->kind == Msg::Bad ? Color{255, 110, 90, 255} : it->kind == Msg::Warn ? kAmber
                : it->kind == Msg::Radio ? Color{170, 210, 255, 255} : Color{230, 230, 230, 255};
        c.a = (unsigned char)(255 * a);
        char b[200]; std::snprintf(b, sizeof b, "%02d:%02d  %s", int(it->time) / 60, int(it->time) % 60, it->text.c_str());
        shadowText(b, 12, y, 12, c);
        y -= 16;
    }
}

// ---------------- LSO ----------------
void lsoInset(const World& w) {
    if (!w.lso.active) return;
    const float W = float(GetScreenWidth());
    const float x = W - 170, y = 150;
    DrawRectangleRounded({x - 10, y - 10, 160, 170}, 0.1f, 6, {0, 0, 0, 120});
    textC("LSO", x + 70, y - 6, 10, kDim);
    const float cx = x + 70, cy = y + 70;
    // the man: body, head, arms holding paddles
    DrawRectangle(int(cx - 8), int(cy - 10), 16, 50, {200, 190, 140, 255});
    DrawCircleV({cx, cy - 20}, 9, {200, 160, 120, 255});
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
    // as seen by the pilot: his right arm is on our left
    for (int sd = -1; sd <= 1; sd += 2) {
        const float ang = sd < 0 ? ra : la;
        const Vector2 sh{cx + float(sd) * 8, cy - 6};
        const Vector2 hand{sh.x + float(sd) * std::cos(ang) * 40, sh.y - std::sin(ang) * 40};
        DrawLineEx(sh, hand, 4, {200, 190, 140, 255});
        DrawRectangle(int(hand.x - 9), int(hand.y - 9), 18, 18, {245, 120, 40, 255});
        DrawRectangleLines(int(hand.x - 9), int(hand.y - 9), 18, 18, {255, 240, 200, 255});
    }
    const char* sig = lsoName(w.lso.signal);
    const bool urgent = w.lso.signal == Lso::WaveOff || w.lso.signal == Lso::Cut;
    textC(sig, cx, y + 132, 12, urgent ? (w.lso.signal == Lso::Cut ? kGreen : kRed) : kInk);
}

// ---------------- damage panel ----------------
Color condColor(float c) {
    c = clampf(c, 0, 1);
    return c > 0.5f ? mix(Color{240, 210, 60, 255}, Color{80, 200, 90, 255}, (c - 0.5f) * 2) : mix(Color{220, 50, 40, 255}, Color{240, 210, 60, 255}, c * 2);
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
    const float x0 = 14, y0 = 150, W = 390, H = 520;
    DrawRectangleRounded({x0, y0, W, H}, 0.03f, 6, {8, 10, 12, 215});
    char hdr[96]; std::snprintf(hdr, sizeof hdr, "DAMAGE  %s (%s)", a.id == w.player ? "your aircraft" : a.callsign.c_str(), a.def->nickname);
    text(hdr, x0 + 10, y0 + 8, 12, kInk);
    // plan view of the airframe: each part box from above, nose up
    const Shape& s = a.def->shape;
    const float sc = 150.0f / (s.semiSpan * 2 + 1.0f);
    const float cx = x0 + 100, cy = y0 + 40 + (s.noseX + 0.5f) * sc;
    const int order[] = {P_WING_IN_L, P_WING_IN_R, P_WING_OUT_L, P_WING_OUT_R, P_FUS_AFT, P_FUS_FWD, P_STAB_L, P_STAB_R, P_FIN,
                         P_AIL_L, P_AIL_R, P_ELEV_L, P_ELEV_R, P_RUDDER, P_ENGINE, P_OILTANK, P_FUEL_FUS, P_FUEL_L, P_FUEL_R, P_PILOT,
                         P_GEAR_L, P_GEAR_R, P_HOOK, P_GUNS_L, P_GUNS_R, P_GUNS_COWL};
    const bool blink = std::fmod(w.time, 0.6f) < 0.3f;
    for (int p : order) {
        const PartDef& pd = a.def->parts[p];
        if (!pd.present) continue;
        float zx0 = pd.box.lo.z, zx1 = pd.box.hi.z;
        if (p == P_FIN || p == P_RUDDER) { zx0 = -0.12f; zx1 = 0.12f; }
        const Rectangle r{cx + zx0 * sc, cy - pd.box.hi.x * sc, std::max(2.0f, (zx1 - zx0) * sc), std::max(2.0f, (pd.box.hi.x - pd.box.lo.x) * sc)};
        const float c = partCond(a, p);
        const bool inner = pd.kind != PartKind::Panel && pd.kind != PartKind::Fuselage && pd.kind != PartKind::ControlSurface;
        bool burning = false;
        for (const Tank& t : a.tanks) if (t.part == p && t.fire > 0) burning = true;
        if (p == P_ENGINE && a.eng.fire > 0) burning = true;
        if (c < 0) { DrawRectangleLinesEx(r, 1, {200, 60, 50, 160}); continue; }
        Color col = condColor(c);
        if (inner) col.a = 230; else col.a = 120;
        if (burning && blink) col = {255, 120, 20, 255};
        DrawRectangleRec(r, col);
        DrawRectangleLinesEx(r, 1, {0, 0, 0, 120});
    }
    // systems text
    float ty = y0 + 34;
    const float tx = x0 + 205;
    auto line = [&](const char* t, Color c) { text(t, tx, ty, 10, c); ty += 14; };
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
        const bool gone = a.parts[t.part].detached;
        if (gone) std::snprintf(b, sizeof b, "%-8s shot away", tn[i]);
        else std::snprintf(b, sizeof b, "%-8s %4.0f/%3.0f L %s%s", tn[i], t.fuel, t.cap, t.fire > 0 ? "FIRE " : "",
                           t.leakCm2 > 0.01f ? "leak" : t.sealedCm2 > 0.01f ? "sealed" : "");
        line(b, t.fire > 0 ? kRed : t.leakCm2 > 0.01f ? kAmber : kInk);
    }
    ty += 4;
    if (a.pilot.dead) std::snprintf(b, sizeof b, "PILOT  KILLED");
    else std::snprintf(b, sizeof b, "PILOT  %s %.0f%%%s", a.pilot.health < 1 ? "wounded" : "ok", a.pilot.health * 100, a.pilot.bleed > 0 ? "  bleeding" : "");
    line(b, a.pilot.health < 0.5f ? kRed : a.pilot.health < 1 ? kAmber : kGreen);
    if (a.windscreenOil || a.windscreenCracks > 0) line(a.windscreenOil ? "WINDSCREEN oil-smeared" : "WINDSCREEN cracked", kAmber);
    ty += 4;
    std::snprintf(b, sizeof b, "WINGS  L %.0f%%  R %.0f%%", a.wingIntegrity(0) * 100, a.wingIntegrity(1) * 100);
    line(b, std::min(a.wingIntegrity(0), a.wingIntegrity(1)) < 0.5f ? kRed : kInk);
    std::snprintf(b, sizeof b, "SKIN holes %.0f cm2   hits %d", a.totalHoles() * 1e4f, int(a.marks.size())); line(b, kInk);
    const char* cn[4] = {"elevator", "rudder", "L aileron", "R aileron"};
    const int cp[4] = {P_CABLE_ELEV, P_CABLE_RUD, P_CABLE_AIL_L, P_CABLE_AIL_R};
    const int sp[4] = {P_ELEV_L, P_RUDDER, P_AIL_L, P_AIL_R};
    for (int i = 0; i < 4; ++i) {
        if (a.parts[cp[i]].severed) { std::snprintf(b, sizeof b, "CONTROLS %s cable CUT", cn[i]); line(b, kRed); }
        else if (a.parts[sp[i]].jammed) { std::snprintf(b, sizeof b, "CONTROLS %s jammed", cn[i]); line(b, kAmber); }
        else if (a.parts[sp[i]].detached) { std::snprintf(b, sizeof b, "CONTROLS %s gone", cn[i]); line(b, kRed); }
    }
    line(a.hydraulics ? "HYDRAULICS ok" : (a.emergencyGearUsed ? "HYDRAULICS out (bottle used)" : "HYDRAULICS out"), a.hydraulics ? kInk : kAmber);
    ty += 4;
    for (size_t g = 0; g < a.def->guns.size(); ++g) {
        const bool usable = a.gunUsable(int(g));
        std::snprintf(b, sizeof b, "GUN %zu %-14s %4d %s", g + 1, partName(a.def->guns[g].part), a.ammo[g],
                      a.gunsJammed[g] ? "DAMAGED" : a.gunFeedJam[g] ? "JAMMED (K)" : a.ammo[g] <= 0 ? "empty" : "");
        line(b, usable ? kInk : kAmber);
    }
    // the player's own damage messages, newest first
    if (a.id != w.player) return;
    ty = std::max(ty + 6, y0 + 220);
    text("LOG", x0 + 10, ty, 10, kDim); ty += 14;
    int n = 0;
    for (auto it = w.radio.rbegin(); it != w.radio.rend() && n < 14 && ty < y0 + H - 14; ++it) {
        if (it->kind != Msg::Bad && it->kind != Msg::Warn) continue;
        char t[160]; std::snprintf(t, sizeof t, "%02d:%02d %s", int(it->time) / 60, int(it->time) % 60, it->text.c_str());
        text(t, x0 + 10, ty, 10, it->kind == Msg::Bad ? Color{255, 140, 120, 255} : kAmber);
        ty += 13; ++n;
    }
}

// ---------------- cockpit panel ----------------
void instrumentPanel(const World& w, const Aircraft& a) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    const float ph = 200, py = H - ph;
    // coaming and panel
    DrawRectangle(0, int(py) - 12, int(W), 14, {20, 22, 20, 255});
    DrawRectangle(0, int(py), int(W), int(ph), kPanel);
    for (int k = 0; k < 6; ++k) DrawCircleV({40.0f + float(k) * 245.0f, py + 8}, 2, {80, 80, 76, 255});   // screws
    const Euler e = toEuler(a.rot);
    static float gMax = 1, gMin = 1;
    if (a.timeAlive < 0.1f) { gMax = gMin = 1; }
    gMax = std::max(gMax, a.gLoad); gMin = std::min(gMin, a.gLoad);
    const float cx = W * 0.5f, y1 = py + 62, y2 = py + 152, r1 = 50, r2 = 34;
    const float bankDeg = e.bank / kDeg, pitchDeg = e.pitch / kDeg;
    // flight group: airspeed, attitude, altimeter over turn & slip, directional gyro, rate of climb
    airspeed(cx - 120, y1, r1, a.ias / kKnot);
    attitude(cx, y1, r1, pitchDeg, bankDeg, std::fabs(pitchDeg) > 70);
    altimeter(cx + 120, y1, r1, a.altitude / kFoot);
    turnSlip(cx - 120, y2, r2, -a.omega.y / kDeg, a.slip);
    gyro(cx, y2, r2, e.heading / kDeg);
    vsi(cx + 120, y2, r2, a.vs / kFoot * 60);
    // engine group
    const EngineState& en = a.eng;
    manifold(cx + 250, y1, 44, en.manifold);
    tach(cx + 360, y1, 44, en.rpm, a.def->engine.rpmMax);
    miniGauge(cx + 225, y2, 24, "OIL P", en.oilP, 0, 120, 60, 95, en.oilP < 40 && en.running);
    miniGauge(cx + 285, y2, 24, "OIL T", en.oilT, 0, 120, 60, 95, en.oilT > 100);
    miniGauge(cx + 345, y2, 24, "CYL", en.cht, 0, 300, 150, 232, en.cht > 260);
    const float fuelGal = a.fuelTotal() / 3.785f, capGal = (a.tanks[0].cap + a.tanks[1].cap + a.tanks[2].cap) / 3.785f;
    miniGauge(cx + 405, y2, 24, "FUEL", fuelGal, 0, capGal, capGal * 0.25f, capGal, fuelGal < capGal * 0.12f);
    // left group: accelerometer, warning lamps, levers, ammunition counters
    gmeter(cx - 250, y1, 44, a.gLoad, gMax, gMin);
    const float lampX = cx - 550;
    float ly = py + 14;
    const bool unsafe = a.gearPos > 0.05f && a.gearPos < 0.95f;
    lamp(lampX, ly, "GEAR UP", a.gearPos < 0.05f, kGreen); lamp(lampX + 58, ly, "GEAR DN", a.gearPos > 0.95f, kGreen); ly += 20;
    lamp(lampX, ly, "UNSAFE", unsafe, kAmber); lamp(lampX + 58, ly, "HOOK", a.hookPos > 0.9f, kGreen); ly += 20;
    lamp(lampX, ly, "FIRE", a.onFire(), kRed); lamp(lampX + 58, ly, "OIL", en.oilP < 40 && en.running, kRed); ly += 20;
    lamp(lampX, ly, "WEP", a.ctl.wep && en.wepLeft > 0, kAmber); lamp(lampX + 58, ly, "COWL", a.ctl.cowlOpen, kAmber); ly += 20;
    lamp(lampX, ly, "BRAKE", a.ctl.brakes, kAmber); lamp(lampX + 58, ly, "STALL", a.stallWarning > 0.5f, kRed); ly += 26;
    char b[96];
    std::snprintf(b, sizeof b, "FLAPS %3.0f%%", a.flapPos * 100); text(b, lampX, ly, 10, kInk); ly += 14;
    std::snprintf(b, sizeof b, "TRIM  %+.2f %+.2f", a.ctl.trimPitch, a.ctl.trimYaw); text(b, lampX, ly, 10, kInk); ly += 14;
    std::snprintf(b, sizeof b, "THROT %3.0f%%%s", a.ctl.throttle * 100, a.ctl.wep ? " WEP" : ""); text(b, lampX, ly, 10, kInk);
    float ax = cx - 400;
    for (size_t g = 0; g < a.def->guns.size(); ++g) {
        const bool ok = a.gunUsable(int(g));
        std::snprintf(b, sizeof b, "%d", a.ammo[g]);
        DrawRectangle(int(ax), int(y2 - 8), 30, 16, {10, 10, 10, 255});
        textC(b, ax + 15, y2 - 7, 10, ok ? kInk : kRed);
        ax += 33;
    }
    text("ROUNDS", cx - 400, y2 + 12, 10, kDim);
    (void)w;
}

void dataStrip(const Aircraft& a) {
    const float H = float(GetScreenHeight());
    const Euler e = toEuler(a.rot);
    char b[256];
    std::snprintf(b, sizeof b, "IAS %3.0f kt   ALT %5.0f ft   HDG %03.0f   VS %+5.0f fpm   G %+4.1f   THR %3.0f%%%s   FUEL %3.0f gal   RPM %4.0f   %s%s%s",
                  a.ias / kKnot, a.altitude / kFoot, e.heading / kDeg, a.vs / kFoot * 60, a.gLoad, a.ctl.throttle * 100, a.ctl.wep ? " WEP" : "",
                  a.fuelTotal() / 3.785f, a.eng.rpm, a.gearPos > 0.95f ? "GEAR " : a.gearPos > 0.05f ? "gear " : "", a.flapPos > 0.05f ? "FLAPS " : "",
                  a.hookPos > 0.9f ? "HOOK" : "");
    DrawRectangle(0, int(H) - 26, GetScreenWidth(), 26, {0, 0, 0, 140});
    shadowText(b, 12, H - 20, 12, kInk);
}

void windscreen(const Aircraft& a) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    if (a.windscreenOil) {
        Rng r(uint64_t(a.id) * 31 + 5);
        for (int k = 0; k < 40; ++k) {
            const float x = W * 0.5f + r.normal() * W * 0.13f, y = H * 0.38f + r.normal() * H * 0.12f;
            DrawCircleV({x, y}, r.range(18, 60), {60, 42, 18, 70});
        }
        for (int k = 0; k < 20; ++k) {   // streaks blown back over the screen
            const float x = W * 0.5f + r.normal() * W * 0.15f, y = H * 0.25f + r.uniform() * H * 0.3f;
            DrawLineEx({x, y}, {x + r.normal() * 10, y + r.range(30, 110)}, r.range(2, 6), {50, 36, 14, 110});
        }
    }
    if (a.windscreenCracks > 0) {
        Rng r(uint64_t(a.id) * 17 + 3);
        const int n = int(1 + a.windscreenCracks * 3);
        for (int k = 0; k < n; ++k) {
            const Vector2 c{W * 0.5f + r.normal() * 120, H * 0.36f + r.normal() * 60};
            DrawCircleV(c, 5, {230, 240, 255, 150});
            for (int j = 0; j < 9; ++j) {
                Vector2 p = c; float an = r.range(0, 2 * kPi);
                for (int s = 0; s < 4; ++s) {
                    const Vector2 q{p.x + std::cos(an) * r.range(15, 45), p.y + std::sin(an) * r.range(15, 45)};
                    DrawLineEx(p, q, 1.2f, {235, 245, 255, 150});
                    p = q; an += r.normal() * 0.5f;
                }
            }
        }
    }
}

void gEffects(const Aircraft& a) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    const Vector2 c{W * 0.5f, H * 0.5f};
    const float R = std::sqrt(W * W + H * H) * 0.55f;
    if (a.pilot.dead) { DrawRectangle(0, 0, int(W), int(H), {0, 0, 0, 255}); return; }
    // grey-out narrows to a tunnel, then blackout
    const float bo = clampf(a.pilot.blackout, 0, 1), ro = clampf(a.pilot.redout, 0, 1);
    if (bo > 0.02f) {
        const float inner = R * (1 - bo * 0.95f);
        for (int k = 0; k < 10; ++k) {
            const float r0 = inner + (R - inner) * float(k) / 10, r1 = inner + (R - inner) * float(k + 1) / 10;
            DrawRing(c, r0, r1 + 1, 0, 360, 48, {0, 0, 0, (unsigned char)(255 * clampf(float(k + 1) / 6.0f, 0, 1) * std::min(1.0f, bo * 1.5f))});
        }
        DrawRectangle(0, 0, int(W), int(H), {20, 20, 20, (unsigned char)(255 * smooth01((bo - 0.5f) * 2))});
    }
    if (ro > 0.02f) DrawRectangle(0, 0, int(W), int(H), {140, 0, 0, (unsigned char)(200 * ro)});
    // wounds: a red vignette that pulses with the heart
    if (a.pilot.health < 0.98f) {
        const float hurt = 1 - a.pilot.health;
        const float pulse = 0.6f + 0.4f * std::sin(a.timeAlive * (6 + hurt * 4));
        for (int k = 0; k < 6; ++k)
            DrawRing(c, R * (0.65f + 0.07f * float(k)), R * (0.72f + 0.07f * float(k)), 0, 360, 48,
                     {120, 0, 0, (unsigned char)(60 * hurt * pulse * float(k + 1) / 6)});
        if (a.pilot.health < 0.35f) DrawRectangle(0, 0, int(W), int(H), {0, 0, 0, (unsigned char)(120 * (0.35f - a.pilot.health) / 0.35f)});
    }
}

} // namespace

// ================= public =================
void drawHud(const World& w, const Mission& m, const CameraState& cam, const HudState& hs) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    if (w.player < 0) return;
    const Aircraft& a = w.ac(w.player);
    const bool cockpit = (cam.view == View::Cockpit || cam.view == View::Padlock) && !a.pilot.bailedOut;
    if (hs.inCloud > 0) DrawRectangle(0, 0, int(W), int(H), {235, 238, 242, (unsigned char)(230 * clampf(hs.inCloud * 1.6f, 0, 1))});
    if (hs.labels) labels(w, cam, a);
    if (cockpit) {
        windscreen(a);
        if (a.controllable()) gunsight(w, a, cam);
        instrumentPanel(w, a);
    } else {
        dataStrip(a);
    }
    radioLog(w);
    lsoInset(w);
    // top-right status
    char b[160];
    std::snprintf(b, sizeof b, "%s  %02d:%02d   [%s]%s%s", m.title.c_str(), int(m.time) / 60, int(m.time) % 60, viewName(cam.view),
                  w.playerAutopilot ? "  AUTOPILOT" : "", hs.mouseStick ? "  MOUSE STICK" : "");
    shadowText(b, W - MeasureText(b, 12) - 12, 10, 12, kInk);
    if (hs.timeScale > 1) { std::snprintf(b, sizeof b, "TIME x%d", hs.timeScale); shadowText(b, W - MeasureText(b, 12) - 12, 28, 12, kAmber); }
    // warnings (outside the cockpit the panel lamps are not visible)
    float wy = 56;
    auto warn = [&](const char* t, Color c) { shadowText(t, W - MeasureText(t, 12) - 12, wy, 12, c); wy += 16; };
    const bool blink = std::fmod(w.time, 0.7f) < 0.45f;
    if (a.alive()) {
        if (a.onFire() && blink) warn("FIRE", kRed);
        if (a.stallWarning > 0.5f && a.status == Status::Flying) warn("STALL", kRed);
        if (a.ias > a.def->vne * 0.95f) warn("OVERSPEED", kRed);
        if (a.eng.running && a.eng.oilP < 40) warn("OIL PRESSURE", kAmber);
        if (a.eng.cht > 260) warn("CYLINDER HEAD TEMP", kAmber);
        if (a.eng.seized) warn("ENGINE SEIZED", kRed);
        if (a.fuelTotal() < 40) warn("FUEL LOW", kAmber);
        bool jam = false; for (size_t g = 0; g < a.def->guns.size(); ++g) jam |= a.gunFeedJam[g] && a.ammo[g] > 0;
        if (jam) warn("GUNS JAMMED - K to charge", kAmber);
        if (a.status == Status::Flying && a.altitude < 150 && a.gearPos < 0.5f && a.vs < -3 && a.ias < 110 * kKnot) warn("GEAR UP", kAmber);
    }
    if (hs.damagePanel) {
        const bool other = cam.view == View::Other && cam.otherIdx >= 0 && cam.otherIdx < int(w.aircraft.size());
        damagePanel(w, other ? w.ac(cam.otherIdx) : a);
    }
    if (hs.flashTime > 0 && !hs.flash.empty()) {
        Color c = kAmber; c.a = (unsigned char)(255 * clampf(hs.flashTime, 0, 1));
        shadowText(hs.flash.c_str(), W * 0.5f - MeasureText(hs.flash.c_str(), 24) * 0.5f, H * 0.22f, 24, c);
    }
    if (cockpit || a.pilot.dead) gEffects(a);
    if (hs.paused) {
        DrawRectangle(0, 0, int(W), int(H), {0, 0, 0, 90});
        textC("PAUSED", W * 0.5f, H * 0.42f, 36, kInk);
        textC("P to resume   F9 controls   Esc menu", W * 0.5f, H * 0.42f + 50, 12, kDim);
    }
    if (hs.help) {
        static const char* lines[] = {
            "FLIGHT  W/S or Up/Down pitch   A/D or Left/Right roll   Q/E rudder   M mouse stick",
            "ENGINE  Shift/Ctrl throttle   1-9,0 throttle %   X war emergency power   C cowl flaps",
            "        O fire extinguisher (one bottle)",
            "SYSTEMS G gear   F/V flaps down/up   H hook   B wheel brakes   [ ] pitch trim   ; ' rudder trim",
            "GUNS    Space or left mouse fire   K charge guns (clears jams)",
            "VIEWS   F1 cockpit  F2 chase  F3 orbit  F4 padlock  F5 tower/LSO  F6 fly-by  F7 other (N next)",
            "        right mouse: look / orbit   wheel: zoom",
            "OTHER   Tab damage panel   L labels   T autopilot   PgUp/PgDn time   P pause   J bail out (twice)",
            "        F12 screenshot   Esc menu",
        };
        DrawRectangleRounded({W * 0.5f - 400, H * 0.5f - 110, 800, 200}, 0.05f, 6, {0, 0, 0, 200});
        float y = H * 0.5f - 98;
        for (const char* l : lines) { text(l, W * 0.5f - 385, y, 12, kInk); y += 20; }
    }
}

void drawMenu(int selected, float t) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    DrawRectangleGradientV(0, 0, int(W), int(H), {0, 0, 0, 60}, {0, 0, 0, 170});
    shadowText("CORAL STRAIT", 60, 50, 48, {245, 240, 220, 255});
    shadowText("Carrier air war, Western Pacific, 1944", 64, 110, 12, {220, 215, 190, 255});
    const int n = int(MissionType::COUNT);
    float y = 170;
    for (int i = 0; i < n; ++i) {
        const MissionInfo& mi = missionInfo(MissionType(i));
        const bool sel = i == selected;
        if (sel) DrawRectangleRounded({50, y - 6, 330, 30}, 0.3f, 6, {255, 200, 90, (unsigned char)(60 + 30 * std::sin(t * 4))});
        shadowText(mi.title, 64, y, 24, sel ? Color{255, 220, 140, 255} : Color{220, 220, 210, 255});
        y += 40;
    }
    // briefing panel
    const MissionInfo& mi = missionInfo(MissionType(selected));
    const float bx = 430, by = 170, bw = W - bx - 50;
    DrawRectangleRounded({bx - 16, by - 16, bw + 32, 260}, 0.04f, 6, {0, 0, 0, 150});
    shadowText(mi.title, bx, by, 24, {255, 220, 140, 255});
    // word wrap
    std::string words = mi.briefing, line;
    float ly = by + 40;
    const int maxW = int(bw);
    size_t pos = 0;
    while (pos < words.size()) {
        size_t sp = words.find(' ', pos);
        if (sp == std::string::npos) sp = words.size();
        std::string next = line.empty() ? words.substr(pos, sp - pos) : line + " " + words.substr(pos, sp - pos);
        if (MeasureText(next.c_str(), 12) > maxW) { shadowText(line.c_str(), bx, ly, 12, {230, 230, 220, 255}); ly += 18; line = words.substr(pos, sp - pos); }
        else line = next;
        pos = sp + 1;
    }
    if (!line.empty()) shadowText(line.c_str(), bx, ly, 12, {230, 230, 220, 255});
    shadowText("Up/Down select   Enter fly   A fly on autopilot   F9 controls   Esc quit", 60, H - 40, 12, {200, 200, 190, 255});
    shadowText("Grumman F6F-5 Hellcat  vs  Mitsubishi A6M5 Zero-sen  /  Aichi D3A2 Val", W - 470, H - 40, 12, {170, 170, 160, 255});
}

void drawDebrief(const World& w, const Mission& m) {
    const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
    DrawRectangle(0, 0, int(W), int(H), {0, 0, 0, 150});
    const float x = W * 0.5f - 330, y = H * 0.5f - 170;
    DrawRectangleRounded({x - 20, y - 20, 700, 360}, 0.04f, 6, {10, 12, 14, 220});
    shadowText(m.success ? "MISSION SUCCESS" : "MISSION OVER", x, y, 36, m.success ? kGreen : kAmber);
    const std::string d = debrief(w, m);
    float ly = y + 56;
    size_t pos = 0;
    while (pos <= d.size()) {
        size_t nl = d.find('\n', pos);
        if (nl == std::string::npos) nl = d.size();
        shadowText(d.substr(pos, nl - pos).c_str(), x, ly, 12, kInk);
        ly += 18; pos = nl + 1;
    }
    shadowText("Enter: menu    R: fly again", x, y + 300, 12, kDim);
}

} // namespace gfx
