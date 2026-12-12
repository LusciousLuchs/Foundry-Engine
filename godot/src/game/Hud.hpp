#pragma once
// The 2D overlay, drawn with Godot's canvas API from C++: cockpit instrument panel and reflector sight, a data strip
// in the outside views, labels, the radio log, the LSO (or the IJN deck lights), the damage panel, g-effects,
// windscreen oil and cracks, the menu and the debrief.
#include "Game.hpp"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

namespace fd {

class FdHud : public godot::Control {
    GDCLASS(FdHud, godot::Control)
protected:
    static void _bind_methods() {}
public:
    void setGame(const Game* g) { game_ = g; }
    void _draw() override;

    // drawing kit (raylib-like, top-left text positions)
    void text(const char* s, float x, float y, int size, godot::Color c);
    void textC(const char* s, float x, float y, int size, godot::Color c);
    void shadowText(const char* s, float x, float y, int size, godot::Color c);
    float measure(const char* s, int size);
    void line(godot::Vector2 a, godot::Vector2 b, float w, godot::Color c) { draw_line(a, b, c, w, true); }
    void disc(godot::Vector2 c, float r, godot::Color k) { draw_circle(c, r, k); }
    void circleLines(godot::Vector2 c, float r, godot::Color k, float w = 1.0f) { draw_arc(c, r, 0, 6.2832f, 48, k, w, true); }
    void ring(godot::Vector2 c, float r0, float r1, godot::Color k) { draw_arc(c, (r0 + r1) * 0.5f, 0, 6.2832f, 64, k, r1 - r0); }
    void rect(float x, float y, float w, float h, godot::Color c) { draw_rect(godot::Rect2(x, y, w, h), c); }
    void rectLines(float x, float y, float w, float h, float t, godot::Color c) { draw_rect(godot::Rect2(x, y, w, h), c, false, t); }
    void roundRect(float x, float y, float w, float h, float radius, godot::Color c);
    void triangle(godot::Vector2 a, godot::Vector2 b, godot::Vector2 c, godot::Color k);
    void gradientV(float x, float y, float w, float h, godot::Color top, godot::Color bottom);
    godot::Vector2 screen() const { return get_size(); }

private:
    const Game* game_ = nullptr;
    godot::Ref<godot::Font> font_;
    godot::Ref<godot::StyleBoxFlat> box_;
};

}  // namespace fd
