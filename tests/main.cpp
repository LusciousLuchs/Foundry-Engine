#include "core/Math.hpp"
#include "compat/raylib.hpp"
#include <cstdio>

using namespace foundry;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL: %s\n", #c); ++failures; } } while (0)

int main() {
    CHECK(dot({1, 0, 0}, {0, 1, 0}) == 0.0f);
    Vec3 c = cross({1, 0, 0}, {0, 1, 0});
    CHECK(c.z == 1.0f);
    CHECK(std::abs(length(normalize({3, 4, 0})) - 1.0f) < 1e-6f);
    {   // picking: world -> screen -> ray must pass through the original point
        using namespace foundry::compat;
        Camera3D cam{{6, 4, 8}, {0, 1, 0}, {0, 1, 0}, 50.0f, CAMERA_PERSPECTIVE};
        Vector3 pts[] = {{0, 1, 0}, {2, 0.5f, -1}, {-3, 2, 1.5f}};
        for (Vector3 w : pts) {
            Vector2 s = GetWorldToScreenEx(w, cam, 1280, 720);
            Ray r = GetScreenToWorldRayEx(s, cam, 1280, 720);
            Vector3 toW = Vector3Subtract(w, r.position);
            float along = Vector3DotProduct(toW, r.direction);
            float off = Vector3Length(Vector3Subtract(toW, Vector3Scale(r.direction, along)));
            CHECK(along > 0 && off < 1e-2f);
        }
        Vector2 c = GetWorldToScreenEx(cam.target, cam, 1280, 720);
        CHECK(std::abs(c.x - 640) < 0.5f && std::abs(c.y - 360) < 0.5f);   // target projects to screen centre
        Ray down{{0.25f, 5, 0.25f}, {0, -1, 0}};
        RayCollision hit = GetRayCollisionTriangle(down, {0, 0, 0}, {0, 0, 1}, {1, 0, 0});
        CHECK(hit.hit && std::abs(hit.distance - 5.0f) < 1e-4f);
        CHECK(!GetRayCollisionTriangle({{2, 5, 2}, {0, -1, 0}}, {0, 0, 0}, {0, 0, 1}, {1, 0, 0}).hit);
        CHECK(GetColor(0xFF8000FFu).g == 0x80);
    }
    {   // XInput report -> raylib gamepad state
        using namespace foundry::platform;
        GamepadState s0;
        XInputReport r{0x1000 | 0x0001 | 0x0100, 255, 10, 32767, 32767, -32768, 0};   // A, d-pad up, LB; LT full, RT light
        GamepadState s1 = nextGamepadState(s0, true, r);
        CHECK(s1.connected && s1.down[GAMEPAD_BUTTON_RIGHT_FACE_DOWN] && s1.pressed[GAMEPAD_BUTTON_RIGHT_FACE_DOWN]);
        CHECK(s1.down[GAMEPAD_BUTTON_LEFT_FACE_UP] && s1.down[GAMEPAD_BUTTON_LEFT_TRIGGER_1] && !s1.down[GAMEPAD_BUTTON_RIGHT_FACE_UP]);
        CHECK(s1.down[GAMEPAD_BUTTON_LEFT_TRIGGER_2] && !s1.down[GAMEPAD_BUTTON_RIGHT_TRIGGER_2]);
        CHECK(s1.axis[GAMEPAD_AXIS_LEFT_X] == 1.0f && s1.axis[GAMEPAD_AXIS_LEFT_Y] == -1.0f && s1.axis[GAMEPAD_AXIS_RIGHT_X] == -1.0f);
        CHECK(s1.axis[GAMEPAD_AXIS_LEFT_TRIGGER] == 1.0f && s1.axis[GAMEPAD_AXIS_RIGHT_TRIGGER] < -0.9f);
        r.buttons = 0x0001;   // A released, d-pad up held
        GamepadState s2 = nextGamepadState(s1, true, r);
        CHECK(s2.released[GAMEPAD_BUTTON_RIGHT_FACE_DOWN] && !s2.down[GAMEPAD_BUTTON_RIGHT_FACE_DOWN]);
        CHECK(s2.down[GAMEPAD_BUTTON_LEFT_FACE_UP] && !s2.pressed[GAMEPAD_BUTTON_LEFT_FACE_UP]);
        GamepadState s3 = nextGamepadState(s2, false, r);   // unplugged: everything released, triggers at rest
        CHECK(!s3.connected && s3.released[GAMEPAD_BUTTON_LEFT_FACE_UP] && s3.axis[GAMEPAD_AXIS_LEFT_TRIGGER] == -1.0f);
    }
    std::printf(failures ? "%d failure(s)\n" : "all tests passed\n", failures);
    return failures;
}
