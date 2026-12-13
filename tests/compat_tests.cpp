#define WIN32_LEAN_AND_MEAN
#define NOUSER
#define NOGDI
#define NOMINMAX
// Windows-only checks that do not need a window or GPU (run under Wine in CI).
#include "compat/raylib.hpp"
#include "render/Renderer.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <cmath>
#include <cstdlib>
#include <vector>
#include <algorithm>
#include <cstdint>

extern "C" __declspec(dllimport) void __stdcall Sleep(unsigned long ms);   // not <windows.h>: its names clash with raylib's

#include "compat_test_data.inc"
#undef PlaySound   // (windows.h, pulled in by the renderer header, defines a PlaySound macro)
using namespace foundry::compat;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

// Every triangle must wind counter-clockwise seen from outside (raylib's front face), i.e. its geometric
// normal agrees with the stored normal; back-face culling relies on it.
static int badWinding(const Mesh& m, bool outwardFromOrigin) {
    int bad = 0;
    for (int t = 0; t < m.vertexCount / 3; ++t) {
        const float* p = m.vertices + t * 9;
        Vector3 a{p[0], p[1], p[2]}, b{p[3], p[4], p[5]}, c{p[6], p[7], p[8]};
        Vector3 g = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        if (Vector3Length(g) < 1e-5f) continue;   // slivers at the poles: sign is rounding noise
        const float* n = m.normals + t * 9;
        Vector3 sn{n[0] + n[3] + n[6], n[1] + n[4] + n[7], n[2] + n[5] + n[8]};
        if (Vector3DotProduct(g, sn) <= 0) ++bad;
    }
    (void)outwardFromOrigin;
    return bad;
}

