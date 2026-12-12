#pragma once
// Procedural sound, synthesised in C++ into an AudioStreamGenerator: the radial's firing pulses and exhaust
// crackle, the propeller, wind over the airframe, the guns, flak and explosions nearby, tyres and the wire.
#include "Common.hpp"

#include <godot_cpp/classes/audio_stream_generator_playback.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/node.hpp>

namespace fd {

class Audio {
public:
    void init(godot::Node* parent);
    void update(const pac::World& w, const CameraState& cam, float dt, bool paused);
    void reset() { seenEffects_ = 0; lastTime_ = -1; }
private:
    godot::AudioStreamPlayer* player_ = nullptr;
    godot::Ref<godot::AudioStreamGeneratorPlayback> pb_;
    float rate_ = 44100;
    double phase_ = 0, propPhase_ = 0, gunPhase_ = 0;
    float lpWind_ = 0, lpBoom_ = 0, lpCrackle_ = 0;
    float rpm_ = 0, thr_ = 0, wind_ = 0, gunRate_ = 0, inside_ = 0, rumble_ = 0;
    float boom_ = 0, boomTone_ = 0;
    size_t seenEffects_ = 0; float lastTime_ = -1;
    int cylinders_ = 14;
    pac::Rng rng_{4242};
};

}  // namespace fd
