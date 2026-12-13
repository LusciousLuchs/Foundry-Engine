// Every brick .obj exported from art/bricks loads with Foundry's OBJ loader and
// has the standard size: 8 mm per stud minus 0.2 mm, 3.2 mm per plate, 1.7 mm studs,
// plus 0.12 mm of raised logo on the studs (the obj_lod set has no logo).
// File names say the part: brick_2x4, plate_1x6, tile_2x2, slope_2x3, brick_tall_1x2.
#include "scene/Obj.hpp"
#include "scene/Scene.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

static bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

// usage: brick_tests <path to art/bricks/export>   (the brick kit lives in the PolyBrick repo)
int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: brick_tests <art/bricks/export dir>\n"); return 2; }
    int failures = 0, parts = 0;
    const std::string root = argv[1];
    for (const std::string sub : {"/obj", "/obj_lod"}) {
        const std::string dirS = root + sub; const char* dir = dirS.c_str();
        const bool logo = sub == "/obj";
        int here = 0;
        for (const auto& e : std::filesystem::directory_iterator(dir)) {
            if (e.path().extension() != ".obj") continue;
            std::string name = e.path().stem().string(), err;
            foundry::scene::ObjMesh m;
            if (!foundry::scene::loadObj(e.path().string(), m, err)) {
                std::printf("FAIL %s/%s: %s\n", dir, name.c_str(), err.c_str());
                ++failures;
                continue;
            }
            int x = 0, y = 0;
            std::sscanf(name.substr(name.rfind('_') + 1).c_str(), "%dx%d", &x, &y);
            int plates = startsWith(name, "brick_tall") ? 15
                       : (startsWith(name, "brick") || startsWith(name, "slope")) ? 3 : 1;
            bool studs = !startsWith(name, "tile");
            double top = studs ? 0.0017 + (logo ? 0.00012 : 0.0) : 0.0;
            double want[3] = {x * 0.008 - 0.0002, plates * 0.0032 + top, y * 0.008 - 0.0002};
            bool ok = std::fabs(m.lo[1]) < 1e-6;  // sits on y = 0
            for (int i = 0; i < 3; ++i) ok = ok && std::fabs((m.hi[i] - m.lo[i]) - want[i]) < 1e-5;
            if (!ok) {
                std::printf("FAIL %s/%s: size %.5f x %.5f x %.5f m, want %.5f x %.5f x %.5f\n", dir, name.c_str(),
                            m.hi[0] - m.lo[0], m.hi[1] - m.lo[1], m.hi[2] - m.lo[2], want[0], want[1], want[2]);
                ++failures;
            }
            ++parts;
            ++here;
        }
        if (here == 0) {
            std::printf("FAIL no parts found in %s\n", dir);
            return 1;
        }
    }
    {   // `place` snaps to studs and stacks
        foundry::scene::Scene sc; sc.setBaseDir(root + "/obj_lod/");
        sc.exec("mesh a file=brick_2x4.obj pos=0.013,0.5,0.001");
        sc.exec("mesh b file=brick_2x4.obj pos=5,0.5,0.002");
        auto r1 = sc.exec("place a"); auto r2 = sc.exec("place b 0.004,0.002");
        foundry::scene::BrickInfo bi; bool isBrick = sc.brickInfo(*sc.find("a"), bi);
        bool ok = r1.ok && r2.ok && isBrick && bi.studsX == 2 && bi.studsZ == 4 && std::fabs(sc.find("a")->pos.y) < 1e-6f
               && std::fabs(sc.find("b")->pos.y - 0.0096f) < 1e-5f && std::fabs(sc.find("a")->pos.x - 0.016f) < 1e-6f;
        if (!ok) { std::printf("FAIL place: a=%g,%g,%g b.y=%g\n", sc.find("a")->pos.x, sc.find("a")->pos.y, sc.find("a")->pos.z, sc.find("b")->pos.y); ++failures; }
        if (sc.exec("place nothing").ok) { std::printf("FAIL place on missing entity\n"); ++failures; }
    }
    std::printf("%d brick parts checked, %d failures\n", parts, failures);
    return failures ? 1 : 0;
}
