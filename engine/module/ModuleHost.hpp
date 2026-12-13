#pragma once
// Loads Foundry modules (shared libraries) and gives them the host API. Pure C++ + the platform loader, so it is
// testable natively; the editor and games own one ModuleHost.
#include "module/ModuleApi.h"
#include "scene/Scene.hpp"
#include "scene/ScenePhysics.hpp"
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace foundry::module {

struct HostContext {
    scene::Scene* scene = nullptr;
    scene::ScenePhysics* physics = nullptr;
    float playerPos[3] = {0, 0, 0};
    bool playerMoved = false;      // set when a module called player_set; the host applies it and clears the flag
    std::function<void(const std::string&)> log;
};

class ModuleHost {
public:
    ModuleHost();
    ~ModuleHost();
    ModuleHost(const ModuleHost&) = delete;
    ModuleHost& operator=(const ModuleHost&) = delete;

    HostContext ctx;
    // Loads one library (a private copy is loaded so the original can be rebuilt/overwritten while running).
    bool load(const std::string& path, std::string& error);
    // Loads every *.dll / *.so in a directory; returns how many loaded. Errors are reported through ctx.log.
    int loadDirectory(const std::string& dir);
    // Reloads modules whose file changed on disk (their state is recreated). Returns names reloaded.
    std::vector<std::string> reloadChanged();
    void unloadAll();

    void update(float dt);
    void event(const char* type, const char* a, const char* b);
    // Console commands registered by modules. Returns false if no module registered `name`.
    bool runCommand(const std::string& line, std::string& output);
    std::vector<std::string> commandHelp() const;
    std::vector<std::string> moduleNames() const;
    int moduleCount() const { return int(mods_.size()); }
    float time = 0;                // seconds since reset()
    void reset() { time = 0; }
    // module lifecycle for play sessions: calls init-time state again so each play starts fresh
    void restart();

    struct Command { std::string help; FoundryCommandFn fn; void* user; std::string module; };

private:
    struct Loaded {
        std::string path, copyPath, name;
        void* handle = nullptr;
        const FoundryModule* mod = nullptr;
        void* state = nullptr;
        long long stamp = 0;
    };
    bool instantiate(Loaded& m, std::string& error);
    void teardown(Loaded& m);
    FoundryApi api_{};
    std::vector<Loaded> mods_;
    std::map<std::string, Command> commands_;
    std::string currentModule_;
    std::string lastOutput_;
    int copyCounter_ = 0;
    friend struct HostApi;
};

} // namespace foundry::module
