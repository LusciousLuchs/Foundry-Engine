#include "FlightDeck.hpp"
#include "Camera.hpp"

#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_joypad_button.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstring>

namespace fd {
using namespace godot;
using namespace pac;

namespace {
float stickAxis(float cur, float target, float dt) {
    const float rate = target != 0 ? (std::fabs(target - cur) > 1 ? 5.0f : 2.4f) : 3.5f;
    return approach(cur, target, rate * dt);
}
View viewFromName(const String& s) {
    const char* names[] = {"cockpit", "chase", "orbit", "padlock", "tower", "flyby", "other"};
    for (int i = 0; i < 7; ++i) if (s == names[i]) return View(i);
    return View::Chase;
}
float deadzone(float v) { return std::fabs(v) < 0.12f ? 0.0f : (v - std::copysign(0.12f, v)) / 0.88f; }
}  // namespace

FlightDeck::FlightDeck() : g_(std::make_unique<Game>()) {}
FlightDeck::~FlightDeck() = default;

bool FlightDeck::held(int key) const { return Input::get_singleton()->is_physical_key_pressed(Key(key)); }

void FlightDeck::setMouseStick(bool on) {
    g_->hs.mouseStick = on; g_->hs.stickX = g_->hs.stickY = 0;
    Input::get_singleton()->set_mouse_mode(on ? Input::MOUSE_MODE_CAPTURED : Input::MOUSE_MODE_VISIBLE);
}

void FlightDeck::start(MissionType t, Type ac, bool autopilot) {
    Game& g = *g_;
    scene_.clear();
    audio_.reset();
    g.w = World();
    g.m = Mission();
    setupMission(g.w, g.m, t, ac, g.seed++);
    g.w.playerAutopilot = autopilot;
    g.current = t; g.currentAc = ac;
    const View keep = g.mode == Mode::Menu ? View::Chase : g.cam.view;
    g.cam = CameraState();
    g.cam.view = keep;
    g.hs.paused = false; g.hs.damagePanel = false; g.hs.flashTime = 0; g.hs.timeScale = 1; g.hs.bailConfirm = 0;
    g.sp = g.sr = g.sy = 0; g.lastMarks = 0;
    g.mode = Mode::Flying;
}

void FlightDeck::attract() {
    Game& g = *g_;
    scene_.clear();
    audio_.reset();
    static const MissionType kinds[] = {MissionType::DeckLaunch, MissionType::Recovery, MissionType::Sortie};
    const MissionType t = kinds[g.attractCount % 3];
    const Type ac = Type((g.attractCount * 3 + 1) % int(Type::COUNT));
    ++g.attractCount;
    g.w = World(); g.m = Mission();
    setupMission(g.w, g.m, t, ac, 77 + uint64_t(g.attractCount));
    g.w.playerAutopilot = true;
    g.cam = CameraState(); g.cam.view = View::Chase; g.cam.dist = 26;
    g.mode = Mode::Menu;
    setMouseStick(false);
}

void FlightDeck::_ready() {
    if (godot::Engine::get_singleton()->is_editor_hint()) return;
    set_process(true);
    set_process_input(true);
    scene_.init(this);
    audio_.init(this);
    auto* layer = memnew(CanvasLayer);
    add_child(layer);
    hud_ = memnew(FdHud);
    hud_->set_anchors_preset(Control::PRESET_FULL_RECT);
    hud_->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    hud_->setGame(g_.get());
    layer->add_child(hud_);

    // command line
    Game& g = *g_;
    const PackedStringArray args = OS::get_singleton()->get_cmdline_user_args();
    String missionKey, acKey = "f4u", viewArg;
    bool autopilot = false, damage = false, help = false;
    float warp = 0; int otherIdx = -1, timeScale = 1;
    for (int i = 0; i < args.size(); ++i) {
        const String a = args[i];
        const bool hasNext = i + 1 < args.size();
        if (a == "--mission" && hasNext) missionKey = args[++i];
        else if (a == "--aircraft" && hasNext) acKey = args[++i];
        else if (a == "--view" && hasNext) viewArg = args[++i];
        else if (a == "--other" && hasNext) otherIdx = int(args[++i].to_int());
        else if (a == "--warp" && hasNext) warp = float(args[++i].to_float());
        else if (a == "--seed" && hasNext) g.seed = uint64_t(args[++i].to_int());
        else if (a == "--timescale" && hasNext) timeScale = int(args[++i].to_int());
        else if (a == "--shot" && hasNext) shotPath_ = args[++i];
        else if (a == "--shot-frame" && hasNext) shotFrame_ = int(args[++i].to_int());
        else if (a == "--quit-after-shot") quitAfterShot_ = true;
        else if (a == "--camera" && hasNext) {
            const PackedFloat64Array f = args[++i].split_floats(",");
            if (f.size() == 6) { fixedCam_ = true; fixedEye_ = {float(f[0]), float(f[1]), float(f[2])}; fixedAt_ = {float(f[3]), float(f[4]), float(f[5])}; }
        }
        else if (a == "--autopilot") autopilot = true;
        else if (a == "--damage") damage = true;
        else if (a == "--help-overlay") help = true;
    }
    bool okAc = true;
    const Type ac = typeFromKey(acKey.utf8().get_data(), &okAc);
    g.acSel = okAc ? int(ac) : 0;
    attract();
    if (!missionKey.is_empty()) {
        for (int t = 0; t < int(MissionType::COUNT); ++t)
            if (missionKey == missionInfo(MissionType(t)).key) { g.sel = t; start(MissionType(t), Type(g.acSel), autopilot); }
        if (g.mode != Mode::Flying) UtilityFunctions::push_warning("Flight Deck: unknown mission ", missionKey);
        if (!viewArg.is_empty()) g.cam.view = viewFromName(viewArg);
        if (otherIdx >= 0) g.cam.otherIdx = otherIdx;
        if (g.cam.view == View::Cockpit) g.cam.fovy = 68;
        g.hs.damagePanel = damage;
        g.hs.timeScale = std::max(1, timeScale);
        // fast-forward (checks of later moments of a mission)
        const float step = 1.0f / 60.0f;
        for (float t = 0; t < warp; t += step) {
            g.w.update(step); updateMission(g.w, g.m, step);
            if (warp - t < 30) scene_.updateParticles(g.w, step);
        }
    }
    g.hs.help = help;
}

void FlightDeck::_input(const Ref<InputEvent>& ev) {
    if (auto* k = Object::cast_to<InputEventKey>(ev.ptr())) {
        if (k->is_pressed() && !k->is_echo()) {
            int code = int(k->get_physical_keycode());
            if (code == 0) code = int(k->get_keycode());
            pressed_.insert(code);
        }
    } else if (auto* mm = Object::cast_to<InputEventMouseMotion>(ev.ptr())) {
        ptr_.delta += mm->get_relative();
    } else if (auto* mb = Object::cast_to<InputEventMouseButton>(ev.ptr())) {
        if (mb->is_pressed()) {
            if (mb->get_button_index() == MOUSE_BUTTON_WHEEL_UP) ptr_.wheel += 1;
            if (mb->get_button_index() == MOUSE_BUTTON_WHEEL_DOWN) ptr_.wheel -= 1;
            if (mb->get_button_index() == MOUSE_BUTTON_MIDDLE) joyPressed_.insert(-100);   // recentre the mouse stick
        }
    } else if (auto* jb = Object::cast_to<InputEventJoypadButton>(ev.ptr())) {
        if (jb->is_pressed()) joyPressed_.insert(int(jb->get_button_index()));
    }
}

void FlightDeck::commonKeys() {
    Game& g = *g_;
    HudState& hs = g.hs;
    if (pressed(KEY_P) || joyPressed(JOY_BUTTON_START)) hs.paused = !hs.paused;
    if (pressed(KEY_F9)) hs.help = !hs.help;
    if (pressed(KEY_F10)) hs.hidden = !hs.hidden;
    if (pressed(KEY_TAB)) hs.damagePanel = !hs.damagePanel;
    if (pressed(KEY_L)) hs.labels = !hs.labels;
    if (pressed(KEY_PAGEUP)) hs.timeScale = std::min(8, hs.timeScale * 2);
    if (pressed(KEY_PAGEDOWN)) hs.timeScale = std::max(1, hs.timeScale / 2);
    const View views[] = {View::Cockpit, View::Chase, View::Orbit, View::Padlock, View::Tower, View::FlyBy, View::Other};
    const int fkeys[] = {KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7};
    int chosen = -1;
    for (int k = 0; k < 7; ++k) if (pressed(fkeys[k])) chosen = k;
    if (joyPressed(JOY_BUTTON_BACK)) chosen = (int(g.cam.view) + 1) % 6;
    if (chosen >= 0) {
        g.cam.view = views[chosen]; g.cam.smoothInit = false; g.cam.flyByValid = false;
        if (views[chosen] == View::Cockpit) { g.cam.headYaw = g.cam.headPitch = 0; g.cam.fovy = 68; }
        if (views[chosen] == View::Chase || views[chosen] == View::Other) g.cam.dist = 22;
    }
    if (pressed(KEY_N)) {
        const int n = int(g.w.aircraft.size());
        for (int k = 1; k <= n; ++k) {
            const int i = (std::max(g.cam.otherIdx, 0) + k) % n;
            if (i != g.w.player && g.w.ac(i).status != Status::Sunk) { g.cam.otherIdx = i; break; }
        }
        g.cam.view = View::Other; g.cam.smoothInit = false;
    }
    if (pressed(KEY_F12)) saveShot(String("user://flight_deck_") + String::num_int64(int64_t(Time::get_singleton()->get_ticks_msec())) + ".png");
}

void FlightDeck::playerInput(float dt) {
    Game& g = *g_;
    Aircraft* a = g.w.playerAc();
    if (!a) return;
    HudState& hs = g.hs;
    Controls& c = a->ctl;
    if (pressed(KEY_T)) {
        g.w.playerAutopilot = !g.w.playerAutopilot;
        if (!g.w.playerAutopilot) { g.sp = c.pitch; g.sr = c.roll; g.sy = c.yaw; c.fire = false; }
        flash(g.w.playerAutopilot ? "Autopilot ON" : "Autopilot OFF: you have the aircraft");
    }
    if (!a->controllable()) return;
    if (pressed(KEY_K)) { a->chargeGuns(); flash("Charging guns"); }
    if (pressed(KEY_O)) {
        if (a->eng.extinguishers <= 0) flash("No extinguisher left");
        else flash(a->useExtinguisher() ? "Engine fire out" : "Extinguisher fired");
    }
    if (pressed(KEY_J)) {
        if (hs.bailConfirm > 0) { a->bailOut(); hs.bailConfirm = 0; g.cam.view = View::Chase; }
        else { hs.bailConfirm = 2.0f; flash("Press J again to bail out"); }
    }
    if (g.w.playerAutopilot) return;

    // stick: keyboard (rate-limited so taps give small inputs), mouse stick, gamepad
    float tp = 0, tr = 0, ty = 0;
    if (held(KEY_S) || held(KEY_DOWN)) tp += 1;
    if (held(KEY_W) || held(KEY_UP)) tp -= 1;
    if (held(KEY_A) || held(KEY_LEFT)) tr -= 1;
    if (held(KEY_D) || held(KEY_RIGHT)) tr += 1;
    if (held(KEY_Q)) ty -= 1;
    if (held(KEY_E)) ty += 1;
    g.sp = stickAxis(g.sp, tp, dt); g.sr = stickAxis(g.sr, tr, dt); g.sy = stickAxis(g.sy, ty, dt);
    if (pressed(KEY_M)) setMouseStick(!hs.mouseStick);
    if (hs.mouseStick) {
        if (!Input::get_singleton()->is_mouse_button_pressed(MOUSE_BUTTON_RIGHT)) {
            hs.stickX = clampf(hs.stickX + ptr_.delta.x * 0.004f, -1, 1);
            hs.stickY = clampf(hs.stickY + ptr_.delta.y * 0.004f, -1, 1);
        }
        if (joyPressed(-100)) hs.stickX = hs.stickY = 0;
    }
    float jx = 0, jy = 0, jr = 0, jt = 0;
    Input* in = Input::get_singleton();
    const bool pad = in->get_connected_joypads().size() > 0;
    if (pad) {
        jx = deadzone(in->get_joy_axis(0, JOY_AXIS_LEFT_X));
        jy = deadzone(in->get_joy_axis(0, JOY_AXIS_LEFT_Y));
        jr = deadzone(in->get_joy_axis(0, JOY_AXIS_RIGHT_X));
        jt = deadzone(in->get_joy_axis(0, JOY_AXIS_RIGHT_Y));
    }
    c.pitch = clampf(g.sp + (hs.mouseStick ? hs.stickY : 0) + jy, -1, 1);
    c.roll = clampf(g.sr + (hs.mouseStick ? hs.stickX : 0) + jx, -1, 1);
    c.yaw = clampf(g.sy + jr, -1, 1);
    // engine
    if (held(KEY_SHIFT)) c.throttle = clampf(c.throttle + 0.5f * dt, 0, 1);
    if (held(KEY_CTRL)) c.throttle = clampf(c.throttle - 0.5f * dt, 0, 1);
    if (jt != 0) c.throttle = clampf(c.throttle - jt * 0.6f * dt, 0, 1);
    const int digits[] = {KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    for (int k = 0; k <= 9; ++k) if (pressed(digits[k])) c.throttle = k == 0 ? 1.0f : float(k) * 0.1f;
    if (pressed(KEY_X)) {
        if (a->def->engine.wepW <= 0) flash("No water injection on this engine");
        else { c.wep = !c.wep; flash(c.wep ? "War emergency power (water injection)" : "Military power"); }
    }
    if (pressed(KEY_C)) { c.cowlOpen = !c.cowlOpen; flash(c.cowlOpen ? "Cowl flaps open" : "Cowl flaps closed"); }
    // systems
    if (pressed(KEY_G) || joyPressed(JOY_BUTTON_X)) {
        if (a->def->fixedGear) flash("Fixed undercarriage");
        else { c.gearDown = !c.gearDown; flash(c.gearDown ? "Gear down" : "Gear up"); }
    }
    if (pressed(KEY_F) || joyPressed(JOY_BUTTON_RIGHT_SHOULDER)) c.flaps = std::min(1.0f, c.flaps + 0.25f);
    if (pressed(KEY_V) || joyPressed(JOY_BUTTON_LEFT_SHOULDER)) c.flaps = std::max(0.0f, c.flaps - 0.25f);
    if (pressed(KEY_H) || joyPressed(JOY_BUTTON_B)) { c.hookDown = !c.hookDown; flash(c.hookDown ? "Hook down" : "Hook up"); }
    if (pressed(KEY_Z)) {
        if (a->def->diveBrakeCdA <= 0) flash("No dive brakes on this aircraft");
        else { c.diveBrakes = !c.diveBrakes; flash(c.diveBrakes ? "Dive brakes open" : "Dive brakes closed"); }
    }
    if (pressed(KEY_ENTER) || pressed(KEY_KP_ENTER) || joyPressed(JOY_BUTTON_A)) {
        if (a->bombAboard && a->status == Status::Flying) { c.release = true; flash(a->torpedoLoad ? "Torpedo away" : "Bomb away"); }
        else if (a->def->bombKg > 0 && !a->bombAboard) flash("Nothing left to drop");
    }
    c.brakes = held(KEY_B) || (pad && in->get_joy_axis(0, JOY_AXIS_TRIGGER_LEFT) > 0.5f);
    if (held(KEY_BRACKETLEFT)) c.trimPitch = clampf(c.trimPitch - 0.25f * dt, -1, 1);
    if (held(KEY_BRACKETRIGHT)) c.trimPitch = clampf(c.trimPitch + 0.25f * dt, -1, 1);
    if (held(KEY_SEMICOLON)) c.trimYaw = clampf(c.trimYaw - 0.25f * dt, -1, 1);
    if (held(KEY_APOSTROPHE)) c.trimYaw = clampf(c.trimYaw + 0.25f * dt, -1, 1);
    // guns
    const bool lmb = in->is_mouse_button_pressed(MOUSE_BUTTON_LEFT) && g.cam.view != View::Orbit;
    c.fire = held(KEY_SPACE) || lmb || (pad && in->get_joy_axis(0, JOY_AXIS_TRIGGER_RIGHT) > 0.5f);
}

void FlightDeck::saveShot(const String& path) {
    Ref<Image> img = get_viewport()->get_texture()->get_image();
    if (img.is_valid()) { img->save_png(path); UtilityFunctions::print("Flight Deck: saved ", path); }
}

void FlightDeck::_process(double delta) {
    if (godot::Engine::get_singleton()->is_editor_hint()) return;
    Game& g = *g_;
    HudState& hs = g.hs;
    const float frameDt = std::min(float(delta), 0.1f);
    g.time += frameDt;
    if (hs.flashTime > 0) hs.flashTime -= frameDt;
    if (hs.bailConfirm > 0) hs.bailConfirm -= frameDt;

    if (g.mode == Mode::Menu) {
        g.menuTime += frameDt;
        const int n = int(MissionType::COUNT), na = int(Type::COUNT);
        if (pressed(KEY_DOWN) || pressed(KEY_S)) g.sel = (g.sel + 1) % n;
        if (pressed(KEY_UP) || pressed(KEY_W)) g.sel = (g.sel + n - 1) % n;
        if (pressed(KEY_RIGHT) || pressed(KEY_D)) g.acSel = (g.acSel + 1) % na;
        if (pressed(KEY_LEFT)) g.acSel = (g.acSel + na - 1) % na;
        if (pressed(KEY_F9)) hs.help = !hs.help;
        if (pressed(KEY_ENTER) || pressed(KEY_KP_ENTER) || joyPressed(JOY_BUTTON_A)) start(MissionType(g.sel), Type(g.acSel), false);
        else if (pressed(KEY_A)) start(MissionType(g.sel), Type(g.acSel), true);
        else if (pressed(KEY_ESCAPE)) { get_tree()->quit(); return; }
        if (g.mode == Mode::Menu) {
            g.w.update(frameDt); updateMission(g.w, g.m, frameDt);
            if (g.m.over || g.m.time > 200) attract();
        }
    } else {
        if (pressed(KEY_ESCAPE)) attract();
        else {
            commonKeys();
            if (g.mode == Mode::Flying) playerInput(frameDt);
            if (g.mode == Mode::Debrief) {
                if (pressed(KEY_ENTER) || pressed(KEY_KP_ENTER)) attract();
                else if (pressed(KEY_R)) start(g.current, g.currentAc, g.w.playerAutopilot);
            }
            if (!hs.paused && g.mode != Mode::Menu) {
                const float simDt = frameDt * float(hs.timeScale);
                g.w.update(simDt);
                updateMission(g.w, g.m, simDt);
                if (g.m.over && g.mode == Mode::Flying && shotFrame_ < 0) { g.mode = Mode::Debrief; setMouseStick(false); }
            }
        }
    }
    const float pdt = hs.paused ? 0.0f : frameDt * float(hs.timeScale);
    scene_.updateParticles(g.w, pdt);
    if (g.w.player >= 0) {
        const Aircraft& pl = g.w.ac(g.w.player);
        if (pl.marks.size() > g.lastMarks) { g.cam.shake = std::min(0.05f, g.cam.shake + 0.012f * float(pl.marks.size() - g.lastMarks)); g.lastMarks = pl.marks.size(); }
    }
    PointerState p = ptr_;
    if (hs.mouseStick && g.mode == Mode::Flying && !Input::get_singleton()->is_mouse_button_pressed(MOUSE_BUTTON_RIGHT)) p.delta = Vector2();
    p.right = Input::get_singleton()->is_mouse_button_pressed(MOUSE_BUTTON_RIGHT);
    p.left = Input::get_singleton()->is_mouse_button_pressed(MOUSE_BUTTON_LEFT) && g.mode != Mode::Menu;
    updateCamera(g.cam, g.w, hs.paused ? 0.0f : frameDt, p);
    if (fixedCam_) {
        g.cam.eye = fixedEye_; g.cam.fwd = norm(fixedAt_ - fixedEye_);
        g.cam.up = norm(cross(cross(g.cam.fwd, V3{0, 1, 0}), g.cam.fwd)); g.cam.fovy = 50;
    }
    scene_.sync(g.w, g.cam, g.w.time);
    hs.inCloud = scene_.inCloud();
    audio_.update(g.w, g.cam, frameDt, hs.paused || g.mode == Mode::Menu);
    hud_->queue_redraw();

    pressed_.clear(); joyPressed_.clear();
    ptr_ = PointerState();
    if (shotFrame_ >= 0 && frame_ == shotFrame_ && !shotPath_.is_empty()) {
        // the viewport texture still holds the previous frame here; good enough for a headless check
        saveShot(shotPath_);
        if (quitAfterShot_) get_tree()->quit();
    }
    ++frame_;
}

}  // namespace fd
