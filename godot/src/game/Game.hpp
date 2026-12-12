#pragma once
// Game state shared by the main node, the HUD and the scene.
#include "Common.hpp"
#include <string>

namespace fd {

enum class Mode : uint8_t { Menu, Flying, Debrief };

struct HudState {
    bool damagePanel = false, help = false, paused = false, labels = true, hidden = false;
    float inCloud = 0;
    bool mouseStick = false; float stickX = 0, stickY = 0;
    int timeScale = 1;
    float bailConfirm = 0;
    std::string flash; float flashTime = 0;
    float gMax = 1, gMin = 1;
};

struct Game {
    pac::World w;
    pac::Mission m;
    CameraState cam;
    HudState hs;
    Mode mode = Mode::Menu;
    int sel = 0;                       // mission on the menu
    int acSel = 0;                     // aircraft on the menu
    pac::MissionType current = pac::MissionType::DeckLaunch;
    pac::Type currentAc = pac::Type::F4U;
    uint64_t seed = 1;
    float sp = 0, sr = 0, sy = 0;      // keyboard stick
    size_t lastMarks = 0;
    float menuTime = 0, time = 0;
    int attractCount = 0;
    bool joystick = false;
};

}  // namespace fd
