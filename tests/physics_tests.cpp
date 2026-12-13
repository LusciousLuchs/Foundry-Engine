#include "physics/Physics.hpp"
#include <cstdio>
using namespace foundry::physics;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float e = 0.02f) { return std::fabs(a - b) < e; }

static BodyDesc floorPlane() { BodyDesc d; d.shape = ShapeType::Plane; d.type = BodyType::Static; d.planeNormal = {0, 1, 0}; return d; }
static BodyDesc box(V3 pos, V3 half = {0.5f, 0.5f, 0.5f}, float mass = 1) { BodyDesc d; d.shape = ShapeType::Box; d.halfExtents = half; d.position = pos; d.mass = mass; return d; }
static BodyDesc ball(V3 pos, float r = 0.5f, float mass = 1) { BodyDesc d; d.shape = ShapeType::Sphere; d.radius = r; d.position = pos; d.mass = mass; return d; }
static void run(World& w, float sec) { for (int i = 0; i < int(sec * 60); ++i) w.step(1.0f / 60.0f); }

int main() {
    // quaternion / Euler convention round trip
    {
        V3 e{20, 35, -50};
        V3 back = Quat::fromEulerDeg(e).toEulerDeg();
        CHECK(near(back.x, 20, 0.01f) && near(back.y, 35, 0.01f) && near(back.z, -50, 0.01f));
        V3 r = Quat::fromEulerDeg({0, 90, 0}).rotate({1, 0, 0});   // Y 90deg: +x -> -z (right-handed)
        CHECK(near(r.x, 0, 1e-4f) && near(r.z, -1, 1e-4f));
    }
    // free fall: x = g t^2 / 2
    { World w; int id = w.add(ball({0, 100, 0})); run(w, 1.0f); CHECK(near(w.get(id)->position.y, 100 - 4.905f, 0.12f)); }
    // ball bounces on the floor with restitution, loses energy
    {
        World w; w.add(floorPlane());
        BodyDesc b = ball({0, 3, 0}); b.restitution = 0.6f; int id = w.add(b);
        float maxAfter = 0; bool bounced = false;
        for (int i = 0; i < 240; ++i) { w.step(1 / 60.0f); float vy = w.get(id)->velocity.y; if (vy > 0.5f) bounced = true; if (bounced) maxAfter = std::max(maxAfter, w.get(id)->position.y); }
        CHECK(bounced && maxAfter < 3.0f && maxAfter > 0.8f);
        run(w, 8); CHECK(near(w.get(id)->position.y, 0.5f, 0.03f));
    }
    // a box settles on the floor, flat, and goes to sleep
    {
        World w; w.add(floorPlane()); int id = w.add(box({0, 2, 0}, {0.5f, 0.5f, 0.5f}));
        w.get(id)->rotation = Quat::fromEulerDeg({10, 0, 15});
        run(w, 5);
        const Body* b = w.get(id);
        CHECK(near(b->position.y, 0.5f, 0.03f) && b->sleeping);
        V3 up = b->rotation.rotate({0, 1, 0}); CHECK(up.y > 0.999f);
    }
    // stack of 6 boxes stays stacked and still
    {
        World w; w.add(floorPlane()); int ids[6];
        for (int i = 0; i < 6; ++i) ids[i] = w.add(box({0, 0.5f + float(i) * 1.001f, 0}));
        run(w, 6);
        for (int i = 0; i < 6; ++i) { const Body* b = w.get(ids[i]); CHECK(near(b->position.x, 0, 0.05f) && near(b->position.z, 0, 0.05f) && near(b->position.y, 0.5f + float(i), 0.08f)); }
    }
    // box on a static box (box-box), offset: it should not tunnel and should rest on top
    {
        World w; BodyDesc g = box({0, -0.5f, 0}, {10, 0.5f, 10}); g.type = BodyType::Static; w.add(g);
        int id = w.add(box({1, 3, 0.3f}, {0.5f, 0.5f, 0.5f}));
        run(w, 4);
        CHECK(near(w.get(id)->position.y, 0.5f, 0.04f));
    }
    // friction: a box on a 20 degree ramp stays with high friction, slides with none
    {
        for (int pass = 0; pass < 2; ++pass) {
            World w; BodyDesc ramp = box({0, 0, 0}, {10, 0.5f, 10}); ramp.type = BodyType::Static; ramp.rotation = Quat::fromEulerDeg({0, 0, 20}); ramp.friction = pass == 0 ? 1.0f : 0.0f; w.add(ramp);
            BodyDesc b = box({0, 1.1f, 0}); b.rotation = Quat::fromEulerDeg({0, 0, 20}); b.friction = pass == 0 ? 1.0f : 0.0f; b.allowSleep = false; int id = w.add(b);
            run(w, 2);
            float moved = std::fabs(w.get(id)->position.x);
            if (pass == 0) CHECK(moved < 0.2f); else CHECK(moved > 1.5f);
        }
    }
    // sphere vs sphere momentum (equal masses, head-on, restitution 1: velocities swap)
    {
        World w; w.gravity = {0, 0, 0};
        BodyDesc a = ball({-2, 0, 0}); a.restitution = 1; a.linearDamping = 0; a.velocity = {5, 0, 0};
        BodyDesc b = ball({2, 0, 0}); b.restitution = 1; b.linearDamping = 0;
        int ia = w.add(a), ib = w.add(b); run(w, 1.5f);
        CHECK(near(w.get(ia)->velocity.x, 0, 0.3f) && near(w.get(ib)->velocity.x, 5, 0.3f));
    }
    // impulses and angular response
    {
        World w; w.gravity = {0, 0, 0}; int id = w.add(box({0, 0, 0}));
        w.applyImpulse(id, {2, 0, 0}, {0, 0.5f, 0});
        CHECK(near(w.get(id)->velocity.x, 2) && std::fabs(w.get(id)->angularVelocity.z) > 1.0f);
    }
    // triggers: no response, enter/exit events
    {
        World w; w.gravity = {0, 0, 0};
        BodyDesc t = box({0, 0, 0}, {1, 1, 1}); t.type = BodyType::Static; t.isTrigger = true; int it = w.add(t);
        BodyDesc o = ball({-3, 0, 0}); o.velocity = {2, 0, 0}; o.linearDamping = 0; int io = w.add(o);
        int enters = 0, exits = 0; float maxDev = 0;
        for (int i = 0; i < 240; ++i) { w.step(1 / 60.0f); for (auto& e : w.events()) { if ((e.a == it || e.b == it)) (e.begin ? enters : exits)++; } maxDev = std::max(maxDev, std::fabs(w.get(io)->velocity.x - 2)); }
        CHECK(enters == 1 && exits == 1 && maxDev < 1e-3f);
    }
    // layers: bodies that do not collide pass through
    {
        World w; BodyDesc f = floorPlane(); f.layer = 2; w.add(f);
        BodyDesc b = ball({0, 2, 0}); b.layer = 1; b.mask = 1; int id = w.add(b);
        run(w, 2); CHECK(w.get(id)->position.y < -2);
    }
    // raycasts
    {
        World w; int ib = w.add(box({0, 0, 5}, {1, 1, 1})); w.get(ib)->type = BodyType::Static; w.add(floorPlane());
        RayHit h;
        CHECK(w.raycast({0, 0, 0}, {0, 0, 1}, 100, h) && h.body == ib && near(h.t, 4, 1e-3f) && near(h.normal.z, -1, 1e-3f));
        CHECK(w.raycast({0, 5, 0}, {0, -1, 0}, 100, h) && near(h.t, 5, 1e-3f) && near(h.normal.y, 1, 1e-3f));
        CHECK(!w.raycast({0, 0, 0}, {0, 0, -1}, 100, h) || h.body != ib);
        CHECK(!w.raycast({3, 0, 0}, {0, 0, 1}, 100, h));
        int is = w.add(ball({0, 0, -4}, 1)); w.get(is)->type = BodyType::Static;
        CHECK(w.raycast({0, 0, 0}, {0, 0, -1}, 100, h) && h.body == is && near(h.t, 3, 1e-3f));
        CHECK(w.overlapSphere({0, 0.5f, 4}, 0.2f).size() == 1);
    }
    // rotated box edge case: a box balanced on a corner falls over and rests flat
    {
        World w; w.add(floorPlane()); BodyDesc b = box({0, 3, 0}); b.rotation = Quat::fromEulerDeg({40, 0, 30}); int id = w.add(b);
        run(w, 8); CHECK(near(w.get(id)->position.y, 0.5f, 0.04f));
    }
    // update(): fixed steps from variable frame times; remove/reuse ids
    {
        World w; int a = w.add(ball({0, 10, 0})); int n = w.update(0.0f) + w.update(1.0f / 30.0f) + w.update(0.005f);
        CHECK(n == 2); w.remove(a); CHECK(w.count() == 0 && !w.get(a)); int b = w.add(ball({})); CHECK(b == a);
    }
    // performance sanity: 400 boxes dropped in a pile, 2 seconds, must stay finite
    {
        World w; w.add(floorPlane()); BodyDesc wall = box({-6, 2, 0}, {0.5f, 2, 6}); wall.type = BodyType::Static; w.add(wall);
        for (int i = 0; i < 400; ++i) w.add(box({float(i % 8) - 3, 1 + float(i / 64) * 1.1f, float((i / 8) % 8) - 3.5f}, {0.4f, 0.4f, 0.4f}));
        run(w, 2);
        bool finite = true; for (int i = 1; i < w.capacity(); ++i) { const Body* b = w.get(i); if (b && !(std::fabs(b->position.y) < 50)) finite = false; }
        CHECK(finite);
    }
    std::printf(failures ? "%d failure(s)\n" : "physics tests passed\n", failures);
    return failures;
}
