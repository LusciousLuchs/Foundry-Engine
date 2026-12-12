// A 2D game on the engine: tile map with collision, animated sprite, parallax, camera follow, thousands of coins.
// Uses only the raylib-style API plus engine/game2d. Controls: A/D or arrows move, Space/W/Up jump.
//   platformer_demo.exe [--frames N] [--screenshot out.png] [--auto]      (--auto: scripted input, deterministic)
#include "compat/raylib.hpp"
#include "game2d/Game2D.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace foundry::compat;
using namespace foundry::game2d;

static Color shade(Color c, float k) { return {(unsigned char)(c.r * k), (unsigned char)(c.g * k), (unsigned char)(c.b * k), c.a}; }

// 8 tiles of 16x16: 1 grass, 2 dirt, 3 stone, 4 brick, 5 wood plank, 6 gold ore, 7 spikes (not solid), 8 water-ish
static Texture2D makeTileset() {
    const int T = 16;
    Image im = GenImageColor(T * 8, T, Color{0, 0, 0, 0});
    auto fill = [&](int i, Color c) { ImageDrawRectangle(&im, i * T, 0, T, T, c); };
    auto speck = [&](int i, Color c, int seed) { for (int k = 0; k < 14; ++k) { int x = (seed * 7 + k * 5) % T, y = (seed * 3 + k * 11) % T; ImageDrawRectangle(&im, i * T + x, y, 1, 1, c); } };
    fill(0, Color{118, 84, 52, 255}); ImageDrawRectangle(&im, 0, 0, T, 5, Color{84, 168, 60, 255}); ImageDrawRectangle(&im, 0, 0, T, 2, Color{120, 204, 84, 255}); speck(0, Color{92, 62, 36, 255}, 1);
    fill(1, Color{118, 84, 52, 255}); speck(1, Color{92, 62, 36, 255}, 2); speck(1, Color{146, 108, 70, 255}, 5);
    fill(2, Color{120, 124, 134, 255}); ImageDrawRectangle(&im, 2 * T, 0, T, 1, Color{150, 154, 164, 255}); speck(2, Color{92, 96, 106, 255}, 3);
    fill(3, Color{178, 78, 58, 255}); for (int r = 0; r < 4; ++r) ImageDrawRectangle(&im, 3 * T, r * 4 + 3, T, 1, Color{120, 50, 38, 255}); for (int r = 0; r < 4; ++r) ImageDrawRectangle(&im, 3 * T + (r % 2 ? 4 : 10), r * 4, 1, 4, Color{120, 50, 38, 255});
    fill(4, Color{176, 128, 70, 255}); ImageDrawRectangle(&im, 4 * T, 7, T, 1, Color{120, 84, 44, 255}); ImageDrawRectangle(&im, 4 * T, 15, T, 1, Color{120, 84, 44, 255});
    fill(5, Color{120, 124, 134, 255}); speck(5, Color{92, 96, 106, 255}, 3); for (int k = 0; k < 5; ++k) ImageDrawCircle(&im, 5 * T + 3 + (k * 7) % 11, 3 + (k * 5) % 11, 1, Color{250, 210, 60, 255});
    for (int k = 0; k < 4; ++k) { int x0 = 6 * T + k * 4; for (int h = 0; h < 8; ++h) ImageDrawRectangle(&im, x0 + 2 - h / 4, 16 - h, 1 + (h / 4) * 0, 1, Color{200, 205, 215, 255}); ImageDrawRectangle(&im, x0 + 1, 8, 3, 8, Color{200, 205, 215, 255}); }
    fill(7, Color{60, 120, 210, 180});
    Texture2D t = LoadTextureFromImage(im);
    UnloadImage(im);
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
    return t;
}

