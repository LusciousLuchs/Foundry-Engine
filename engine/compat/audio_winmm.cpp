// Native audio for builds without raylib's raudio.c: the device calls and raylib's AudioStream API over WinMM's
// waveOut. A feeder thread mixes every playing stream (resampled, with volume, pitch and pan) into 16-bit stereo at
// 44.1 kHz. Sound, Wave and Music still need raudio.c (configure with FOUNDRY_RAYLIB_DIR).
//
// Set FOUNDRY_AUDIO_CAPTURE to a .wav path to mix into that file in real time instead of a sound card: for tests on
// machines with no sound device, and to hear exactly what the mixer produced.
#include "compat/audio.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace foundry::compat {

struct rAudioBuffer {
    unsigned rate = 44100, sampleSize = 16, channels = 2;
    std::vector<float> ring;            // interleaved, `channels` floats a frame
    size_t capFrames = 0, head = 0, count = 0;
    bool playing = false, paused = false;
    float volume = 1, pitch = 1, pan = 0.5f;
    AudioCallback callback = nullptr;
    std::vector<AudioCallback> processors;
    double frac = 0;                    // resampler: position between frames a and b
    float a[2] = {0, 0}, b[2] = {0, 0};
};

namespace {

constexpr unsigned kRate = 44100;
constexpr int kBlockFrames = 1024;      // ~23 ms a block
constexpr int kBlocks = 4;              // ~93 ms queued at the device

struct Device {
    CRITICAL_SECTION cs;
    bool csInit = false;
    std::vector<rAudioBuffer*> streams;
    std::vector<AudioCallback> mixedProcessors;
    int defaultBufferFrames = 4096;
    float master = 1;
    // output
    bool ready = false;
    volatile LONG quit = 0;
    HANDLE thread = nullptr, event = nullptr;
    HWAVEOUT wo = nullptr;
    WAVEHDR hdr[kBlocks]{};
    short pcm[kBlocks][kBlockFrames * 2]{};
    FILE* capture = nullptr;
    uint32_t capturedFrames = 0;
};

Device& D() {
    static Device d;
    if (!d.csInit) { InitializeCriticalSection(&d.cs); d.csInit = true; }
    return d;
}

struct Lock {
    Lock() { EnterCriticalSection(&D().cs); }
    ~Lock() { LeaveCriticalSection(&D().cs); }
};

void put16(FILE* f, uint16_t v) { std::fputc(v & 0xff, f); std::fputc(v >> 8, f); }
void put32(FILE* f, uint32_t v) { put16(f, uint16_t(v & 0xffff)); put16(f, uint16_t(v >> 16)); }

void writeWavHeader(FILE* f, uint32_t frames) {
    const uint32_t bytes = frames * 4;
    std::fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, kRate); put32(f, kRate * 4); put16(f, 4); put16(f, 16);
    std::fwrite("data", 1, 4, f); put32(f, bytes);
}

// Frames from a stream's queue into the ring, converted to float. Caller holds the lock.
void pushFrames(rAudioBuffer* s, const void* data, int frames) {
    const unsigned ch = s->channels;
    for (int i = 0; i < frames && s->count < s->capFrames; ++i) {
        float* dst = &s->ring[((s->head + s->count) % s->capFrames) * ch];
        for (unsigned c = 0; c < ch; ++c) {
            const size_t k = size_t(i) * ch + c;
            if (s->sampleSize == 32) dst[c] = static_cast<const float*>(data)[k];
            else if (s->sampleSize == 16) dst[c] = static_cast<const short*>(data)[k] / 32768.0f;
            else dst[c] = (static_cast<const unsigned char*>(data)[k] - 128) / 128.0f;
        }
        ++s->count;
    }
}

// The next source frame (stereo), refilling from the stream's callback when its queue runs dry.
void popFrame(rAudioBuffer* s, float out[2]) {
    if (s->count == 0 && s->callback) {
        std::vector<unsigned char> tmp(size_t(kBlockFrames) * s->channels * (s->sampleSize / 8));
        s->callback(tmp.data(), kBlockFrames);
        pushFrames(s, tmp.data(), kBlockFrames);
    }
    if (s->count == 0) { out[0] = out[1] = 0; return; }   // underrun: silence
    const float* f = &s->ring[s->head * s->channels];
    out[0] = f[0]; out[1] = s->channels > 1 ? f[1] : f[0];
    s->head = (s->head + 1) % s->capFrames;
    --s->count;
}

