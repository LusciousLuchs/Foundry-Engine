// 3D voices on the real audio device (Windows build): a synthesized tone played at several positions, voice
// handles, looping, stealing and recycling. Skips (passes) when no audio device can be opened.
#include "compat/raylib.hpp"
#include <cmath>
#include <cstdio>
#include <thread>
#include <chrono>
#include <cstdlib>
using namespace foundry::compat;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static Sound tone(float seconds, float hz) {
    const unsigned rate = 44100, n = unsigned(seconds * rate);
    short* data = static_cast<short*>(std::malloc(n * sizeof(short)));
    for (unsigned i = 0; i < n; ++i) data[i] = short(8000 * std::sin(6.2831853f * hz * float(i) / rate));
    Wave w{n, rate, 16, 1, data};
    Sound s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}
static void pump(float seconds) {
    for (int i = 0; i < int(seconds * 100); ++i) { UpdateAudio3D(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
}

int main() {
    InitAudioDevice();
    if (!IsAudioDeviceReady()) { std::printf("no audio device: skipped\n"); return 0; }
    Sound beep = tone(0.25f, 660), hum = tone(0.3f, 110);
    SetAudioListener3D({0, 0, 0}, {0, 0, -1}, {0, 1, 0}, {0, 0, 0});

    int a = PlaySound3D(beep, {5, 0, 0});
    int b = PlaySound3D(beep, {-5, 0, 0});           // same sound twice at once (aliases)
    CHECK(a > 0 && b > 0 && a != b);
    CHECK(PlaySound3D(beep, {0, 0, -500}) == 0);    // beyond max distance: not played
    CHECK(GetVoice3DCount() == 2 && IsVoice3DPlaying(a) && IsVoice3DPlaying(b));
    Sound3DSettings loop; loop.loop = true; loop.maxDistance = 30;
    int l = PlaySound3DEx(hum, {0, 0, -100}, {0, 0, 0}, loop);   // looping voices start even out of range
    CHECK(l > 0);
    pump(0.6f);                                      // one-shots end; the loop keeps going
    CHECK(!IsVoice3DPlaying(a) && !IsVoice3DPlaying(b) && IsVoice3DPlaying(l));
    CHECK(GetVoice3DCount() == 1);
    SetVoice3DPosition(l, {0, 0, -3}, {0, 0, 20});
    SetVoice3DOcclusion(l, 0.5f);
    pump(0.2f);
    StopVoice3D(l);
    CHECK(!IsVoice3DPlaying(l) && GetVoice3DCount() == 0);
    int c = PlaySound3D(beep, {1, 0, 0});            // reuses an idle alias; the old handle stays dead
    CHECK(c > 0 && c != a && c != b && !IsVoice3DPlaying(a));
    SetMaxVoices3D(4);
    int many = 0;
    for (int i = 0; i < 10; ++i) many += PlaySound3D(beep, {float(i), 0, 0}) > 0;
    CHECK(many == 10 && GetVoice3DCount() == 4);     // the quietest were stolen
    ReleaseSound3D(beep); ReleaseSound3D(hum);
    CHECK(GetVoice3DCount() == 0);
    UnloadSound(beep); UnloadSound(hum);
    CloseAudioDevice();
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("audio3d tests passed\n");
    return 0;
}