// 16x24 frames: 0-1 idle, 2-5 run, 6 jump, 7 fall.
static Texture2D makePlayerSheet() {
    const int W = 16, H = 24;
    Image im = GenImageColor(W * 8, H, Color{0, 0, 0, 0});
    for (int f = 0; f < 8; ++f) {
        int ox = f * W, bob = (f == 1) ? 1 : 0, leg = 0;
        if (f >= 2 && f <= 5) { leg = (f - 2) % 2 == 0 ? 3 : -3; bob = (f % 2 == 0) ? 0 : 1; }
        if (f == 6) leg = 4; if (f == 7) leg = -4;
        ImageDrawRectangle(&im, ox + 4, 8 + bob, 8, 9, Color{60, 110, 220, 255});                    // body
        ImageDrawRectangle(&im, ox + 5, 2 + bob, 6, 6, Color{240, 200, 160, 255});                   // head
        ImageDrawRectangle(&im, ox + 5, 1 + bob, 6, 2, Color{90, 54, 30, 255});                      // hair
        ImageDrawRectangle(&im, ox + 9, 4 + bob, 1, 2, Color{20, 20, 30, 255});                      // eye
        ImageDrawRectangle(&im, ox + 4 - (leg > 0 ? 0 : 0) + leg / 2, 17, 3, 7, Color{40, 50, 90, 255});     // legs
        ImageDrawRectangle(&im, ox + 9 - leg / 2, 17, 3, 7, Color{40, 50, 90, 255});
    }
    Texture2D t = LoadTextureFromImage(im);
    UnloadImage(im);
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
    return t;
}

static Texture2D makeCoinSheet() {   // 6 frames of a spinning coin, 12x12
    Image im = GenImageColor(12 * 6, 12, Color{0, 0, 0, 0});
    for (int f = 0; f < 6; ++f) {
        float k = std::fabs(std::cos(float(f) / 6.0f * PI));
        int w = std::max(2, int(10 * k));
        ImageDrawRectangle(&im, f * 12 + 6 - w / 2, 1, w, 10, Color{250, 205, 50, 255});
        ImageDrawRectangle(&im, f * 12 + 6 - w / 2, 1, std::max(1, w / 4), 10, Color{255, 240, 140, 255});
    }
    Texture2D t = LoadTextureFromImage(im);
    UnloadImage(im);
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
    return t;
}

