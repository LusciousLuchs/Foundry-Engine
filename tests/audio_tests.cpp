// 3D sound math: attenuation models, range fade, pan in the listener's frame, Doppler and occlusion.
#include "audio/Spatial.hpp"
#include <cmath>
#include <cstdio>
using namespace foundry::audio;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) < e; }

int main() {
    Listener l;   // at the origin facing -Z, Y up: right is +X
    EmitterParams p; p.minDistance = 2; p.maxDistance = 100;
    // inverse rolloff: 1 inside min, min/d beyond
    CHECK(near(spatialize(l, {0, 0, -1}, {}, p).gain, 1));
    CHECK(near(spatialize(l, {0, 0, -8}, {}, p).gain, 0.25f));
    CHECK(near(spatialize(l, {0, 0, -40}, {}, p).gain, 0.05f));
    // fades to silence at max distance, culled beyond
    const float g95 = spatialize(l, {0, 0, -95}, {}, p).gain;
    CHECK(g95 > 0 && g95 < 0.5f * 2.0f / 95.0f + 1e-4f);
    CHECK(!spatialize(l, {0, 0, -100.5}, {}, p).audible);
    // linear and exponential
    EmitterParams lin = p; lin.model = Rolloff::Linear;
    CHECK(near(spatialize(l, {0, 0, -51}, {}, lin).gain, 0.5f));
    EmitterParams ex = p; ex.model = Rolloff::Exponential; ex.rolloff = 2;
    CHECK(near(spatialize(l, {0, 0, -4}, {}, ex).gain, 0.25f));
    // pan: right = +X when facing -Z
    CHECK(near(spatialize(l, {10, 0, 0}, {}, p).pan, 1));
    CHECK(near(spatialize(l, {-10, 0, 0}, {}, p).pan, -1));
    CHECK(near(spatialize(l, {0, 0, -10}, {}, p).pan, 0));
    CHECK(near(spatialize(l, {0, 0, 10}, {}, p).pan, 0));                  // behind: centred
    CHECK(near(spatialize(l, {1, 0, 0}, {}, p).pan, 0.5f));                // inside min distance the image narrows
    EmitterParams wide = p; wide.spread = 1;
    CHECK(near(spatialize(l, {10, 0, 0}, {}, wide).pan, 0));
    Listener turned = l; turned.forward = {1, 0, 0};                        // facing +X: right is +Z
    CHECK(near(spatialize(turned, {0, 0, 10}, {}, p).pan, 1));
    // far from the origin: doubles keep small offsets exact
    Listener far = l; far.position = {3.0e6, 0, -2.0e6};
    CHECK(near(spatialize(far, {3.0e6 + 8, 0, -2.0e6}, {}, p).pan, 1) && near(spatialize(far, {3.0e6 + 8, 0, -2.0e6}, {}, p).gain, 0.25f));
    // Doppler: approaching raises pitch, receding lowers it, listener motion counts too
    const float up = spatialize(l, {0, 0, -50}, {0, 0, 30}, p).pitch, down = spatialize(l, {0, 0, -50}, {0, 0, -30}, p).pitch;
    CHECK(near(up, 343.0f / (343.0f - 30.0f)) && near(down, 343.0f / 373.0f));
    Listener moving = l; moving.velocity = {0, 0, -30};
    CHECK(near(spatialize(moving, {0, 0, -50}, {}, p).pitch, 373.0f / 343.0f));
    EmitterParams nod = p; nod.doppler = 0;
    CHECK(near(spatialize(l, {0, 0, -50}, {0, 0, 30}, nod).pitch, 1));
    CHECK(spatialize(l, {0, 0, -50}, {0, 0, 1000}, p).pitch <= 2.0f);       // supersonic is clamped
    // occlusion
    EmitterParams occ = p; occ.occlusion = 1;
    CHECK(near(spatialize(l, {0, 0, -8}, {}, occ).gain, 0.25f * 0.25f));
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("audio tests passed\n");
    return 0;
}
