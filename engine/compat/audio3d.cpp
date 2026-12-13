#include "compat/raylib.hpp"
#include "compat/audio3d.hpp"
#include "audio/Spatial.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace foundry::compat {
namespace {

struct Voice {
    Sound alias{};             // raylib alias of the source sound (shares its samples)
    const void* source = nullptr;
    Sound3DSettings s;
    Vector3 pos{0, 0, 0}, vel{0, 0, 0};
    float occlusion = 0;
    float gain = 0;            // last computed (for voice stealing)
    unsigned gen = 0;
    bool active = false;
};

struct State3D {
    audio::Listener listener;
    std::vector<Voice> voices;
    int maxVoices = 48;
} g;

int handleOf(size_t slot) { return int((slot + 1) | (size_t(g.voices[slot].gen & 0x7fff) << 16)); }
Voice* voiceOf(int h) {
    if (h <= 0) return nullptr;
    const size_t slot = size_t(h & 0xffff) - 1;
    if (slot >= g.voices.size()) return nullptr;
    Voice& v = g.voices[slot];
    return v.active && (v.gen & 0x7fff) == unsigned(h >> 16) ? &v : nullptr;
}

audio::SpatialResult compute(const Voice& v) {
    audio::EmitterParams p;
    p.minDistance = v.s.minDistance; p.maxDistance = v.s.maxDistance; p.rolloff = v.s.rolloff;
    p.model = v.s.linearRolloff ? audio::Rolloff::Linear : audio::Rolloff::Inverse;
    p.doppler = v.s.doppler; p.spread = v.s.spread; p.occlusion = v.occlusion;
    return audio::spatialize(g.listener, {v.pos.x, v.pos.y, v.pos.z}, {v.vel.x, v.vel.y, v.vel.z}, p);
}

void apply(Voice& v) {
    const audio::SpatialResult r = compute(v);
    v.gain = r.gain * v.s.volume;
    SetSoundVolume(v.alias, v.gain);
    SetSoundPan(v.alias, 0.5f - 0.5f * r.pan);   // raylib: pan = left level, 0.5 = centre
    SetSoundPitch(v.alias, std::max(0.05f, v.s.pitch * r.pitch));
}

void release(Voice& v) {
    if (v.alias.stream.buffer) { StopSound(v.alias); UnloadSoundAlias(v.alias); }
    v.alias = Sound{};
    v.source = nullptr;
    v.active = false;
    ++v.gen;
}

// An idle alias of `source` (kept from an earlier voice) or a new one.
size_t claimSlot(const Sound& source) {
    for (size_t i = 0; i < g.voices.size(); ++i)
        if (!g.voices[i].active && g.voices[i].source == source.stream.buffer) return i;
    int playing = 0;
    for (const Voice& v : g.voices) playing += v.active;
    if (playing >= g.maxVoices) {   // steal the quietest
        size_t q = 0; float best = 1e30f;
        for (size_t i = 0; i < g.voices.size(); ++i) if (g.voices[i].active && g.voices[i].gain < best) { best = g.voices[i].gain; q = i; }
        release(g.voices[q]);
    }
    size_t slot = g.voices.size();
    for (size_t i = 0; i < g.voices.size(); ++i) if (!g.voices[i].active && !g.voices[i].alias.stream.buffer) { slot = i; break; }
    if (slot == g.voices.size()) {
        // reuse an idle alias of another sound before growing
        for (size_t i = 0; i < g.voices.size(); ++i) if (!g.voices[i].active) { release(g.voices[i]); slot = i; break; }
        if (slot == g.voices.size()) g.voices.push_back({});
    }
    Voice& v = g.voices[slot];
    v.alias = LoadSoundAlias(source);
    v.source = source.stream.buffer;
    return slot;
}

} // namespace

void SetAudioListener3D(Vector3 p, Vector3 f, Vector3 u, Vector3 vel) {
    g.listener.position = {p.x, p.y, p.z};
    g.listener.forward = {f.x, f.y, f.z};
    g.listener.up = {u.x, u.y, u.z};
    g.listener.velocity = {vel.x, vel.y, vel.z};
}
void SetAudioListenerCamera(Camera3D c, Vector3 vel) {
    SetAudioListener3D(c.position, Vector3Subtract(c.target, c.position), c.up, vel);
}

int PlaySound3DEx(Sound sound, Vector3 position, Vector3 velocity, Sound3DSettings s) {
    if (!IsAudioDeviceReady() || !sound.stream.buffer || sound.frameCount == 0) return 0;
    Voice probe; probe.s = s; probe.pos = position; probe.vel = velocity;
    if (!s.loop && !compute(probe).audible) return 0;
    const size_t slot = claimSlot(sound);
    Voice& v = g.voices[slot];
    if (!v.alias.stream.buffer) { v.source = nullptr; return 0; }
    v.s = s; v.pos = position; v.vel = velocity; v.occlusion = 0; v.active = true;
    apply(v);
    PlaySound(v.alias);
    return handleOf(slot);
}
int PlaySound3D(Sound sound, Vector3 position, float volume) {
    Sound3DSettings s; s.volume = volume;
    return PlaySound3DEx(sound, position, {0, 0, 0}, s);
}
void SetVoice3DPosition(int h, Vector3 p, Vector3 vel) { if (Voice* v = voiceOf(h)) { v->pos = p; v->vel = vel; } }
void SetVoice3DVolume(int h, float vol) { if (Voice* v = voiceOf(h)) v->s.volume = vol; }
void SetVoice3DPitch(int h, float pitch) { if (Voice* v = voiceOf(h)) v->s.pitch = pitch; }
void SetVoice3DOcclusion(int h, float o) { if (Voice* v = voiceOf(h)) v->occlusion = o; }
void StopVoice3D(int h) { if (Voice* v = voiceOf(h)) { StopSound(v->alias); v->active = false; ++v->gen; } }
bool IsVoice3DPlaying(int h) { return voiceOf(h) != nullptr; }

void UpdateAudio3D() {
    for (Voice& v : g.voices) {
        if (!v.active) continue;
        if (!IsSoundPlaying(v.alias)) {
            if (!v.s.loop) { v.active = false; ++v.gen; continue; }
            apply(v);
            PlaySound(v.alias);
            continue;
        }
        apply(v);
    }
}
int GetVoice3DCount() { int n = 0; for (const Voice& v : g.voices) n += v.active; return n; }
void SetMaxVoices3D(int count) { g.maxVoices = std::max(1, count); }
void ReleaseSound3D(Sound sound) {
    for (Voice& v : g.voices) if (v.source == sound.stream.buffer && v.alias.stream.buffer) release(v);
}

} // namespace foundry::compat
