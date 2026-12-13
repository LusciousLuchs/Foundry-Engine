#include "module/ModuleHost.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
using namespace foundry::module;
using namespace foundry::scene;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main(int argc, char** argv) {
    std::string lib = argc > 1 ? argv[1] : "spinner_module.dll";
    Scene s;
    s.exec("cube coin pos=0,1,0 prop.spin=90");
    s.exec("cube door pos=5,1,0");
    s.exec("trigger plate pos=2,0.5,0 prop.action=hide prop.target=door");
    s.exec("trigger warp pos=9,0.5,0 prop.action=teleport prop.to=1,2,3");
    ScenePhysics sim; sim.build(s);
    ModuleHost host; host.ctx.scene = &s; host.ctx.physics = &sim;
    std::string logs; host.ctx.log = [&](const std::string& m) { logs += m + "\n"; };

    std::string err;
    CHECK(!host.load("/nonexistent/none.dll", err) && !err.empty());
    CHECK(host.load(lib, err));
    if (failures) { std::printf("load error: %s\n", err.c_str()); return 1; }
    CHECK(host.moduleCount() == 1 && host.moduleNames()[0] == "spinner" && logs.find("spinner ready") != std::string::npos);

    for (int i = 0; i < 60; ++i) host.update(1.0f / 60.0f);
    CHECK(std::fabs(s.find("coin")->rot.y - 90.0f) < 0.5f);                  // 90 deg/s for one second

    std::string out;
    CHECK(host.runCommand("spin 180", out) && out.find("spin set to") != std::string::npos);
    CHECK(!host.runCommand("nothing here", out));
    host.update(1.0f); CHECK(std::fabs(s.find("coin")->rot.y - 270.0f) < 0.5f);   // property was changed by the command

    host.event("trigger_enter", "plate", "player");
    CHECK(!s.find("door")->visible);
    host.ctx.playerMoved = false; host.event("trigger_enter", "warp", "player");
    CHECK(host.ctx.playerMoved && std::fabs(host.ctx.playerPos[1] - 2) < 1e-4f && std::fabs(host.ctx.playerPos[2] - 3) < 1e-4f);

    host.restart();   // fresh state, command re-registered
    CHECK(host.runCommand("spin 10", out));

    // hot reload: touching the file reloads it (state recreated)
    namespace fs = std::filesystem;
    fs::path copy = fs::path(lib).parent_path() / ("reload_copy" + fs::path(lib).extension().string());
    std::error_code ec; fs::copy_file(lib, copy, fs::copy_options::overwrite_existing, ec);
    ModuleHost h2; h2.ctx.scene = &s; std::string logs2; h2.ctx.log = [&](const std::string& m) { logs2 += m + "\n"; };
    CHECK(h2.load(copy.string(), err));
    CHECK(h2.reloadChanged().empty());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    { std::ofstream f(copy, std::ios::binary | std::ios::app); f << "x"; }   // "rebuilt": content changes
    auto r = h2.reloadChanged();
    CHECK(r.size() == 1 && r[0] == "spinner" && h2.moduleCount() == 1);
    if (r.empty()) std::printf("h2 logs: %s\n", logs2.c_str());
    h2.unloadAll(); fs::remove(copy, ec);

    // a file that is not a module is rejected with a message, and does not poison the host
    { std::ofstream f("not_a_module.dll"); f << "hello"; }
    CHECK(!host.load("not_a_module.dll", err) && !err.empty());
    fs::remove("not_a_module.dll", ec);
    CHECK(host.moduleCount() == 1);

    std::printf(failures ? "%d failure(s)\n" : "module tests passed\n", failures);
    return failures;
}