void mix(short* out, int frames) {
    static std::vector<float> acc;
    acc.assign(size_t(frames) * 2, 0.0f);
    Device& d = D();
    {
        Lock lk;
        for (rAudioBuffer* s : d.streams) {
            if (!s->playing || s->paused) continue;
            const double step = double(s->rate) * std::max(s->pitch, 0.01f) / kRate;
            const float gl = std::min(1.0f, 2.0f * (1.0f - s->pan)) * s->volume, gr = std::min(1.0f, 2.0f * s->pan) * s->volume;
            const size_t base = acc.size();
            acc.resize(base + size_t(frames) * 2);   // this stream's frames, for its processors
            float* buf = &acc[base];
            for (int i = 0; i < frames; ++i) {
                s->frac += step;
                while (s->frac >= 1.0) { s->a[0] = s->b[0]; s->a[1] = s->b[1]; popFrame(s, s->b); s->frac -= 1.0; }
                const float t = float(s->frac);
                buf[2 * i] = s->a[0] + (s->b[0] - s->a[0]) * t;
                buf[2 * i + 1] = s->a[1] + (s->b[1] - s->a[1]) * t;
            }
            for (AudioCallback p : s->processors) p(buf, unsigned(frames));
            for (int i = 0; i < frames; ++i) { acc[size_t(2 * i)] += buf[2 * i] * gl; acc[size_t(2 * i + 1)] += buf[2 * i + 1] * gr; }
            acc.resize(base);
        }
        for (AudioCallback p : d.mixedProcessors) p(acc.data(), unsigned(frames));
    }
    for (int i = 0; i < frames * 2; ++i) {
        const float v = std::clamp(acc[size_t(i)] * d.master, -1.0f, 1.0f);
        out[i] = short(std::lround(v * 32767.0f));
    }
}

DWORD WINAPI feeder(LPVOID) {
    Device& d = D();
    if (d.capture) {   // real-time mix into a file
        const DWORD start = GetTickCount();
        uint64_t done = 0;
        static short blk[kBlockFrames * 2];
        while (!d.quit) {
            const uint64_t due = uint64_t(GetTickCount() - start) * kRate / 1000;
            while (done + kBlockFrames <= due + kBlockFrames * 2) {   // stay ~2 blocks ahead, like a device queue
                mix(blk, kBlockFrames);
                std::fwrite(blk, sizeof(short), kBlockFrames * 2, d.capture);
                d.capturedFrames += kBlockFrames;
                done += kBlockFrames;
            }
            Sleep(5);
        }
        return 0;
    }
    while (!d.quit) {
        WaitForSingleObject(d.event, 100);
        for (WAVEHDR& h : d.hdr) {
            if (d.quit) break;
            if (h.dwFlags & WHDR_INQUEUE) continue;
            mix(reinterpret_cast<short*>(h.lpData), kBlockFrames);
            waveOutWrite(d.wo, &h, sizeof h);
        }
    }
    return 0;
}

} // namespace
} // namespace foundry::compat

using namespace foundry::compat;

