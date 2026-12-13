// XInput, loaded at run time (xinput1_4, else 1_3, else 9_1_0) so a missing DLL just means no pads.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "platform/Gamepad.hpp"

#include <algorithm>

namespace foundry::platform {

namespace {

struct XGamepad { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; };
struct XState { DWORD dwPacketNumber; XGamepad Gamepad; };
struct XVibration { WORD wLeftMotorSpeed, wRightMotorSpeed; };
using GetStateFn = DWORD(WINAPI*)(DWORD, XState*);
using SetStateFn = DWORD(WINAPI*)(DWORD, XVibration*);

struct Pads {
    bool tried = false;
    GetStateFn getState = nullptr;
    SetStateFn setState = nullptr;
    GamepadState state[kMaxGamepads];
    int lastPressed = 0;
    ULONGLONG rumbleUntil[kMaxGamepads]{};
    ULONGLONG nextProbe[kMaxGamepads]{};   // XInputGetState on an empty slot is slow: probe those twice a second
    void load() {
        if (tried) return;
        tried = true;
        for (const char* dll : {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"})
            if (HMODULE h = LoadLibraryA(dll)) {
                getState = reinterpret_cast<GetStateFn>(reinterpret_cast<void*>(GetProcAddress(h, "XInputGetState")));
                setState = reinterpret_cast<SetStateFn>(reinterpret_cast<void*>(GetProcAddress(h, "XInputSetState")));
                if (getState) return;
                FreeLibrary(h);
            }
    }
};
Pads& P() { static Pads p; return p; }

} // namespace

void pollGamepads() {
    Pads& p = P();
    p.load();
    p.lastPressed = 0;
    const ULONGLONG now = GetTickCount64();
    for (int i = 0; i < kMaxGamepads; ++i) {
        bool connected = false;
        XInputReport r{};
        if (p.getState && (p.state[i].connected || now >= p.nextProbe[i])) {
            XState xs{};
            connected = p.getState(DWORD(i), &xs) == ERROR_SUCCESS;
            if (connected)
                r = {xs.Gamepad.wButtons, xs.Gamepad.bLeftTrigger, xs.Gamepad.bRightTrigger,
                     xs.Gamepad.sThumbLX, xs.Gamepad.sThumbLY, xs.Gamepad.sThumbRX, xs.Gamepad.sThumbRY};
            else
                p.nextProbe[i] = now + 500;
        }
        p.state[i] = nextGamepadState(p.state[i], connected, r);
        for (int b = 1; b < kGamepadButtons; ++b)
            if (p.state[i].pressed[b]) p.lastPressed = b;
        if (p.rumbleUntil[i] && now >= p.rumbleUntil[i]) {
            p.rumbleUntil[i] = 0;
            if (p.setState) { XVibration v{0, 0}; p.setState(DWORD(i), &v); }
        }
    }
}

const GamepadState& gamepad(int i) {
    static const GamepadState none{};
    return i >= 0 && i < kMaxGamepads ? P().state[i] : none;
}
const char* gamepadName(int i) { return gamepad(i).connected ? "Xbox Controller" : ""; }
int lastGamepadButtonPressed() { return P().lastPressed; }

void setGamepadVibration(int i, float left, float right, float seconds) {
    Pads& p = P();
    p.load();
    if (i < 0 || i >= kMaxGamepads || !p.setState || !p.state[i].connected) return;
    XVibration v{WORD(std::clamp(left, 0.0f, 1.0f) * 65535.0f), WORD(std::clamp(right, 0.0f, 1.0f) * 65535.0f)};
    p.setState(DWORD(i), &v);
    p.rumbleUntil[i] = seconds > 0 ? GetTickCount64() + ULONGLONG(seconds * 1000.0f) : 0;
}

} // namespace foundry::platform
