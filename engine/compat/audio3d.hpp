// 3D positional sound on raylib's audio API (Foundry extension). A voice is one playing copy of a Sound (sounds are
// shared through raylib sound aliases, so the same Sound can play many times at once). Call UpdateAudio3D() once a
// frame: it applies distance attenuation, stereo pan, Doppler pitch and occlusion from engine/audio/Spatial.hpp and
// recycles finished voices. Positions are in the same space as the listener (e.g. camera-relative world space).
#pragma once
#include "compat/raylib.hpp"

namespace foundry::compat {
struct Sound3DSettings {
    float volume = 1, pitch = 1;
    float minDistance = 1, maxDistance = 60, rolloff = 1;
    float doppler = 1;            // 0 = off
    float spread = 0;             // 0 = point source, 1 = no panning (big or enveloping sources)
    bool loop = false;            // restarts when it ends until StopVoice3D
    bool linearRolloff = false;   // linear fade from min to max distance instead of inverse-distance
};
void SetAudioListener3D(Vector3 position, Vector3 forward, Vector3 up, Vector3 velocity);
void SetAudioListenerCamera(Camera3D camera, Vector3 velocity);
// Returns a voice handle (> 0), or 0 when the sound is out of range (one-shots only) or invalid.
int PlaySound3D(Sound sound, Vector3 position, float volume = 1.0f);
int PlaySound3DEx(Sound sound, Vector3 position, Vector3 velocity, Sound3DSettings settings);
void SetVoice3DPosition(int voice, Vector3 position, Vector3 velocity);
void SetVoice3DVolume(int voice, float volume);
void SetVoice3DPitch(int voice, float pitch);
void SetVoice3DOcclusion(int voice, float occlusion);   // 0 clear .. 1 blocked (e.g. from a raycast)
void StopVoice3D(int voice);
bool IsVoice3DPlaying(int voice);
void UpdateAudio3D();
int GetVoice3DCount();                                  // voices playing now
void SetMaxVoices3D(int count);                         // default 48; the quietest voice is stolen beyond it
void ReleaseSound3D(Sound sound);                       // stop and free its voices: call before UnloadSound(sound)
} // namespace foundry::compat
