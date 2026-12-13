/* Foundry module ABI (C, so any compiler/toolchain can build a module).
 *
 * A module is a shared library (.dll on Windows) that exports ONE symbol:
 *
 *     const FoundryModule* foundry_module_entry(void);
 *
 * The editor/game loads every module in a `modules/` folder, calls init() with the host API, update() every frame
 * while playing, on_event() for gameplay events, and shutdown(). Modules are reloaded when the file changes, so you
 * can rebuild while the editor is open. Prefer the C++ wrapper in foundry_module.hpp.
 *
 * ABI rules: the structs only grow at the end; check api->size before using a newer field.
 */
#ifndef FOUNDRY_MODULE_API_H
#define FOUNDRY_MODULE_API_H
#include <stdint.h>

#ifdef _WIN32
#define FOUNDRY_EXPORT __declspec(dllexport)
#else
#define FOUNDRY_EXPORT __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif

#define FOUNDRY_API_VERSION 1

typedef void (*FoundryCommandFn)(void* user, const char* args, void* host);   /* console command handler */

typedef struct FoundryApi {
    uint32_t version;   /* FOUNDRY_API_VERSION */
    uint32_t size;      /* sizeof(FoundryApi) the host was built with */
    void* host;         /* opaque; pass as the first argument to every call */

    void (*log)(void* host, const char* message);
    float (*time)(void* host);                                         /* seconds since play started */

    /* Scene. Entities are addressed by index (stable while playing) or looked up by name. */
    int (*entity_count)(void* host);
    int (*entity_find)(void* host, const char* name);                  /* -1 if missing */
    const char* (*entity_name)(void* host, int index);
    const char* (*entity_kind)(void* host, int index);                 /* "cube", "light", "trigger", ... */
    void (*entity_get)(void* host, int index, float pos[3], float rot_deg[3], float scale[3]);   /* any may be NULL */
    void (*entity_set)(void* host, int index, const float* pos, const float* rot_deg, const float* scale);   /* NULL = unchanged */
    const char* (*entity_prop)(void* host, int index, const char* name);   /* prop.<name> value, or NULL */
    /* Runs any scene command ("set crate color=255,0,0", "add cube x pos=1,2,3"). Returns 1 on success; the message
       (or error) is copied to out if out_cap > 0. Not undoable and not saved while playing. */
    int (*scene_exec)(void* host, const char* command, char* out, int out_cap);

    /* Physics (valid while playing). */
    void (*apply_impulse)(void* host, int index, float x, float y, float z);
    void (*set_velocity)(void* host, int index, float x, float y, float z);
    int (*raycast)(void* host, const float origin[3], const float dir[3], float max_dist, int* hit_entity, float* hit_t);

    /* Player (the play-test camera/character). */
    void (*player_get)(void* host, float pos[3]);
    void (*player_set)(void* host, const float pos[3]);

    /* Console commands that appear in the editor console. `fn` receives the text after the command name. */
    void (*register_command)(void* host, const char* name, const char* help, FoundryCommandFn fn, void* user);

    /* Reserved for networking access from modules (not implemented yet; always NULL). */
    void* net;          /* NULL when the host has no network session */
} FoundryApi;

typedef struct FoundryModule {
    uint32_t api_version;     /* FOUNDRY_API_VERSION the module was built against */
    const char* name;
    int  (*init)(const FoundryApi* api, void** state);                   /* return 0 on success */
    void (*update)(void* state, float dt);                                 /* each frame while playing (may be NULL) */
    /* type: "play_start", "play_stop", "trigger_enter", "trigger_exit", "collision" ; a/b: entity names or "player" */
    void (*on_event)(void* state, const char* type, const char* a, const char* b);   /* may be NULL */
    void (*shutdown)(void* state);                                         /* may be NULL */
} FoundryModule;

typedef const FoundryModule* (*FoundryModuleEntryFn)(void);

#ifdef __cplusplus
}
#endif
#endif
