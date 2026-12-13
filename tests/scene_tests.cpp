#include "scene/Scene.hpp"
#include "scene/Collision.hpp"
#include "scene/ScenePhysics.hpp"
#include <cmath>
#include <cstdio>

using namespace foundry::scene;
using foundry::compat::Vector3;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float e = 0.05f) { return std::fabs(a - b) < e; }

int main() {
    Scene s;
    CHECK(s.exec("cube crate pos=0,1,0 scale=2 color=200,120,60").ok);
    CHECK(s.exec("add sphere ball pos=3,0.5,1").ok);
    CHECK(s.exec("light lamp pos=0,3,0 range=9 intensity=14 color=#ff5a3c").ok);
    CHECK(s.entities.size() == 3);
    CHECK(s.find("crate") && s.find("lamp") && s.find("ball"));
    if (failures) return 1;
    CHECK(s.find("crate")->scale.y == 2.0f);                 // single number fills all three
    CHECK(s.find("lamp")->color.r == 255 && s.find("lamp")->color.g == 0x5a);

    // errors leave the scene untouched and say what is wrong
    uint64_t rev = s.revision();
    Result r = s.exec("cube crate");
    CHECK(!r.ok && r.message.find("already exists") != std::string::npos);
    r = s.exec("set crate pos=1,2");
    CHECK(!r.ok && r.message.find("pos") != std::string::npos);
    r = s.exec("set crate bogus=1");
    CHECK(!r.ok && r.message.find("valid:") != std::string::npos);
    r = s.exec("move nothere 1,0,0");
    CHECK(!r.ok && r.message.find("no entity") != std::string::npos);
    CHECK(s.exec("frobnicate").ok == false);
    CHECK(s.revision() == rev);

    // relative edits
    CHECK(s.exec("move crate 1,0,0").ok);
    CHECK(s.find("crate")->pos.x == 1.0f);
    CHECK(s.exec("rotate crate 0,45,0").ok);
    CHECK(s.exec("scale crate 0.5").ok && s.find("crate")->scale.x == 1.0f);

    // undo / redo
    CHECK(s.exec("delete ball").ok && s.find("ball") == nullptr);
    CHECK(s.exec("undo").ok && s.find("ball") != nullptr);
    CHECK(s.exec("redo").ok && s.find("ball") == nullptr);
    CHECK(s.exec("undo").ok);
    CHECK(s.exec("duplicate crate copy offset=0,0,2").ok && s.find("copy")->pos.z == 2.0f);
    CHECK(s.exec("rename copy twin").ok && s.find("twin") && !s.find("copy"));
    CHECK(s.exec("# a comment line").ok && s.exec("cube c2 pos=0,0,0 # trailing comment").ok);
    CHECK(s.exec("delete c2").ok);
    CHECK(s.exec("sun dir=0,-1,0 intensity=3").ok && s.env.sunIntensity == 3.0f);
    CHECK(!s.exec("sun dir=0,0,0").ok);                     // zero direction rejected
    CHECK(s.exec("camera pos=1,2,3 target=0,0,0 fov=60").ok);

    // file round trip: serialize -> load -> serialize is stable, and the file is valid commands
    std::string text = s.serialize();
    { std::string se; CHECK(s.save("scene_test_tmp.fscene", se)); }
    Scene t; std::string e;
    CHECK(t.load("scene_test_tmp.fscene", e));
    CHECK(t.serialize() == text);
    CHECK(t.entities.size() == s.entities.size());
    CHECK(!t.canUndo());                                    // loading is not an undoable edit
    std::remove("scene_test_tmp.fscene");

    // a bad line reports file:line
    { FILE* f = std::fopen("scene_bad_tmp.fscene", "wb"); std::fputs("cube a\ncube a\n", f); std::fclose(f); }
    CHECK(!t.load("scene_bad_tmp.fscene", e) && e.find(":2:") != std::string::npos);
    std::remove("scene_bad_tmp.fscene");

    // picking
    Scene p;
    p.exec("cube near pos=0,0,0"); p.exec("sphere far pos=0,0,-5"); p.exec("cube rotated pos=4,0,0 rot=0,45,0 scale=2,1,0.2");
    float tt;
    int hit = p.pick({{0, 0, 10}, {0, 0, -1}}, tt);
    CHECK(hit >= 0 && p.entities[size_t(hit)].name == "near" && std::fabs(tt - 9.5f) < 1e-3f);   // nearest of the two in line
    CHECK(p.pick({{0, 0.9f, 10}, {0, 0, -1}}, tt) < 0);                                          // misses everything
    // the thin rotated slab is hit face-on, and missed where an unrotated slab would be hit
    CHECK(p.pick({{4, 0, 10}, {0, 0, -1}}, tt) == 2);
    p.exec("light lamp pos=0,5,0");
    hit = p.pick({{0, 5, 10}, {0, 0, -1}}, tt);
    CHECK(hit >= 0 && p.entities[size_t(hit)].name == "lamp");              // lights pickable
    p.exec("set near visible=0");
    hit = p.pick({{0, 0, 10}, {0, 0, -1}}, tt);
    CHECK(hit >= 0 && p.entities[size_t(hit)].name == "far");                                    // hidden entities are not picked

    {   // OBJ meshes: import, picking is exact (a hole in the middle is not hit), errors are clear
        Scene m; m.setBaseDir("models/");
        Result r = m.exec("mesh ring file=torus.obj pos=0,0,0");
        CHECK(r.ok);
        const ObjMesh* o = m.model("torus.obj");
        CHECK(o && o->triangleCount() == 32 * 16 * 2);
        CHECK(o && std::fabs(o->hi[0] - 0.95f) < 1e-3f && std::fabs(o->hi[1] - 0.25f) < 1e-3f);   // R + r, r
        float t;
        CHECK(m.pick({{0.7f, 5, 0}, {0, -1, 0}}, t) == 0 && std::fabs(t - 4.75f) < 1e-2f);        // through the tube: top at y=0.25
        CHECK(m.pick({{0, 5, 0}, {0, -1, 0}}, t) < 0);                                            // the hole: inside the box, no hit
        CHECK(m.exec("mesh lone file=pyramid.obj pos=5,0,0").ok);
        CHECK(m.model("pyramid.obj")->triangleCount() == 6);   // quad = 2 tris, 3 sides, 1 face via negative indices
        CHECK(!m.exec("mesh bad file=missing.obj").ok);
        CHECK(!m.exec("mesh nofile").ok);
        CHECK(!m.exec("cube c file=x.obj").ok);
        CHECK(m.serialize().find("mesh ring pos=0,0,0 file=torus.obj") != std::string::npos);
        std::string se;
        CHECK(m.save("models/_roundtrip_tmp.fscene", se));
        Scene back; CHECK(back.load("models/_roundtrip_tmp.fscene", se) && back.entities.size() == 2 && back.entities[0].file == "torus.obj");
        CHECK(back.pick({{0.7f, 5, 0}, {0, -1, 0}}, t) == 0);   // meshes resolve relative to the scene file
        std::remove("models/_roundtrip_tmp.fscene");
    }
    {   // texture / tile / solid / props / new kinds: parsing, round trip, errors
        Scene m;
        CHECK(m.exec("cube wall pos=0,1,0 texture=brick.png tile=2,3 prop.hp=10 prop.team=red").ok);
        const Entity* w = m.find("wall");
        CHECK(w && w->texture == "brick.png" && w->tileU == 2 && w->tileV == 3 && w->solid && w->props.at("hp") == "10");
        CHECK(m.exec("set wall prop.hp=").ok && !m.find("wall")->props.count("hp"));           // empty value removes a property
        CHECK(!m.exec("light l1 texture=x.png").ok && !m.exec("set wall tile=0").ok && !m.exec("set wall prop.=1").ok);
        CHECK(m.exec("spawn start pos=1,0,2 rot=0,90,0").ok && !m.find("start")->solid);
        CHECK(m.exec("trigger door pos=0,1,5 scale=2,2,1 prop.event=open_door").ok && m.find("door")->scale.z == 1);
        CHECK(m.exec("marker note pos=3,1,3 prop.text=hello").ok);
        CHECK(m.exec("set door solid=1").ok);
        std::string text = m.serialize();
        CHECK(text.find("texture=brick.png tile=2,3") != std::string::npos && text.find("prop.event=open_door") != std::string::npos && text.find(" solid=1") != std::string::npos);
        std::string se; CHECK(m.save("models/_props_tmp.fscene", se));
        Scene back; CHECK(back.load("models/_props_tmp.fscene", se) && back.serialize() == text);
        std::remove("models/_props_tmp.fscene");
        float t;
        int h = m.pick({{1, 1, 10}, {0, 0, -1}}, t);                     // the spawn marker is pickable
        CHECK(h >= 0);
    }
    {   // collision + walker
        Scene m;
        m.exec("plane floor scale=40");                                  // surface at y = 0
        m.exec("cube wall pos=0,1,5 scale=6,2,0.5");                     // a wall across z = 5
        m.exec("cube step pos=-8,0.15,0 scale=2,0.3,2");                  // a 0.3 high ledge
        m.exec("cube pillar pos=8,2,0 scale=1,4,1 solid=0");             // not solid: walk through
        m.exec("trigger zone pos=-3,1,-3 scale=2,2,2 rot=0,45,0");
        auto solids = solidBoxes(m);
        CHECK(solids.size() == 3);                                       // floor, wall, step (pillar is not solid)
        Walker w; w.pos = {0, 2.0f, 0};
        for (int i = 0; i < 120; ++i) stepWalker(w, solids, {0, 0, 0}, false, 1.0f / 60);
        CHECK(w.onGround && std::fabs(w.pos.y) < 0.02f);                 // fell onto the floor and rests there
        for (int i = 0; i < 240; ++i) stepWalker(w, solids, {0, 0, 4}, false, 1.0f / 60);   // walks toward the wall for 4 s
        CHECK(w.pos.z < 5 - 0.25f - 0.25f + 0.01f && w.pos.z > 4.0f);    // stopped at the wall (z = 4.75 - radius), did not pass through
        Walker fast = w; fast.pos = {0, 0, 0};
        for (int i = 0; i < 20; ++i) stepWalker(fast, solids, {0, 0, 80}, false, 1.0f / 30);   // absurdly fast: still cannot tunnel
        CHECK(fast.pos.z < 5.0f);
        Walker j; j.pos = {0, 0, 0}; j.onGround = true;
        float peak = 0; stepWalker(j, solids, {0, 0, 0}, true, 1.0f / 60);
        for (int i = 0; i < 90; ++i) { stepWalker(j, solids, {0, 0, 0}, false, 1.0f / 60); peak = std::max(peak, j.pos.y); }
        CHECK(peak > 1.0f && peak < 1.5f && j.onGround);                 // v^2 / 2g = 1.28 m jump, lands again
        Walker s; s.pos = {-8, 0, -3.5f}; s.onGround = true;             // steps up the 0.3 ledge
        for (int i = 0; i < 100; ++i) stepWalker(s, solids, {0, 0, 2.5f}, false, 1.0f / 60);
        CHECK(s.pos.z > 0.5f && std::fabs(s.pos.y - 0.3f) < 0.05f);
        Walker p; p.pos = {8, 0, -3}; p.onGround = true;                  // walks straight through the non-solid pillar
        for (int i = 0; i < 90; ++i) stepWalker(p, solids, {0, 0, 4}, false, 1.0f / 60);
        CHECK(p.pos.z > 1.0f);
        CHECK(triggersAt(m, {-3, 1, -3}).size() == 1);
        CHECK(triggersAt(m, {-3 + 1.3f, 1, -3}).size() == 1 && triggersAt(m, {-3 + 1.5f, 1, -3}).empty());   // rotated 45 deg: the corner reaches sqrt(2) = 1.41 along a world axis
        CHECK(triggersAt(m, {-3 + 0.9f, 1, -3 + 0.9f}).empty());                                              // ...but the same distance diagonally is outside the edge
        m.exec("spawn start pos=2,0,3");
        CHECK(findSpawn(m) && findSpawn(m)->name == "start");
    }
    {   // physics keys and scene simulation
        Scene s;
        CHECK(s.exec("plane ground pos=0,0,0 scale=20,1,20").ok);
        CHECK(s.exec("cube crate pos=0,3,0 scale=1,1,1 body=dynamic mass=2 bounce=0.2 friction=0.8").ok);
        CHECK(s.exec("sphere ball pos=3,4,0 scale=1,1,1 body=dynamic").ok);
        CHECK(s.exec("trigger zone pos=0,0.5,0 scale=3,2,3").ok);
        CHECK(!s.exec("plane p2 body=dynamic").ok && !s.exec("cube c3 body=wobbly").ok && !s.exec("set crate mass=-1").ok && !s.exec("light l body=dynamic").ok);
        CHECK(s.serialize().find("body=dynamic mass=2 bounce=0.2 friction=0.8") != std::string::npos);
        ScenePhysics sim; sim.build(s);
        int enters = 0, exits = 0;
        for (int i = 0; i < 240; ++i) for (const PhysicsEvent& e : sim.update(1.0f / 60.0f)) if (e.a == "zone" || e.b == "zone") (e.begin ? enters : exits)++;
        sim.writeBack(s);
        CHECK(near(s.find("crate")->pos.y, 0.5f) && near(s.find("ball")->pos.y, 0.5f) && near(s.find("ground")->pos.y, 0));
        CHECK(enters >= 1);   // the crate fell through the trigger zone and stopped inside it
        CHECK(s.find("zone")->pos.y == 0.5f);                         // static things are not written back
        // dropping a rotated crate: written-back Euler angles produce the same orientation as the body
        Scene t2; t2.exec("plane g pos=0,0,0 scale=20,1,20"); t2.exec("cube b pos=0,0.9,0 rot=20,30,40 body=dynamic");
        ScenePhysics s2; s2.build(t2); s2.update(0.05f); s2.writeBack(t2);
        Vector3 viaMatrix = Vector3Transform({1, 0, 0}, Scene::modelMatrix(*t2.find("b")));
        foundry::physics::V3 viaBody = s2.world.get(s2.bodyOf(1))->rotation.rotate({1, 0, 0}) + foundry::physics::V3{t2.find("b")->pos.x, t2.find("b")->pos.y, t2.find("b")->pos.z};
        CHECK(near(viaMatrix.x, viaBody.x) && near(viaMatrix.y, viaBody.y) && near(viaMatrix.z, viaBody.z));
        int hitE = -1; float tt = 0; ScenePhysics s3; Scene t3; t3.exec("cube wall pos=0,0,5"); s3.build(t3);
        CHECK(s3.raycast({0, 0, 0}, {0, 0, 1}, 50, hitE, tt) && hitE == 0 && near(tt, 4.5f));
    }
    std::printf(failures ? "%d failure(s)\n" : "scene tests passed\n", failures);
    return failures;
}
