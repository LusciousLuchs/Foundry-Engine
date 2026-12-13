// Every brick .obj exported from art/bricks loads with Foundry's OBJ loader and
// has the standard size: 8 mm per stud minus 0.2 mm, 3.2 mm per plate, 1.7 mm studs,
// plus 0.12 mm of raised logo on the studs (the obj_lod set has no logo).
// File names say the part: brick_2x4, plate_1x6, tile_2x2, slope_2x3, brick_tall_1x2.
#include "scene/Obj.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

static bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

int main() {
    int failures = 0, parts = 0;
    for (const char* dir : {"art/bricks/export/obj", "art/bricks/export/obj_lod"}) {
        const bool logo = std::string(dir).find("_lod") == std::string::npos;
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
    std::printf("%d brick parts checked, %d failures\n", parts, failures);
    return failures ? 1 : 0;
}