extern "C" {

void InitAudioDevice(void) {
    Device& d = D();
    if (d.ready) return;
    const char* cap = std::getenv("FOUNDRY_AUDIO_CAPTURE");
    if (cap && *cap) {
        d.capture = std::fopen(cap, "wb");
        if (!d.capture) return;
        writeWavHeader(d.capture, 0);
        d.capturedFrames = 0;
    } else {
        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_PCM; fmt.nChannels = 2; fmt.nSamplesPerSec = kRate; fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = 4; fmt.nAvgBytesPerSec = kRate * 4;
        d.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (waveOutOpen(&d.wo, WAVE_MAPPER, &fmt, DWORD_PTR(d.event), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            CloseHandle(d.event); d.event = nullptr; d.wo = nullptr;
            return;   // no sound device: the game runs silent
        }
        for (int k = 0; k < kBlocks; ++k) {
            WAVEHDR& h = d.hdr[k];
            h = WAVEHDR{};
            h.lpData = reinterpret_cast<LPSTR>(d.pcm[k]);
            h.dwBufferLength = sizeof d.pcm[k];
            std::memset(d.pcm[k], 0, sizeof d.pcm[k]);
            waveOutPrepareHeader(d.wo, &h, sizeof h);
        }
    }
    d.quit = 0;
    d.thread = CreateThread(nullptr, 0, feeder, nullptr, 0, nullptr);
    if (d.thread) SetThreadPriority(d.thread, THREAD_PRIORITY_TIME_CRITICAL);
    if (d.event) SetEvent(d.event);   // fill the queue straight away
    d.ready = d.thread != nullptr;
}

void CloseAudioDevice(void) {
    Device& d = D();
    if (!d.ready) return;
    InterlockedExchange(&d.quit, 1);
    if (d.event) SetEvent(d.event);
    WaitForSingleObject(d.thread, INFINITE);
    CloseHandle(d.thread); d.thread = nullptr;
    if (d.wo) {
        waveOutReset(d.wo);
        for (WAVEHDR& h : d.hdr) waveOutUnprepareHeader(d.wo, &h, sizeof h);
        waveOutClose(d.wo); d.wo = nullptr;
    }
    if (d.event) { CloseHandle(d.event); d.event = nullptr; }
    if (d.capture) {
        std::fseek(d.capture, 0, SEEK_SET);
        writeWavHeader(d.capture, d.capturedFrames);
        std::fclose(d.capture); d.capture = nullptr;
    }
    d.ready = false;
}

bool IsAudioDeviceReady(void) { return D().ready; }
void SetMasterVolume(float volume) { Lock lk; D().master = std::max(volume, 0.0f); }
float GetMasterVolume(void) { return D().master; }

AudioStream LoadAudioStream(unsigned sampleRate, unsigned sampleSize, unsigned channels) {
    AudioStream st{};
    if (sampleRate == 0 || (sampleSize != 8 && sampleSize != 16 && sampleSize != 32) || channels < 1 || channels > 2) return st;
    auto* s = new rAudioBuffer;
    s->rate = sampleRate; s->sampleSize = sampleSize; s->channels = channels;
    Lock lk;
    s->capFrames = size_t(std::max(D().defaultBufferFrames, 64)) * 2;   // raylib's two sub-buffers
    s->ring.assign(s->capFrames * channels, 0.0f);
    D().streams.push_back(s);
    st.buffer = s; st.sampleRate = sampleRate; st.sampleSize = sampleSize; st.channels = channels;
    return st;
}

bool IsAudioStreamValid(AudioStream stream) { return stream.buffer != nullptr && stream.sampleRate > 0 && stream.channels > 0; }

void UnloadAudioStream(AudioStream stream) {
    if (!stream.buffer) return;
    Lock lk;
    auto& v = D().streams;
    v.erase(std::remove(v.begin(), v.end(), stream.buffer), v.end());
    delete stream.buffer;
}

void UpdateAudioStream(AudioStream stream, const void* data, int frameCount) {
    if (!stream.buffer || !data || frameCount <= 0) return;
    Lock lk;
    pushFrames(stream.buffer, data, frameCount);
}

bool IsAudioStreamProcessed(AudioStream stream) {
    if (!stream.buffer) return false;
    Lock lk;
    return stream.buffer->capFrames - stream.buffer->count >= stream.buffer->capFrames / 2;   // a sub-buffer is free
}

void PlayAudioStream(AudioStream stream) { if (stream.buffer) { Lock lk; stream.buffer->playing = true; stream.buffer->paused = false; } }
void PauseAudioStream(AudioStream stream) { if (stream.buffer) { Lock lk; stream.buffer->paused = true; } }
void ResumeAudioStream(AudioStream stream) { if (stream.buffer) { Lock lk; stream.buffer->paused = false; } }
bool IsAudioStreamPlaying(AudioStream stream) { return stream.buffer && stream.buffer->playing && !stream.buffer->paused; }
void StopAudioStream(AudioStream stream) {
    if (!stream.buffer) return;
    Lock lk;
    rAudioBuffer* s = stream.buffer;
    s->playing = false; s->paused = false; s->head = s->count = 0; s->frac = 0;
    s->a[0] = s->a[1] = s->b[0] = s->b[1] = 0;
}
void SetAudioStreamVolume(AudioStream stream, float volume) { if (stream.buffer) { Lock lk; stream.buffer->volume = std::max(volume, 0.0f); } }
void SetAudioStreamPitch(AudioStream stream, float pitch) { if (stream.buffer) { Lock lk; stream.buffer->pitch = pitch; } }
void SetAudioStreamPan(AudioStream stream, float pan) { if (stream.buffer) { Lock lk; stream.buffer->pan = std::clamp(pan, 0.0f, 1.0f); } }
void SetAudioStreamBufferSizeDefault(int size) { Lock lk; D().defaultBufferFrames = size > 0 ? size : 4096; }
void SetAudioStreamCallback(AudioStream stream, AudioCallback callback) { if (stream.buffer) { Lock lk; stream.buffer->callback = callback; } }

// Processors see the stream's frames as interleaved stereo floats (mono streams are spread to both channels).
void AttachAudioStreamProcessor(AudioStream stream, AudioCallback processor) { if (stream.buffer && processor) { Lock lk; stream.buffer->processors.push_back(processor); } }
void DetachAudioStreamProcessor(AudioStream stream, AudioCallback processor) {
    if (!stream.buffer) return;
    Lock lk;
    auto& v = stream.buffer->processors;
    v.erase(std::remove(v.begin(), v.end(), processor), v.end());
}
void AttachAudioMixedProcessor(AudioCallback processor) { if (processor) { Lock lk; D().mixedProcessors.push_back(processor); } }
void DetachAudioMixedProcessor(AudioCallback processor) {
    Lock lk;
    auto& v = D().mixedProcessors;
    v.erase(std::remove(v.begin(), v.end(), processor), v.end());
}

} // extern "C"

namespace foundry::compat {
int GetAudioStreamQueuedFrames(AudioStream stream) {
    if (!stream.buffer) return 0;
    Lock lk;
    return int(stream.buffer->count);
}
} // namespace foundry::compat
