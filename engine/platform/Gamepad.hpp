#pragma once
// Gamepads (XInput: Xbox-layout controllers; under Proton/Wine, SDL maps other controllers to it).
// Button and axis numbers are raylib's, so the compat layer maps 1:1.
#include <cmath>
#include <cstdint>
#include <cstring>

namespace foundry::platform {

enum GamepadButton : int {
    GAMEPAD_BUTTON_UNKNOWN = 0,
    GAMEPAD_BUTTON_LEFT_FACE_UP, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, GAMEPAD_BUTTON_LEFT_FACE_DOWN, GAMEPAD_BUTTON_LEFT_FACE_LEFT,   // d-pad
    GAMEPAD_BUTTON_RIGHT_FACE_UP, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, GAMEPAD_BUTTON_RIGHT_FACE_LEFT,   // Y B A X
    GAMEPAD_BUTTON_LEFT_TRIGGER_1, GAMEPAD_BUTTON_LEFT_TRIGGER_2, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, GAMEPAD_BUTTON_RIGHT_TRIGGER_2,   // LB LT RB RT
    GAMEPAD_BUTTON_MIDDLE_LEFT, GAMEPAD_BUTTON_MIDDLE, GAMEPAD_BUTTON_MIDDLE_RIGHT,   // back, guide, start
    GAMEPAD_BUTTON_LEFT_THUMB, GAMEPAD_BUTTON_RIGHT_THUMB,
};
enum GamepadAxis : int {
    GAMEPAD_AXIS_LEFT_X = 0, GAMEPAD_AXIS_LEFT_Y, GAMEPAD_AXIS_RIGHT_X, GAMEPAD_AXIS_RIGHT_Y,
    GAMEPAD_AXIS_LEFT_TRIGGER, GAMEPAD_AXIS_RIGHT_TRIGGER,
};

constexpr int kMaxGamepads = 4;
constexpr int kGamepadButtons = 18;
constexpr int kGamepadAxes = 6;

struct GamepadState {
    bool connected = false;
    bool down[kGamepadButtons]{}, pressed[kGamepadButtons]{}, released[kGamepadButtons]{};
    float axis[kGamepadAxes]{0, 0, 0, 0, -1, -1};   // sticks -1..1 (y down positive, like raylib), triggers -1 (released)..1
};

// Raw XInput report (XINPUT_GAMEPAD fields).
struct XInputReport { uint16_t buttons; uint8_t leftTrigger, rightTrigger; int16_t lx, ly, rx, ry; };

// Next state from the previous one and a report (connected = false: everything released). Pure: unit-tested natively.
inline GamepadState nextGamepadState(const GamepadState& prev, bool connected, const XInputReport& r) {
    GamepadState s;
    s.connected = connected;
    if (connected) {
        static const struct { uint16_t mask; int button; } map[] = {
            {0x0001, GAMEPAD_BUTTON_LEFT_FACE_UP},    {0x0002, GAMEPAD_BUTTON_LEFT_FACE_DOWN},
            {0x0004, GAMEPAD_BUTTON_LEFT_FACE_LEFT},  {0x0008, GAMEPAD_BUTTON_LEFT_FACE_RIGHT},
            {0x0010, GAMEPAD_BUTTON_MIDDLE_RIGHT},    {0x0020, GAMEPAD_BUTTON_MIDDLE_LEFT},
            {0x0040, GAMEPAD_BUTTON_LEFT_THUMB},      {0x0080, GAMEPAD_BUTTON_RIGHT_THUMB},
            {0x0100, GAMEPAD_BUTTON_LEFT_TRIGGER_1},  {0x0200, GAMEPAD_BUTTON_RIGHT_TRIGGER_1},
            {0x0400, GAMEPAD_BUTTON_MIDDLE},
            {0x1000, GAMEPAD_BUTTON_RIGHT_FACE_DOWN}, {0x2000, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT},
            {0x4000, GAMEPAD_BUTTON_RIGHT_FACE_LEFT}, {0x8000, GAMEPAD_BUTTON_RIGHT_FACE_UP},
        };
        for (const auto& m : map) s.down[m.button] = (r.buttons & m.mask) != 0;
        auto stick = [](int16_t v) { return v < 0 ? float(v) / 32768.0f : float(v) / 32767.0f; };
        s.axis[GAMEPAD_AXIS_LEFT_X] = stick(r.lx);
        s.axis[GAMEPAD_AXIS_LEFT_Y] = -stick(r.ly);    // XInput: up is positive; raylib: up is negative
        s.axis[GAMEPAD_AXIS_RIGHT_X] = stick(r.rx);
        s.axis[GAMEPAD_AXIS_RIGHT_Y] = -stick(r.ry);
        s.axis[GAMEPAD_AXIS_LEFT_TRIGGER] = float(r.leftTrigger) / 255.0f * 2.0f - 1.0f;
        s.axis[GAMEPAD_AXIS_RIGHT_TRIGGER] = float(r.rightTrigger) / 255.0f * 2.0f - 1.0f;
        // Like raylib: the analogue triggers also count as buttons once past 10% travel.
        s.down[GAMEPAD_BUTTON_LEFT_TRIGGER_2] = r.leftTrigger > 25;
        s.down[GAMEPAD_BUTTON_RIGHT_TRIGGER_2] = r.rightTrigger > 25;
    }
    for (int b = 0; b < kGamepadButtons; ++b) {
        s.pressed[b] = s.down[b] && !prev.down[b];
        s.released[b] = !s.down[b] && prev.down[b];
    }
    return s;
}

// The current state of every pad, refreshed by Window::pollEvents. Pads that are not plugged in read as disconnected.
const GamepadState& gamepad(int index);
const char* gamepadName(int index);
int lastGamepadButtonPressed();      // raylib's GetGamepadButtonPressed: the last button pressed, 0 if none this frame
void pollGamepads();
// Rumble: left = low-frequency motor, right = high-frequency motor, 0..1, for `seconds`.
void setGamepadVibration(int index, float left, float right, float seconds);

} // namespace foundry::platform
