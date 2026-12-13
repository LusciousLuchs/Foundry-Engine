// JoltWorld (Jolt Physics backend) behaviour tests.
#include "physics/JoltWorld.hpp"
#include <cmath>
#include <cstdio>
using namespace foundry::physics;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(double a, double b, double e = 0.02) { return std::fabs(a - b) < e; }
static void run(JoltWorld& w, float sec) { for (int i = 0; i < int(sec * 60); ++i) w.step(1.0f / 60.0f); }

static BodyId ground(JoltWorld& w, DV3 at = {}, uint8_t layer = 0) {
    JoltBodyDesc d; d.shape = w.createBox({50, 0.5f, 50}); d.position = at + V3{0, -0.5f, 0}; d.motion = Motion::Static; d.layer = layer;
    BodyId id = w.addBody(d);
    w.releaseShape(d.shape);
    return id;
}
static BodyId box(JoltWorld& w, DV3 at, V3 half = {0.5f, 0.5f, 0.5f}, uint8_t layer = 1) {
    JoltBodyDesc d; d.shape = w.createBox(half); d.position = at; d.layer = layer;
    BodyId id = w.addBody(d);
    w.releaseShape(d.shape);
    return id;
}

int main() {
    // resting contact + contact events
    {
        JoltWorld w;
        BodyId g = ground(w), b = box(w, {0, 3, 0});
        bool began = false; float speed = 0;
        for (int i = 0; i < 180; ++i) {
            w.step(1 / 60.0f);
            for (const JoltContact& e : w.contactEvents())
                if (e.kind == JoltContact::Begin && ((e.a == g && e.b == b) || (e.a == b && e.b == g))) { began = true; speed = std::fabs(e.approachSpeed); }
        }
        CHECK(began && speed > 3.0f);
        CHECK(near(w.position(b).y, 0.5, 0.006));
        CHECK(near(w.mass(b), 1000.0, 1.0));   // 1 m^3 at the default density
        run(w, 2);
        CHECK(!w.active(b));                   // went to sleep
    }
    // a stack of 10 boxes stays up
    {
        JoltWorld w; ground(w);
        BodyId top = 0;
        for (int i = 0; i < 10; ++i) top = box(w, {0.01 * (i & 1), 0.5 + i * 1.0, 0});
        run(w, 5);
        CHECK(near(w.position(top).y, 9.5, 0.05) && near(w.position(top).x, 0.01, 0.05));
    }
    // compound body: a T of two boxes; ray hits report which child
    {
        JoltWorld w; ground(w);
        ShapeId a = w.createBox({1, 0.25f, 0.25f}), b = w.createBox({0.25f, 1, 0.25f});
        ShapeId t = w.createCompound({{a, {0, 2, 0}, {}}, {b, {0, 0.75f, 0}, {}}});
        CHECK(t != 0);
        JoltBodyDesc d; d.shape = t; d.position = {0, 0.01, 0};
        BodyId body = w.addBody(d);
        run(w, 2);
        JoltRayHit hit;
        CHECK(w.raycast({0.8, 10, 0}, {0, -1, 0}, 20, hit) && hit.body == body && hit.child == 0 && near(hit.point.y, 2.5, 0.01) && near(hit.normal.y, 1, 0.01));
        CHECK(w.raycast({0, 1, 5}, {0, 0, -1}, 20, hit) && hit.body == body && hit.child == 1 && near(hit.point.z, 0.25, 0.03));
        CHECK(!w.raycast({5, 10, 5}, {0, -1, 0}, 5, hit));
        CHECK(w.raycast({0.8, 10, 0}, {0, -1, 0}, 20, hit, 0xffff, body) && hit.body != body);   // ignore the T: hits the ground
        CHECK(w.raycast({0.8, 10, 0}, {0, -1, 0}, 20, hit, 0x0001) && hit.body != body);         // layer mask: ground only
        // grow the T: setShape keeps the body, mass follows the shape
        float m0 = w.mass(body);
        ShapeId t2 = w.createCompound({{a, {0, 2, 0}, {}}, {b, {0, 0.75f, 0}, {}}, {a, {0, 2.5f, 0}, {}}});
        w.setShape(body, t2);
        CHECK(w.mass(body) > m0 * 1.3f);
        w.releaseShape(a); w.releaseShape(b); w.releaseShape(t); w.releaseShape(t2);
    }
    // hinge: a motor spins a wheel; limits stop a door
    {
        JoltWorld w; w.setGravity({0, 0, 0});
        JoltBodyDesc s; s.shape = w.createBox({0.1f, 0.1f, 0.1f}); s.motion = Motion::Static;
        BodyId anchor = w.addBody(s);
        JoltBodyDesc wd; wd.shape = w.createCylinder(0.1f, 0.5f); wd.position = {0, 0, 0}; wd.rotation = Quat::axisAngle({1, 0, 0}, 1.5707963f);
        BodyId wheel = w.addBody(wd);
        ConstraintId h = w.addHinge(anchor, wheel, {0, 0, 0}, {0, 0, 1});
        w.setMotorVelocity(h, 6.0f, 1000.0f);
        run(w, 1);
        CHECK(near(w.angularVelocity(wheel).z, 6.0, 0.1));
        CHECK(near(w.position(wheel).x, 0, 0.01) && near(w.position(wheel).y, 0, 0.01));
        JoltBodyDesc dd; dd.shape = w.createBox({0.5f, 1, 0.05f}); dd.position = {5.5, 0, 0};
        BodyId door = w.addBody(dd);
        ConstraintId dh = w.addHinge(anchor, door, {5, 0, 0}, {0, 1, 0}, -0.5f, 0.5f);
        w.setAngularVelocity(door, {0, 3, 0});
        run(w, 1);
        CHECK(std::fabs(w.hingeAngle(dh)) <= 0.52f && std::fabs(w.hingeAngle(dh)) > 0.3f);
        w.setMotorPosition(dh, -0.25f, 500.0f);
        run(w, 2);
        CHECK(near(w.hingeAngle(dh), -0.25, 0.03));
        CHECK(w.constraintCount() == 2);
        w.removeBody(door);
        CHECK(w.constraintCount() == 1);
    }
    // slider with limits and motor; distance rope
    {
        JoltWorld w;
        JoltBodyDesc s; s.shape = w.createBox({0.1f, 0.1f, 0.1f}); s.motion = Motion::Static; s.position = {0, 5, 0};
        BodyId anchor = w.addBody(s);
        BodyId cart = box(w, {0, 5, 0}, {0.2f, 0.2f, 0.2f});
        ConstraintId sl = w.addSlider(anchor, cart, {0, 5, 0}, {0, 1, 0}, -1.0f, 1.0f);
        run(w, 2);
        CHECK(near(w.sliderPosition(sl), -1.0, 0.03));   // fell to the lower limit
        w.setMotorPosition(sl, 0.5f, 1e5f);
        run(w, 2);
        CHECK(near(w.sliderPosition(sl), 0.5 - 9.81 / (4 * 9.8696 * 4), 0.03));   // spring sag g / w^2
        CHECK(w.constraintImpulse(sl) > 0);
        BodyId weight = box(w, {3, 5, 0}, {0.2f, 0.2f, 0.2f});
        w.addDistance(anchor, weight, {0, 5, 0}, {3, 5, 0}, 0, 2.0f);
        run(w, 4);
        DV3 d = w.position(weight) - DV3{0, 5, 0};
        CHECK(std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) <= 2.05);
    }
    // fixed joint: two boxes welded together hang from a static anchor; impulse ~ weight * dt
    {
        JoltWorld w;
        JoltBodyDesc s; s.shape = w.createBox({0.5f, 0.5f, 0.5f}); s.motion = Motion::Static; s.position = {0, 10, 0};
        BodyId anchor = w.addBody(s);
        BodyId a = box(w, {0, 9, 0}), b = box(w, {0, 8, 0});
        ConstraintId f1 = w.addFixed(anchor, a);
        w.addFixed(a, b);
        run(w, 1);
        CHECK(near(w.position(b).y, 8, 0.02) && near(w.position(a).y, 9, 0.02));
        const float expected = 2000.0f * 9.81f / 60.0f;   // both boxes hang on f1
        CHECK(near(w.constraintImpulse(f1), expected, expected * 0.15f));
        w.removeConstraint(f1);   // break it: the pair falls
        run(w, 0.5f);
        CHECK(w.position(a).y < 8.5 && near(w.position(b).y - w.position(a).y, -1, 0.02));
    }
    // sensor enter / exit, collision layers
    {
        JoltWorld::Config cfg; cfg.setCollide(0, 2, false);
        JoltWorld w(cfg); ground(w);
        JoltBodyDesc sd; sd.shape = w.createBox({1, 1, 1}); sd.position = {0, 5, 0}; sd.motion = Motion::Static; sd.sensor = true;
        BodyId sensor = w.addBody(sd);
        BodyId b = box(w, {0, 8, 0}, {0.2f, 0.2f, 0.2f});
        int enters = 0, exits = 0;
        for (int i = 0; i < 180; ++i) {
            w.step(1 / 60.0f);
            for (const JoltContact& e : w.contactEvents())
                if (e.sensor && (e.a == sensor || e.b == sensor)) (e.kind == JoltContact::Begin ? enters : exits)++;
        }
        CHECK(enters == 1 && exits == 1);
        CHECK(near(w.position(b).y, 0.2, 0.02));   // passed through the sensor, landed on the ground
        BodyId ghost = box(w, {3, 2, 0}, {0.2f, 0.2f, 0.2f}, 2);
        run(w, 1.5f);
        CHECK(w.position(ghost).y < -2);           // layer 2 does not collide with the ground's layer 0
        CHECK(w.overlapSphere({0, 0.2, 0}, 0.5f).size() >= 1);
    }
    // double precision: 1000 km from the origin, stacking still settles to millimetres
    {
        JoltWorld w;
        DV3 far{1.0e6, 0, -1.0e6};
        ground(w, far);
        BodyId a = box(w, far + V3{0, 0.5f, 0}), b = box(w, far + V3{0.02f, 1.5f, 0});
        run(w, 3);
        CHECK(near(w.position(b).y, 1.5, 0.005) && near(w.position(b).x - far.x, 0.02, 0.005));
        CHECK(near(w.position(a).z - far.z, 0, 0.005));
        JoltRayHit hit;
        CHECK(w.raycast(far + V3{0.02f, 5, 0}, {0, -1, 0}, 10, hit) && hit.body == b && near(hit.point.y, 2.0, 0.005));
    }
    // character: walks, climbs a 0.3 m step, is stopped by a wall, jumps
    {
        JoltWorld w; ground(w);
        JoltBodyDesc st; st.shape = w.createBox({2, 0.15f, 2}); st.motion = Motion::Static; st.position = {4, 0.15, 0};
        BodyId step = w.addBody(st);
        JoltBodyDesc wl; wl.shape = w.createBox({0.5f, 2, 5}); wl.motion = Motion::Static; wl.position = {8, 2, 0};
        w.addBody(wl);
        CharacterDesc cd;
        CharacterId c = w.addCharacter(cd, {0, 0.05, 0});
        for (int i = 0; i < 30; ++i) { w.moveCharacter(c, {0, 0, 0}, 0, 1 / 60.0f); w.step(1 / 60.0f); }
        CHECK(w.characterGrounded(c) && near(w.characterPosition(c).y, 0, 0.05));
        for (int i = 0; i < 90; ++i) { w.moveCharacter(c, {3, 0, 0}, 0, 1 / 60.0f); w.step(1 / 60.0f); }
        CHECK(w.characterPosition(c).x > 3.0 && near(w.characterPosition(c).y, 0.3, 0.05));   // on the step
        CHECK(w.characterGround(c) == step);
        for (int i = 0; i < 120; ++i) { w.moveCharacter(c, {3, 0, 0}, 0, 1 / 60.0f); w.step(1 / 60.0f); }
        CHECK(w.characterPosition(c).x < 7.5 && w.characterPosition(c).x > 7.0);   // wall at x = 7.5
        w.moveCharacter(c, {0, 0, 0}, 5.0f, 1 / 60.0f);
        double peak = 0;
        for (int i = 0; i < 60; ++i) { w.step(1 / 60.0f); w.moveCharacter(c, {0, 0, 0}, 0, 1 / 60.0f); peak = std::max(peak, w.characterPosition(c).y); }
        CHECK(peak > 1.15 && peak < 1.35);   // back on the ground past the step: v^2 / 2g = 1.27
        CHECK(w.characterGrounded(c));
    }
    // vehicle: a 1.2 t car 200 km from the origin drives, steers, brakes
    {
        JoltWorld w(JoltWorld::Config{});
        const DV3 o{200000, 0, 0};
        JoltBodyDesc gd; gd.shape = w.createBox({400, 0.5f, 400}); gd.position = o + V3{0, -0.5f, 0}; gd.motion = Motion::Static; gd.layer = 0;
        w.addBody(gd); w.releaseShape(gd.shape);
        JoltBodyDesc cd; cd.shape = w.createBox({0.9f, 0.3f, 2.0f}); cd.position = o + V3{0, 0.9f, 0}; cd.mass = 1200; cd.layer = 1;
        BodyId car = w.addBody(cd); w.releaseShape(cd.shape);
        VehicleDesc vd;
        for (int i = 0; i < 4; ++i) {
            WheelDesc wd; wd.position = {i % 2 ? -0.9f : 0.9f, -0.1f, i < 2 ? 1.4f : -1.4f};
            wd.maxSteerAngle = i < 2 ? 0.5f : 0.0f; wd.maxHandBrakeTorque = i < 2 ? 0.0f : 4000.0f;
            vd.wheels.push_back(wd);
        }
        VehicleId v = w.addVehicle(car, vd);
        CHECK(v != 0 && w.vehicleCount() == 1);
        run(w, 1.0f);
        bool allContact = true;
        for (int i = 0; i < 4; ++i) allContact = allContact && w.wheelContact(v, i);
        CHECK(allContact);
        const double y0 = w.position(car).y - o.y;
        CHECK(y0 > 0.4 && y0 < 1.0);
        for (int i = 0; i < 300; ++i) { w.setVehicleInput(v, 1, 0, 0, 0); w.step(1.0f / 60.0f); }
        const double dz = w.position(car).z - o.z;
        const float speed = length(w.linearVelocity(car));
        std::printf("vehicle: %.1f m in 5 s, %.1f m/s, gear %d, %.0f rpm\n", dz, speed, w.vehicleGear(v), w.vehicleEngineRpm(v));
        CHECK(dz > 15 && speed > 6 && w.vehicleGear(v) >= 1);
        CHECK(std::fabs(w.position(car).x - o.x) < 1.0);   // drove straight
        const DV3 before = w.position(car);
        for (int i = 0; i < 120; ++i) { w.setVehicleInput(v, 0.5f, 1, 0, 0); w.step(1.0f / 60.0f); }
        const DV3 after = w.position(car);
        std::printf("vehicle: steering right moved x by %.2f\n", after.x - before.x);
        CHECK(after.x - before.x < -1.0);                   // right of +Z with Y up is -X
        for (int i = 0; i < 240; ++i) { w.setVehicleInput(v, 0, 0, 1, 0); w.step(1.0f / 60.0f); }
        CHECK(length(w.linearVelocity(car)) < 0.5f);
        DV3 wp; Quat wr; w.wheelTransform(v, 0, wp, wr);
        CHECK(std::fabs(wp.y - o.y - 0.35) < 0.1);           // wheel centre one radius above the ground
        CHECK(std::fabs(wr.rotate({0, 1, 0}).y) < 0.2f);     // model Y = axle, horizontal
        w.removeBody(car);
        CHECK(w.vehicleCount() == 0);
    }
    // buoyancy: a half-density box floats half submerged; a heavy one sinks
    {
        JoltWorld w(JoltWorld::Config{});
        BodyId wood = box(w, {0, 2, 0});
        BodyId rock = box(w, {5, 0, 0});
        for (int i = 0; i < 900; ++i) {   // light drag bobs for a long time; heavy drag settles in a few seconds
            w.applyBuoyancy(wood, {0, 0, 0}, {0, 1, 0}, 2.0f, 3.0f, 0.5f, {0, 0, 0}, 1.0f / 60.0f);
            w.applyBuoyancy(rock, {0, 0, 0}, {0, 1, 0}, 0.5f, 0.5f, 0.05f, {0, 0, 0}, 1.0f / 60.0f);
            w.step(1.0f / 60.0f);
        }
        std::printf("buoyancy: wood centre %.3f (speed %.3f), rock centre %.2f\n", w.position(wood).y, length(w.linearVelocity(wood)), w.position(rock).y);
        CHECK(std::fabs(w.position(wood).y) < 0.08 && length(w.linearVelocity(wood)) < 0.1f);
        CHECK(w.position(rock).y < -5);
        CHECK(!w.applyBuoyancy(wood, {0, -10, 0}, {0, 1, 0}, 2.0f, 0.5f, 0.05f, {0, 0, 0}, 1.0f / 60.0f));   // water far below
    }
    // aero: a flat plate gliding at 5 degrees angle of attack gets lift; at 0 degrees only drag
    {
        JoltWorld::Config cfg; cfg.gravity = {0, 0, 0};
        JoltWorld w(cfg);
        auto plate = [&](float pitchDeg) {
            JoltBodyDesc d; d.shape = w.createBox({2, 0.05f, 0.5f}); d.position = {pitchDeg * 10.0, 100, 0};
            d.rotation = Quat::axisAngle({1, 0, 0}, -pitchDeg * 3.14159265f / 180.0f);   // nose (+Z) up
            d.linearVelocity = {0, 0, 30}; d.linearDamping = 0; d.angularDamping = 1;
            BodyId id = w.addBody(d); w.releaseShape(d.shape);
            return id;
        };
        BodyId a = plate(5), b = plate(0);
        AeroSurface wing; wing.area = 2.0f;
        for (int i = 0; i < 30; ++i) {
            w.applyAero(a, &wing, 1); w.applyAero(b, &wing, 1);
            w.setAngularVelocity(a, {0, 0, 0}); w.setAngularVelocity(b, {0, 0, 0});
            w.step(1.0f / 60.0f);
        }
        std::printf("aero: lift plate vy %.2f, flat plate vy %.3f vz %.2f\n", w.linearVelocity(a).y, w.linearVelocity(b).y, w.linearVelocity(b).z);
        CHECK(w.linearVelocity(a).y > 0.5f);
        CHECK(std::fabs(w.linearVelocity(b).y) < 0.01f && w.linearVelocity(b).z < 30.0f && w.linearVelocity(b).z > 29.0f);
    }
    // determinism: save, simulate, restore, simulate again -> identical
    {
        JoltWorld w(JoltWorld::Config{});
        ground(w);
        BodyId bs[20];
        for (int i = 0; i < 20; ++i) {
            bs[i] = box(w, {(i % 5) * 0.3, 1.0 + i * 0.7, (i / 5) * 0.25}, {0.2f, 0.2f, 0.2f});
            w.setAngularVelocity(bs[i], {float(i) * 0.3f, 1, 0});
        }
        run(w, 0.5f);
        std::vector<uint8_t> state = w.saveState();
        CHECK(state.size() > 1000);
        run(w, 2);
        DV3 p1[20];
        for (int i = 0; i < 20; ++i) p1[i] = w.position(bs[i]);
        CHECK(w.restoreState(state));
        run(w, 2);
        bool same = true;
        for (int i = 0; i < 20; ++i) { DV3 p = w.position(bs[i]); same = same && p.x == p1[i].x && p.y == p1[i].y && p.z == p1[i].z; }
        CHECK(same);
    }
    if (failures) { std::printf("%d jolt test(s) failed\n", failures); return 1; }
    std::printf("jolt tests passed\n");
    return 0;
}
