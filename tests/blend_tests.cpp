// .blend import through Blender (engine/scene/BlendImport.hpp).
//   blend_tests <tests/data dir> [<polybrick>/art]
// Without Blender only the path handling and the "Blender missing" error are checked. With Blender (on PATH, in a
// standard install folder, or FOUNDRY_BLENDER): a rigged, animated test file round-trips with its skin and animation,
// the cache is reused and refreshed, and (given Polybrick's art folder) parts imported straight from bricks.blend and
// figures.blend match the .glb files Polybrick exports itself.
#include "scene/Animation.hpp"
#include "scene/BlendImport.hpp"
#include "scene/Gltf.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace foundry::scene;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static double seconds(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}

static bool sameSize(const GltfModel& a, const GltfModel& b, float tol) {
    for (int c = 0; c < 3; ++c)
        if (std::fabs((a.hi[c] - a.lo[c]) - (b.hi[c] - b.lo[c])) > tol) {
            std::printf("  size axis %d: %.4f vs %.4f\n", c, a.hi[c] - a.lo[c], b.hi[c] - b.lo[c]);
            return false;
        }
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: blend_tests <tests/data dir> [<polybrick>/art]\n"); return 2; }
    const fs::path data = argv[1];

    CHECK(isBlendPath("a/b.blend") && isBlendPath("C:\\x\\Bricks.BLEND#brick_2x4") && !isBlendPath("a.glb") && !isBlendPath("a.blend1"));

    // work on a copy so each run starts with an empty cache
    std::error_code ec;
    const fs::path work = fs::temp_directory_path() / "foundry_blend_tests";
    fs::remove_all(work, ec);
    fs::create_directories(work);
    const fs::path blend = work / "skinned.blend";
    fs::copy_file(data / "skinned.blend", blend, ec);
    CHECK(!ec);

    {   // Blender missing and nothing cached: a clear error
        BlendImportOptions o; o.blender = (work / "no_blender_here").string();
        std::string glb, err;
        CHECK(!importBlend(blend.string(), glb, err, o) && err.find("Blender") != std::string::npos);
        std::printf("missing Blender: %s\n", err.c_str());
    }

    const std::string blender = findBlender();
    if (blender.empty()) {
        std::printf("Blender not found: skipping the import checks (set FOUNDRY_BLENDER to run them)\n");
        std::printf(failures ? "%d blend test(s) failed\n" : "blend tests passed\n", failures);
        return failures ? 1 : 0;
    }
    std::printf("Blender: %s\n", blender.c_str());

    // ---- whole file: skin, animation, hidden objects skipped ----
    auto t0 = std::chrono::steady_clock::now();
    GltfModel m; std::string err;
    CHECK(loadGltf(blend.string(), m, err));
    if (!err.empty()) std::printf("  %s\n", err.c_str());
    const double first = seconds(t0);
    std::printf("first import: %.2f s, %zu nodes, %zu skins, %zu animations\n", first, m.nodes.size(), m.skins.size(), m.animations.size());
    CHECK(m.skins.size() == 1 && m.animations.size() == 1);
    CHECK(findNode(m, "Column") >= 0 && findNode(m, "upper") >= 0 && findNode(m, "HiddenHelper") < 0);
    const int bend = findAnimation(m, "bend");
    CHECK(bend >= 0 && std::fabs(m.animations[size_t(bend >= 0 ? bend : 0)].duration - 1.0f) < 0.05f);
    CHECK(std::fabs(m.lo[1]) < 0.05f && std::fabs(m.hi[1] - 4.0f) < 0.05f);   // Blender Z up -> glTF Y up, 4 m tall

    // play the animation to its end: the top of the column swings ~2 m sideways around the knee at y = 2
    const int col = findNode(m, "Column");
    if (col >= 0 && bend >= 0 && m.nodes[size_t(col)].mesh >= 0 && m.nodes[size_t(col)].skin >= 0) {
        const GltfPrimitive& prim = m.meshes[size_t(m.nodes[size_t(col)].mesh)].primitives[0];
        Pose pose = restPose(m);
        sampleAnimation(m, bend, m.animations[size_t(bend)].duration, pose, 1.0f, false);
        computeWorld(m, pose);
        std::vector<float> palette, pos(prim.positions.size()), nrm(prim.normals.size());
        skinMatrices(m, m.nodes[size_t(col)].skin, pose, palette);
        skinPrimitive(prim, palette.data(), pos.data(), nrm.empty() ? nullptr : nrm.data());
        float maxY = -1e9f, maxSide = 0;
        for (size_t i = 0; i < pos.size(); i += 3) { maxY = std::max(maxY, pos[i + 1]); maxSide = std::max(maxSide, std::fabs(pos[i + 2])); }
        std::printf("bent column: top y %.2f, reach %.2f\n", maxY, maxSide);
        CHECK(maxY < 2.6f && maxSide > 1.7f);
    } else CHECK(!"skinned Column node");

    // ---- cache: reused while the .blend is unchanged, refreshed when it changes ----
    t0 = std::chrono::steady_clock::now();
    std::string glb1, glb2;
    CHECK(importBlend(blend.string(), glb1, err));
    const double cached = seconds(t0);
    std::printf("cached import: %.4f s\n", cached);
    CHECK(cached < 0.5 && fs::path(glb1).parent_path().filename() == ".foundry_import");
    fs::last_write_time(blend, fs::last_write_time(blend) + std::chrono::seconds(5));
    t0 = std::chrono::steady_clock::now();
    CHECK(importBlend(blend.string(), glb2, err) && glb2 == glb1);
    CHECK(seconds(t0) > cached * 4);   // Blender ran again

    // ---- one object (and its children) ----
    GltfModel rig;
    CHECK(loadGltf(blend.string() + "#Rig", rig, err) && rig.skins.size() == 1 && findNode(rig, "Column") >= 0 && findNode(rig, "HiddenHelper") < 0);
    GltfModel helper;
    CHECK(loadGltf(blend.string() + "#HiddenHelper", helper, err) && helper.meshes.size() == 1);   // hidden, but asked for by name
    GltfModel missing;
    CHECK(!loadGltf(blend.string() + "#NoSuchThing", missing, err) && err.find("no object or collection") != std::string::npos);
    std::printf("missing part: %s\n", err.c_str());

    // ---- Polybrick: parts straight from the .blend sources match the exported .glb files ----
    if (argc > 2) {
        const fs::path art = argv[2];
        for (const char* part : {"brick_2x4", "brick_1x1", "plate_2x2"}) {
            GltfModel a, b; std::string e1, e2;
            const bool ok = loadGltf((art / "bricks" / "bricks.blend").string() + "#" + part, a, e1) &&
                            loadGltf((art / "bricks" / "export" / "glb" / (std::string(part) + ".glb")).string(), b, e2);
            std::printf("brick %s: %s%s\n", part, ok ? "imported" : "FAILED ", (e1 + e2).c_str());
            CHECK(ok && sameSize(a, b, 0.01f));
        }
        for (const char* fig : {"A_jointed", "C_slim"}) {
            GltfModel a, b; std::string e1, e2;
            const bool ok = loadGltf((art / "figures" / "figures.blend").string() + "#" + fig, a, e1) &&
                            loadGltf((art / "figures" / "export" / (std::string(fig) + ".glb")).string(), b, e2);
            std::printf("figure %s: %zu vs %zu nodes %s%s\n", fig, a.nodes.size(), b.nodes.size(), ok ? "" : "FAILED ", (e1 + e2).c_str());
            CHECK(ok && a.nodes.size() == b.nodes.size() && sameSize(a, b, 0.05f));
        }
    }

    fs::remove_all(work, ec);
    std::printf(failures ? "%d blend test(s) failed\n" : "blend tests passed\n", failures);
    return failures ? 1 : 0;
}
