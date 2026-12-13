#pragma once
// C++ convenience layer for writing a Foundry module. Include this one header (plus ModuleApi.h next to it):
//
//   #include "foundry_module.hpp"
//   struct Spinner : foundry::Module {
//       void update(float dt) override {
//           for (int i = 0; i < count(); ++i)
//               if (const char* s = prop(i, "spin")) { float r[3]; rotation(i, r); r[1] += float(atof(s)) * dt; setRotation(i, r); }
//       }
//   };
//   FOUNDRY_MODULE("spinner", Spinner)
//
// Build as a shared library and drop it into the `modules/` folder next to the scene or the editor.
#include "ModuleApi.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace foundry {

class Module {
public:
    virtual ~Module() = default;
    virtual void init() {}
    virtual void update(float dt) { (void)dt; }
    virtual void onEvent(const char* type, const char* a, const char* b) { (void)type; (void)a; (void)b; }
    virtual void shutdown() {}

    const FoundryApi* api = nullptr;
    // ---- helpers over the C API
    void log(const std::string& m) const { api->log(api->host, m.c_str()); }
    float time() const { return api->time(api->host); }
    int count() const { return api->entity_count(api->host); }
    int find(const char* name) const { return api->entity_find(api->host, name); }
    const char* name(int i) const { return api->entity_name(api->host, i); }
    const char* kind(int i) const { return api->entity_kind(api->host, i); }
    const char* prop(int i, const char* key) const { return api->entity_prop(api->host, i, key); }
    void position(int i, float p[3]) const { api->entity_get(api->host, i, p, nullptr, nullptr); }
    void rotation(int i, float r[3]) const { api->entity_get(api->host, i, nullptr, r, nullptr); }
    void scale(int i, float s[3]) const { api->entity_get(api->host, i, nullptr, nullptr, s); }
    void setPosition(int i, const float p[3]) const { api->entity_set(api->host, i, p, nullptr, nullptr); }
    void setRotation(int i, const float r[3]) const { api->entity_set(api->host, i, nullptr, r, nullptr); }
    void setScale(int i, const float s[3]) const { api->entity_set(api->host, i, nullptr, nullptr, s); }
    bool exec(const std::string& cmd, std::string* result = nullptr) const {
        char buf[512]; int ok = api->scene_exec(api->host, cmd.c_str(), buf, int(sizeof buf));
        if (result) *result = buf;
        return ok != 0;
    }
    void impulse(int i, float x, float y, float z) const { api->apply_impulse(api->host, i, x, y, z); }
    bool raycast(const float o[3], const float d[3], float maxDist, int& entity, float& t) const { return api->raycast(api->host, o, d, maxDist, &entity, &t) != 0; }
    void playerPosition(float p[3]) const { api->player_get(api->host, p); }
    void setPlayerPosition(const float p[3]) const { api->player_set(api->host, p); }
    void command(const char* name, const char* help, FoundryCommandFn fn) { api->register_command(api->host, name, help, fn, this); }
};

} // namespace foundry

// Defines the exported entry point for a Module subclass. One per library.
#define FOUNDRY_MODULE(NAME, CLASS)                                                                        \
    extern "C" FOUNDRY_EXPORT const FoundryModule* foundry_module_entry(void) {                            \
        static const FoundryModule m = {                                                                   \
            FOUNDRY_API_VERSION, NAME,                                                                     \
            [](const FoundryApi* api, void** state) -> int {                                               \
                if (api->version != FOUNDRY_API_VERSION) return 1;                                         \
                CLASS* c = new CLASS(); c->api = api; *state = c; c->init(); return 0; },                  \
            [](void* s, float dt) { static_cast<CLASS*>(s)->update(dt); },                                 \
            [](void* s, const char* t, const char* a, const char* b) { static_cast<CLASS*>(s)->onEvent(t, a, b); }, \
            [](void* s) { CLASS* c = static_cast<CLASS*>(s); c->shutdown(); delete c; }};                  \
        return &m;                                                                                         \
    }