int main(int argc, char** argv) {
    int maxFrames = -1; const char* shot = nullptr; bool autoplay = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!std::strcmp(argv[i], "--auto")) autoplay = true;
    }
    InitWindow(1024, 576, "Foundry 2D");
    SetExitKey(KEY_NULL);

    SpriteSheet tiles(makeTileset(), 16, 16), player(makePlayerSheet(), 16, 24), coinSheet(makeCoinSheet(), 12, 12);

    // ---- world: rolling hills, caves, platforms ----
    const int W = 220, H = 40;
    TileMap map(W, H, 16);
    for (int id : {1, 2, 3, 4, 5, 6}) map.setSolid(id);
    for (int x = 0; x < W; ++x) {
        int top = 24 + int(std::lround(4 * std::sin(x * 0.11f) + 2 * std::sin(x * 0.37f + 1.3f)));
        for (int y = top; y < H; ++y) map.set(x, y, y == top ? 1 : (y < top + 4 ? 2 : ((x * 7 + y * 13) % 17 == 0 ? 6 : 3)));
        if (x % 29 == 14 && x > 10) for (int w = -3; w <= 3; ++w) map.set(x + w, top - 5, 5);      // floating planks
        if (x % 41 == 20) map.set(x, top - 1, 7);                                                    // spikes
    }
    std::vector<Vector2> coins;
    for (int i = 0; i < 5000; ++i) {
        int x = 6 + (i * 37) % (W - 12), y = 4 + (i * 17) % 26;
        if (map.isSolidAt(x, y) || map.at(x, y) != 0) continue;
        coins.push_back({x * 16.0f + 2, y * 16.0f + 2});
    }
    int topAtStart = 0; while (!map.isSolidAt(8, topAtStart)) ++topAtStart;

    Rectangle body{8 * 16.0f, float(topAtStart - 2) * 16.0f, 10, 22};
    Vector2 vel{0, 0};
    bool grounded = false, facingLeft = false;
    AnimPlayer anim;
    Camera2D cam{{512, 330}, {body.x, body.y}, 0, 2.0f};
    int collected = 0;
    float t = 0;

    int frame = 0;
    while (!WindowShouldClose() && (maxFrames < 0 || frame < maxFrames)) {
        float dt = (maxFrames > 0 || autoplay) ? 1.0f / 60.0f : GetFrameTime();
        t += dt;
        // ---- input ----
        float move = 0; bool jump = false;
        if (autoplay) { move = 1; jump = (frame % 70) == 20; }
        else {
            move = float((IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) ? 1 : 0) - float((IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) ? 1 : 0);
            jump = IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_W) || IsKeyPressed(KEY_UP);
        }
        // ---- physics: acceleration, gravity, jump, tile collision ----
        vel.x += (move * 150.0f - vel.x) * std::min(1.0f, 12.0f * dt);
        vel.y = std::min(vel.y + 900.0f * dt, 420.0f);
        if (jump && grounded) vel.y = -300.0f;
        auto mv = map.moveAndCollide(body, {vel.x * dt, vel.y * dt});
        body = mv.rect;
        if (mv.hitX) vel.x = 0;
        if (mv.hitY) vel.y = 0;
        grounded = mv.onGround;
        if (move != 0) facingLeft = move < 0;
        // spikes respawn the player
        if (map.at(int((body.x + 5) / 16), int((body.y + body.height - 1) / 16)) == 7) { body.x = 8 * 16.0f; body.y = float(topAtStart - 2) * 16.0f; vel = {0, 0}; }
        if (body.y > H * 16.0f) { body.x = 8 * 16.0f; body.y = 0; vel = {0, 0}; }
        // ---- animation ----
        if (!grounded) anim.play({vel.y < 0 ? 6 : 7, vel.y < 0 ? 6 : 7, 1, true});
        else if (std::fabs(vel.x) > 20) anim.play({2, 5, 10, true});
        else anim.play({0, 1, 2, true});
        anim.update(dt);
        // ---- coins ----
        Rectangle pr = body;
        for (size_t i = 0; i < coins.size();) {
            if (CheckCollisionRecs(pr, {coins[i].x, coins[i].y, 12, 12})) { coins[i] = coins.back(); coins.pop_back(); ++collected; } else ++i;
        }
        // ---- camera ----
        Rectangle world = map.bounds();
        cam = followCamera(cam, {body.x + body.width / 2, body.y + 4}, dt, 6.0f, &world, {1024, 576});

        if (shot && frame == (maxFrames > 0 ? maxFrames - 1 : 5)) TakeScreenshot(shot);

        BeginDrawing();
        // sky gradient + parallax hills (drawn in screen space, shifted by the camera)
        ClearBackground(Color{120, 190, 235, 255});
        DrawRectangleGradientV(0, 0, 1024, 576, Color{70, 140, 220, 255}, Color{190, 225, 245, 255});
        for (int layer = 0; layer < 3; ++layer) {
            float par = 0.10f + 0.12f * float(layer);
            Color col = shade(Color{80, 150, 110, 255}, 0.62f + 0.14f * float(layer));
            for (int k = -1; k < 12; ++k) {
                float x = float(k) * 230.0f - std::fmod(cam.target.x * par, 230.0f);
                DrawEllipse(int(x + 110), 470 + layer * 34, 170 - layer * 20, 120 - layer * 10, col);
            }
        }
        BeginMode2D(cam);
        Rectangle view{cam.target.x - 512 / cam.zoom - 16, cam.target.y - 330 / cam.zoom - 16, 1024 / cam.zoom + 32, 576 / cam.zoom + 32};
        map.draw(tiles, view);
        for (const Vector2& c : coins) {
            if (c.x < view.x || c.y < view.y || c.x > view.x + view.width || c.y > view.y + view.height) continue;
            int f = int(t * 8 + c.x * 0.05f) % 6;
            DrawTexturePro(coinSheet.texture, coinSheet.frame(f), {c.x, c.y, 12, 12}, {0, 0}, 0, WHITE);
        }
        player.draw(anim.frame(), {body.x - 3, body.y - 2}, {0, 0}, 0, 1, facingLeft);
        EndMode2D();

        // HUD in screen space
        DrawRectangleRounded({12, 12, 250, 62}, 0.25f, 12, Fade(BLACK, 0.55f));
        DrawText(TextFormat("coins %d / %d", collected, int(coins.size()) + collected), 26, 22, 18, Color{255, 220, 90, 255});
        auto st = GetRenderStats();
        DrawText(TextFormat("%d fps   %u GPU cmds   %u verts", GetFPS(), st.commands, st.vertices), 26, 46, 14, Color{210, 215, 225, 255});
        EndDrawing();
        ++frame;
    }
    auto st = GetRenderStats();
    std::printf("ok: %d frames, collected %d coins, last frame: %u GPU commands, %u vertices (%zu coins in the world)\n", frame, collected, st.commands, st.vertices, coins.size());
    CloseWindow();
    return 0;
}
