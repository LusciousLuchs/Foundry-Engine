#include "game2d/Game2D.hpp"
#include "game2d/Map2D.hpp"
#include <cstdio>

using namespace foundry::game2d;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) < e; }

int main() {
    // --- sprite sheet frames
    {
        Texture2D t{1, 64, 32, 1, 7};
        SpriteSheet s(t, 16, 16);
        CHECK(s.columns == 4 && s.rows == 2 && s.frameCount() == 8);
        Rectangle f5 = s.frame(5);
        CHECK(f5.x == 16 && f5.y == 16 && f5.width == 16);
        CHECK(s.frame(99).x == 48 && s.frame(-3).x == 0);   // clamped
    }
    // --- animation
    {
        AnimPlayer p; p.play({2, 5, 10, true});
        CHECK(p.frame() == 2);
        p.update(0.1f);  CHECK(p.frame() == 3);
        p.update(0.25f); CHECK(p.frame() == 5);     // 0.35 s * 10 fps = frame 3 -> 2+3
        p.update(0.1f);  CHECK(p.frame() == 2);     // wrapped
        AnimPlayer q; q.play({0, 3, 4, false});
        q.update(10.0f);
        CHECK(q.finished && q.frame() == 3);        // one-shot holds on the last frame
        q.play({0, 3, 4, false});                   // same animation again: does not restart
        CHECK(q.finished);
        q.play({0, 3, 4, false}, true);             // explicit restart
        CHECK(!q.finished && q.frame() == 0);
    }
    // --- tile map collision
    {
        TileMap m(10, 6, 16);
        for (int x = 0; x < 10; ++x) m.set(x, 5, 1);          // floor
        for (int y = 0; y < 6; ++y) m.set(7, y, 1);           // wall at x=7
        m.setSolid(1);
        CHECK(m.isSolidAt(3, 5) && !m.isSolidAt(3, 4) && m.isSolidAt(-1, 0) && m.isSolidAt(10, 0));   // outside is solid

        // falls and lands flush on the floor
        Rectangle player{20, 10, 10, 14};
        auto mv = m.moveAndCollide(player, {0, 200});
        CHECK(mv.hitY && mv.onGround && near(mv.rect.y + mv.rect.height, 5 * 16.0f));
        // walks into the wall and stops flush (wall starts at x = 7*16 = 112)
        auto w = m.moveAndCollide({90, 64, 10, 14}, {50, 0});
        CHECK(w.hitX && near(w.rect.x + w.rect.width, 112.0f));
        // very fast movement does not tunnel through the one-tile wall
        auto fast = m.moveAndCollide({90, 64, 10, 14}, {4000, 0});
        CHECK(fast.hitX && fast.rect.x + fast.rect.width <= 112.001f);
        // moving left along the floor against the map edge
        auto edge = m.moveAndCollide({20, 64, 10, 14}, {-500, 0});
        CHECK(edge.hitX && near(edge.rect.x, 0.0f));
        // ceiling: jumping up into a block
        m.set(3, 1, 1);
        auto up = m.moveAndCollide({48, 40, 10, 14}, {0, -100});
        CHECK(up.hitY && !up.onGround && near(up.rect.y, 2 * 16.0f));      // flush under the block at row 1
        // free space: no hits, exact displacement
        auto free = m.moveAndCollide({20, 20, 10, 10}, {5, 3});
        CHECK(!free.hitX && !free.hitY && near(free.rect.x, 25) && near(free.rect.y, 23));
        // diagonal into a corner resolves each axis independently (slides along the wall)
        auto slide = m.moveAndCollide({100, 60, 10, 14}, {30, 10});
        CHECK(slide.hitX && near(slide.rect.x + slide.rect.width, 112.0f));
    }
    // --- camera follow
    {
        Camera2D cam{{400, 300}, {0, 0}, 0, 1};
        Camera2D c1 = followCamera(cam, {100, 50}, 1.0f / 60.0f, 8.0f);
        CHECK(c1.target.x > 0 && c1.target.x < 100);                       // moves toward, not past
        Camera2D slow = followCamera(cam, {100, 50}, 1.0f / 30.0f, 8.0f);
        Camera2D two = followCamera(followCamera(cam, {100, 50}, 1.0f / 60.0f, 8.0f), {100, 50}, 1.0f / 60.0f, 8.0f);
        CHECK(near(slow.target.x, two.target.x, 1e-2f));                   // frame-rate independent
        Rectangle world{0, 0, 1000, 600};
        Camera2D clamped = followCamera(cam, {5000, 5000}, 10.0f, 50.0f, &world, {800, 600});
        CHECK(near(clamped.target.x, 600) && near(clamped.target.y, 300));  // half a screen in from the world edge
        Camera2D small = followCamera(cam, {0, 0}, 10.0f, 50.0f, &world, {2000, 2000});
        CHECK(near(small.target.x, 500) && near(small.target.y, 300));     // world smaller than the screen: centred
    }
    // --- Map2D: commands, save/load round trip, fill, mover
    {
        Map2D m;
        CHECK(m.exec("resize 10 6").ok && m.tiles.width == 10);
        CHECK(m.exec("rect 0 5 9 5 1").changed && m.tiles.at(4, 5) == 1);
        CHECK(m.exec("solid 1").ok && m.tiles.isSolidId(1));
        CHECK(!m.exec("paint 99 0 1").ok && !m.exec("paint 0 0 -1").ok && !m.exec("bogus").ok);
        CHECK(m.exec("fill 0 0 2").message == "50 tiles" || m.exec("fill 0 0 3").ok);
        CHECK(m.exec("add spawn pos=24,60").ok && m.findSpawn() && near(m.findSpawn()->pos.x, 24));
        CHECK(m.exec("add sprite name=coin pos=40,40 size=8,8 tex=a.png prop.value=5").ok);
        CHECK(!m.exec("add sprite name=coin").ok && !m.exec("set coin pos=x").ok && !m.exec("add banana").ok);
        CHECK(m.pick({41, 41}) >= 0 && m.objs[size_t(m.pick({41, 41}))].name == "coin" && m.pick({0, 0}) < 0);
        std::string err; m.sheet = "t.png"; m.frameW = 8; m.frameH = 8;
        CHECK(m.save("/tmp/foundry_map2d_test.fmap", err));
        Map2D n; CHECK(n.load("/tmp/foundry_map2d_test.fmap", err));
        CHECK(n.tiles.width == 10 && n.tiles.height == 6 && n.tiles.at(3, 5) == 1 && n.tiles.isSolidId(1) && n.sheet == "t.png" && n.frameW == 8);
        CHECK(n.objs.size() == 2 && n.find("coin") && n.find("coin")->props.at("value") == "5" && n.find("coin")->texture == "a.png");
        CHECK(n.find("coin")->color.a == 255 && near(n.find("coin")->size.x, 8));
        Map2D bad; CHECK(!bad.load("/nonexistent.fmap", err));
        Map2D f; f.exec("resize 4 4"); for (int x = 0; x < 4; ++x) f.tiles.set(x, 2, 1);
        CHECK(f.fill(0, 0, 7) == 8 && f.tiles.at(0, 3) == 0);   // rows 0-1 filled, wall row and below untouched
        auto trig = m.overlapping({0, 0, 100, 100}, "spawn"); CHECK(trig.size() == 1);
        // mover lands on the floor, runs and is stopped by walls
        Map2D g; g.exec("resize 12 4"); g.exec("rect 0 3 11 3 1"); g.exec("rect 8 0 8 3 1"); g.exec("solid 1");
        Mover2D p; p.pos = {20, 30};
        for (int i = 0; i < 120; ++i) p.step(g.tiles, 0, false, 1 / 60.0f);
        CHECK(p.onGround && near(p.pos.y, 48, 0.1f));
        for (int i = 0; i < 300; ++i) p.step(g.tiles, 1, false, 1 / 60.0f);
        CHECK(p.pos.x < 8 * 16 && p.pos.x > 8 * 16 - 8);
        p.pos = {20, 48}; p.step(g.tiles, 0, false, 1 / 60.0f); p.step(g.tiles, 0, true, 1 / 60.0f); CHECK(p.vel.y < 0);
    }
    std::printf(failures ? "%d failure(s)\n" : "game2d tests passed\n", failures);
    return failures;
}
