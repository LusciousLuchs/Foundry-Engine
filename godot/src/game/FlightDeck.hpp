#pragma once
// FlightDeck: the game's root node (main.tscn holds just this node). Everything is C++: it owns the simulation,
// reads the keyboard, mouse and gamepad, runs the menu, missions and debrief, and drives the scene, HUD and sound.
//
// Command line (after "--", e.g. godot --path project -- --mission launch --aircraft f4u):
//   --mission launch|qual|recovery|damaged|sortie|free   --aircraft f4u|sbd|a6m|b5n   --autopilot
//   --view cockpit|chase|orbit|padlock|tower|flyby|other  --other N  --warp SECONDS  --seed N  --damage
//   --timescale N  --help-overlay  --shot PATH --shot-frame N (save a PNG of frame N)
#include "Audio.hpp"
#include "Game.hpp"
#include "Hud.hpp"
#include "Scene.hpp"

#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/node3d.hpp>

#include <memory>
#include <set>

namespace fd {

class FlightDeck : public godot::Node3D {
    GDCLASS(FlightDeck, godot::Node3D)
protected:
    static void _bind_methods() {}
public:
    FlightDeck();
    ~FlightDeck() override;
    void _ready() override;
    void _process(double delta) override;
    void _input(const godot::Ref<godot::InputEvent>& event) override;

private:
    void start(pac::MissionType t, pac::Type ac, bool autopilot);
    void attract();
    void flash(const char* t) { g_->hs.flash = t; g_->hs.flashTime = 2.5f; }
    void playerInput(float dt);
    void commonKeys();
    bool pressed(int key) const { return pressed_.count(key) > 0; }   // went down this frame (physical keycode)
    bool held(int key) const;
    bool joyPressed(int button) const { return joyPressed_.count(button) > 0; }
    void setMouseStick(bool on);
    void saveShot(const godot::String& path);

    std::unique_ptr<Game> g_;
    Scene scene_;
    Audio audio_;
    FdHud* hud_ = nullptr;
    PointerState ptr_;
    std::set<int> pressed_, joyPressed_;
    int frame_ = 0, shotFrame_ = -1;
    godot::String shotPath_;
    bool quitAfterShot_ = false;
    bool fixedCam_ = false; pac::V3 fixedEye_{}, fixedAt_{};   // --camera x,y,z,tx,ty,tz (sim metres): a still view for checks
};

}  // namespace fd