int main() {
    Mesh cube = GenMeshCube(1, 2, 3), sph = GenMeshSphere(1, 12, 16), cyl = GenMeshCylinder(1, 2, 20), cone = GenMeshCone(1, 2, 20), pl = GenMeshPlane(2, 2, 3, 3);
    CHECK(cube.triangleCount == 12);
    CHECK(badWinding(cube, true) == 0);
    CHECK(badWinding(sph, true) == 0);
    CHECK(badWinding(cyl, true) == 0);
    CHECK(badWinding(cone, true) == 0);
    CHECK(badWinding(pl, true) == 0);

    // the game's shader sources resolve to precompiled shaders by hash; unknown ones do not
    const char* vs = "#version 330\nvoid main(){}";
    CHECK(foundry::render::findPortedShader(vs, vs) == nullptr);
    CHECK(foundry::render::findPortedShaderByName("gunsmith_lit") != nullptr);
    CHECK(foundry::render::findPortedShaderByName("builtin_default") != nullptr);

    // generated images
    Image im = GenImageColor(4, 4, Color{10, 20, 30, 255});
    ImageDrawRectangle(&im, 1, 1, 2, 2, Color{200, 0, 0, 255});
    auto* px = static_cast<unsigned char*>(im.data);
    CHECK(px[0] == 10 && px[(1 * 4 + 1) * 4] == 200 && px[(3 * 4 + 3) * 4 + 2] == 30);
    UnloadImage(im);
    CHECK(TextFormat("%d-%s", 7, "x")[2] == 'x');
    {   // ray vs mesh: nearest hit, in world space after the transform
        Mesh c = GenMeshCube(2, 2, 2);
        RayCollision hit = GetRayCollisionMesh({{0, 0, 10}, {0, 0, -1}}, c, MatrixTranslate(0, 0, 0));
        CHECK(hit.hit && std::fabs(hit.distance - 9.0f) < 1e-4f && std::fabs(hit.normal.z - 1.0f) < 1e-4f);
        hit = GetRayCollisionMesh({{0, 0, 10}, {0, 0, -1}}, c, MatrixTranslate(0, 0, -5));
        CHECK(hit.hit && std::fabs(hit.distance - 14.0f) < 1e-4f);
        CHECK(!GetRayCollisionMesh({{5, 5, 10}, {0, 0, -1}}, c, MatrixIdentity()).hit);
        UnloadMesh(c);
    }
    {   // 2D collision + camera
        CHECK(CheckCollisionRecs({0, 0, 10, 10}, {9, 9, 5, 5}) && !CheckCollisionRecs({0, 0, 10, 10}, {10, 0, 5, 5}));   // touching edges do not overlap
        Rectangle o = GetCollisionRec({0, 0, 10, 10}, {6, 4, 10, 10});
        CHECK(o.x == 6 && o.y == 4 && o.width == 4 && o.height == 6);
        CHECK(GetCollisionRec({0, 0, 1, 1}, {5, 5, 1, 1}).width == 0);
        CHECK(CheckCollisionCircles({0, 0}, 5, {8, 0}, 3.01f) && !CheckCollisionCircles({0, 0}, 5, {9, 0}, 3));
        CHECK(CheckCollisionCircleRec({15, 5}, 5.1f, {0, 0, 10, 10}) && !CheckCollisionCircleRec({20, 5}, 5, {0, 0, 10, 10}));
        CHECK(CheckCollisionPointCircle({3, 4}, {0, 0}, 5) && !CheckCollisionPointCircle({4, 4}, {0, 0}, 5));
        CHECK(CheckCollisionPointTriangle({1, 1}, {0, 0}, {4, 0}, {0, 4}) && !CheckCollisionPointTriangle({3, 3}, {0, 0}, {4, 0}, {0, 4}));
        Camera2D cam{{400, 300}, {100, 50}, 30.0f, 2.0f};
        CHECK(std::fabs(GetWorldToScreen2D({100, 50}, cam).x - 400) < 1e-3f && std::fabs(GetWorldToScreen2D({100, 50}, cam).y - 300) < 1e-3f);   // the target sits at the offset
        Vector2 w{137.5f, -20.25f}, back = GetScreenToWorld2D(GetWorldToScreen2D(w, cam), cam);
        CHECK(std::fabs(back.x - w.x) < 1e-2f && std::fabs(back.y - w.y) < 1e-2f);                                                          // round trip
        Vector2 a = GetWorldToScreen2D({101, 50}, Camera2D{{0, 0}, {100, 50}, 0, 3.0f});
        CHECK(std::fabs(a.x - 3.0f) < 1e-4f);                                                                                              // zoom scales
        Color c = Fade(Color{10, 20, 30, 255}, 0.5f);
        CHECK(c.a == 127 && ColorLerp(Color{0, 0, 0, 255}, Color{200, 100, 50, 255}, 0.5f).r == 100);
    }
    CHECK(std::strcmp(GetFileExtension("a/b/gun.OBJ"), ".OBJ") == 0 && GetFileExtension("noext") == nullptr);
    CHECK(IsFileExtension("x.PNG", ".png") && IsFileExtension("x.jpg", ".png;.jpg") && !IsFileExtension("x.jpgx", ".jpg"));
    {   // the executable's folder, and file / folder tests on it
        const std::string dir = GetApplicationDirectory();
        CHECK(!dir.empty() && (dir.back() == '\\' || dir.back() == '/'));
        CHECK(DirectoryExists(dir.c_str()) && !FileExists(dir.c_str()) && !DirectoryExists((dir + "no-such-folder").c_str()));
        CHECK(FileExists((dir + "compat_tests.exe").c_str()) && !FileExists((dir + "no-such-file.txt").c_str()));
    }
    CHECK(std::strcmp(GetFileName("C:\\dir\\sub\\f.txt"), "f.txt") == 0 && std::strcmp(GetFileNameWithoutExt("/a/b/f.tar.gz"), "f.tar") == 0);
    {   // PNG decode (stb_image), resize, checker, DEFLATE
        Image png = LoadImageFromMemory(".png", kPng, int(sizeof kPng));
        CHECK(png.data && png.width == 3 && png.height == 2);
        auto* p = static_cast<unsigned char*>(png.data);
        CHECK(p[0] == 255 && p[1] == 0 && p[2] == 0 && p[3] == 255);                 // (0,0) red
        CHECK(p[4 + 1] == 255);                                                       // (1,0) green
        CHECK(p[(1 * 3 + 0) * 4 + 3] == 128 && p[(1 * 3 + 0) * 4 + 1] == 20);          // (0,1) 10,20,30,128
        ImageResize(&png, 6, 4);
        CHECK(png.width == 6 && png.height == 4);
        auto* q = static_cast<unsigned char*>(png.data);
        CHECK(q[0] == 255 && q[1] == 0);                                              // corner stays pure red
        CHECK(q[(0 * 6 + 5) * 4 + 3] == 255);                                        // top-right stays opaque
        UnloadImage(png);
        CHECK(LoadImageFromMemory(".png", reinterpret_cast<const unsigned char*>(kPlain), 8).data == nullptr);                 // garbage is rejected, not decoded
        Image chk = GenImageChecked(16, 16, 4, 4, Color{255, 0, 255, 255}, Color{0, 0, 0, 255});
        auto* c = static_cast<unsigned char*>(chk.data);
        CHECK(c[0] == 255 && c[(0 * 16 + 4) * 4] == 0 && c[(4 * 16 + 4) * 4] == 255); // 4px checks alternate
        UnloadImage(chk);
        int n = 0;
        unsigned char* d = DecompressData(kDeflate, int(sizeof kDeflate), &n);
        CHECK(d && n == int(sizeof kPlain) - 1 && std::memcmp(d, kPlain, size_t(n)) == 0);
        std::free(d);
        int bad = 0;
        CHECK(DecompressData(kPng, 5, &bad) == nullptr || bad >= 0);                   // corrupt input must not crash
    }
#ifdef FOUNDRY_HAS_AUDIO
    {   // raylib's audio module: decoding works without a device; a machine with no sound card must not crash us
        Wave w = LoadWaveFromMemory(".wav", kWav, int(sizeof kWav));
        CHECK(IsWaveValid(w) && w.frameCount == 100 && w.sampleRate == 8000 && w.sampleSize == 16 && w.channels == 1);
        InitAudioDevice();
        bool ready = IsAudioDeviceReady();
        std::printf("audio device ready: %s\n", ready ? "yes" : "no (expected on a machine without a sound device)");
        if (ready) {
            Sound s = LoadSoundFromWave(w);
            CHECK(IsSoundValid(s) && s.frameCount == 100);
            SetSoundVolume(s, 0.5f); SetSoundPitch(s, 1.2f);
            PlaySound(s);
            StopSound(s);
            UnloadSound(s);
        }
        UnloadWave(w);
        CloseAudioDevice();
    }
#endif
#ifdef FOUNDRY_NATIVE_AUDIO
    {   // the native backend: a 441 Hz tone pushed to a 22.05 kHz mono stream comes out of the mixer (captured to a
        // file, as there may be no sound card) at 44.1 kHz stereo, at the right pitch and level
        const char* path = "compat_audio_capture.wav";
        _putenv_s("FOUNDRY_AUDIO_CAPTURE", path);
        InitAudioDevice();
        CHECK(IsAudioDeviceReady());
        SetAudioStreamBufferSizeDefault(8192);
        AudioStream st = LoadAudioStream(22050, 16, 1);
        CHECK(IsAudioStreamValid(st) && IsAudioStreamProcessed(st));
        static short tone[11025];
        for (int i = 0; i < 11025; ++i) tone[i] = short(16000 * std::sin(2 * 3.14159265 * 441.0 * i / 22050.0));
        UpdateAudioStream(st, tone, 11025);
        CHECK(GetAudioStreamQueuedFrames(st) == 11025);
        SetAudioStreamVolume(st, 0.5f);
        PlayAudioStream(st);
        CHECK(IsAudioStreamPlaying(st));
        Sleep(800);
        CHECK(GetAudioStreamQueuedFrames(st) == 0);
        UnloadAudioStream(st);
        CloseAudioDevice();
        _putenv_s("FOUNDRY_AUDIO_CAPTURE", "");
        FILE* f = std::fopen(path, "rb");
        CHECK(f != nullptr);
        if (f) {
            std::vector<unsigned char> d;
            unsigned char buf[4096]; size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
            std::fclose(f);
            std::remove(path);
            CHECK(d.size() > 44 && std::memcmp(d.data(), "RIFF", 4) == 0 && std::memcmp(d.data() + 36, "data", 4) == 0);
            const uint32_t bytes = d.size() > 44 ? uint32_t(d[40] | d[41] << 8 | d[42] << 16 | uint32_t(d[43]) << 24) : 0;
            CHECK(bytes == d.size() - 44 && bytes / 4 >= 22050);   // at least the half second of tone
            const short* pcm = reinterpret_cast<const short*>(d.data() + 44);
            int crossings = 0, loud = 0; double peak = 0;
            for (uint32_t i = 1; i < bytes / 4; ++i) {
                const short l = pcm[2 * i], r = pcm[2 * i + 1], lp = pcm[2 * i - 2];
                if (l != r) { loud = -1000000; break; }                      // mono reaches both sides alike
                if (std::abs(l) > 2000) ++loud;
                if ((lp < 0) != (l < 0)) ++crossings;
                peak = std::max(peak, double(std::abs(l)));
            }
            const double secs = loud / 44100.0;
            std::printf("audio capture: %.2f s of tone, peak %.0f, %d crossings\n", secs, peak, crossings);
            CHECK(loud > 15000 && peak > 7000 && peak < 9000);               // volume 0.5 of 16000
            CHECK(std::abs(crossings - 441) < 30);                           // 441 Hz for 0.5 s: ~441 sign changes
        }
    }
#endif
    std::printf(failures ? "%d failure(s)\n" : "compat tests passed\n", failures);
    return failures;
}
