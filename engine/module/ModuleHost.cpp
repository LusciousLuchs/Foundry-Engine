#include "module/ModuleHost.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#define NOUSER
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace foundry::module {
namespace fs = std::filesystem;

namespace {
void* openLib(const std::string& p, std::string& err) {
#ifdef _WIN32
    void* h = (void*)LoadLibraryA(p.c_str());
    if (!h) err = "LoadLibrary failed (error " + std::to_string(GetLastError()) + ")";
    return h;
#else
    void* h = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) err = dlerror();
    return h;
#endif
}
void* symbol(void* h, const char* n) {
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)h, n);
#else
    return dlsym(h, n);
#endif
}
void closeLib(void* h) {
#ifdef _WIN32
    FreeLibrary((HMODULE)h);
#else
    dlclose(h);
#endif
}
long long stampOf(const std::string& p) {   // modification time mixed with size (some file systems have coarse timestamps)
    std::error_code ec; auto t = fs::last_write_time(p, ec); if (ec) return 0;
    auto sz = fs::file_size(p, ec);
    return (long long)t.time_since_epoch().count() * 1000003LL + (long long)sz + 1;
}
bool isLibrary(const fs::path& p) { std::string e = p.extension().string(); return e == ".dll" || e == ".so"; }
} // namespace

// The C API implementation. `host` is the ModuleHost.
struct HostApi {
    static ModuleHost* H(void* h) { return static_cast<ModuleHost*>(h); }
    static scene::Scene* S(void* h) { return H(h)->ctx.scene; }
    static scene::Entity* E(void* h, int i) { auto* s = S(h); return s && i >= 0 && size_t(i) < s->entities.size() ? &s->entities[size_t(i)] : nullptr; }
    static void log(void* h, const char* m) { if (H(h)->ctx.log) H(h)->ctx.log(std::string("[") + H(h)->currentModule_ + "] " + m); }
    static float time(void* h) { return H(h)->time; }
    static int count(void* h) { return S(h) ? int(S(h)->entities.size()) : 0; }
    static int find(void* h, const char* n) { return S(h) && n ? S(h)->indexOf(n) : -1; }
    static const char* name(void* h, int i) { auto* e = E(h, i); return e ? e->name.c_str() : nullptr; }
    static const char* kind(void* h, int i) { auto* e = E(h, i); return e ? scene::kindName(e->kind) : nullptr; }
    static void get(void* h, int i, float* p, float* r, float* s) {
        auto* e = E(h, i); if (!e) return;
        if (p) { p[0] = e->pos.x; p[1] = e->pos.y; p[2] = e->pos.z; }
        if (r) { r[0] = e->rot.x; r[1] = e->rot.y; r[2] = e->rot.z; }
        if (s) { s[0] = e->scale.x; s[1] = e->scale.y; s[2] = e->scale.z; }
    }
    static void set(void* h, int i, const float* p, const float* r, const float* s) {
        auto* e = E(h, i); if (!e) return;
        if (p) e->pos = {p[0], p[1], p[2]};
        if (r) e->rot = {r[0], r[1], r[2]};
        if (s) e->scale = {s[0], s[1], s[2]};
        if (auto* ph = H(h)->ctx.physics) if (ph->bodyOf(i) >= 0) ph->setEntityTransform(i, e->pos, e->rot);
    }
    static const char* prop(void* h, int i, const char* n) { auto* e = E(h, i); if (!e || !n) return nullptr; auto it = e->props.find(n); return it == e->props.end() ? nullptr : it->second.c_str(); }
    static int exec(void* h, const char* cmd, char* out, int cap) {
        auto* s = S(h); if (!s || !cmd) return 0;
        scene::Result r = s->exec(cmd);
        if (out && cap > 0) { std::strncpy(out, r.message.c_str(), size_t(cap) - 1); out[cap - 1] = 0; }
        return r.ok ? 1 : 0;
    }
    static void impulse(void* h, int i, float x, float y, float z) { if (auto* p = H(h)->ctx.physics) p->world.applyImpulse(p->bodyOf(i), {x, y, z}); }
    static void velocity(void* h, int i, float x, float y, float z) { if (auto* p = H(h)->ctx.physics) if (auto* b = p->world.get(p->bodyOf(i))) { b->velocity = {x, y, z}; p->world.wake(b->id); } }
    static int raycast(void* h, const float* o, const float* d, float md, int* ent, float* t) {
        auto* p = H(h)->ctx.physics; if (!p) return 0;
        int e; float tt;
        if (!p->raycast({o[0], o[1], o[2]}, {d[0], d[1], d[2]}, md, e, tt)) return 0;
        if (ent) *ent = e;
        if (t) *t = tt;
        return 1;
    }
    static void playerGet(void* h, float* p) { auto& c = H(h)->ctx; p[0] = c.playerPos[0]; p[1] = c.playerPos[1]; p[2] = c.playerPos[2]; }
    static void playerSet(void* h, const float* p) { auto& c = H(h)->ctx; c.playerPos[0] = p[0]; c.playerPos[1] = p[1]; c.playerPos[2] = p[2]; c.playerMoved = true; }
    static void reg(void* h, const char* n, const char* help, FoundryCommandFn fn, void* user) {
        if (!n || !fn) return;
        H(h)->commands_[n] = {help ? help : "", fn, user, H(h)->currentModule_};
    }
    // Used by command handlers to return text.
};

ModuleHost::ModuleHost() {
    api_.version = FOUNDRY_API_VERSION; api_.size = sizeof(FoundryApi); api_.host = this;
    api_.log = HostApi::log; api_.time = HostApi::time;
    api_.entity_count = HostApi::count; api_.entity_find = HostApi::find; api_.entity_name = HostApi::name; api_.entity_kind = HostApi::kind;
    api_.entity_get = HostApi::get; api_.entity_set = HostApi::set; api_.entity_prop = HostApi::prop; api_.scene_exec = HostApi::exec;
    api_.apply_impulse = HostApi::impulse; api_.set_velocity = HostApi::velocity; api_.raycast = HostApi::raycast;
    api_.player_get = HostApi::playerGet; api_.player_set = HostApi::playerSet; api_.register_command = HostApi::reg;
}
ModuleHost::~ModuleHost() { unloadAll(); }

bool ModuleHost::instantiate(Loaded& m, std::string& error) {
    auto entry = reinterpret_cast<FoundryModuleEntryFn>(symbol(m.handle, "foundry_module_entry"));
    if (!entry) { error = "no foundry_module_entry export"; return false; }
    m.mod = entry();
    if (!m.mod || m.mod->api_version != FOUNDRY_API_VERSION) { error = "built for a different Foundry module API version"; m.mod = nullptr; return false; }
    m.name = m.mod->name ? m.mod->name : fs::path(m.path).stem().string();
    currentModule_ = m.name;
    if (m.mod->init && m.mod->init(&api_, &m.state) != 0) { error = "init() failed"; m.mod = nullptr; return false; }
    return true;
}

void ModuleHost::teardown(Loaded& m) {
    currentModule_ = m.name;
    if (m.mod && m.mod->shutdown && m.state) m.mod->shutdown(m.state);
    for (auto it = commands_.begin(); it != commands_.end();) { if (it->second.module == m.name) it = commands_.erase(it); else ++it; }
    m.state = nullptr; m.mod = nullptr;
}

bool ModuleHost::load(const std::string& path, std::string& error) {
    std::error_code ec;
    if (!fs::exists(path, ec)) { error = "no such file: " + path; return false; }
    Loaded m; m.path = path; m.stamp = stampOf(path);
    // load a private copy so the original stays writable (Windows locks loaded DLLs)
    fs::path tmp = fs::temp_directory_path(ec) / ("foundry_mod_" + std::to_string(reinterpret_cast<uintptr_t>(this) & 0xFFFFFF) + "_" + std::to_string(++copyCounter_) + fs::path(path).extension().string());
    fs::copy_file(path, tmp, fs::copy_options::overwrite_existing, ec);
    m.copyPath = ec ? path : tmp.string();
    std::string e;
    m.handle = openLib(m.copyPath, e);
    if (!m.handle) { error = fs::path(path).filename().string() + ": " + e; return false; }
    if (!instantiate(m, e)) { error = fs::path(path).filename().string() + ": " + e; closeLib(m.handle); return false; }
    mods_.push_back(m);
    if (ctx.log) ctx.log("module loaded: " + m.name);
    return true;
}

int ModuleHost::loadDirectory(const std::string& dir) {
    std::error_code ec; int n = 0;
    if (!fs::is_directory(dir, ec)) return 0;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir, ec)) if (e.is_regular_file() && isLibrary(e.path())) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) { std::string err; if (load(f.string(), err)) ++n; else if (ctx.log) ctx.log("module error: " + err); }
    return n;
}

std::vector<std::string> ModuleHost::reloadChanged() {
    std::vector<std::string> done;
    for (size_t i = 0; i < mods_.size(); ++i) {
        long long s = stampOf(mods_[i].path);
        if (s == 0 || s == mods_[i].stamp) continue;
        std::string path = mods_[i].path, name = mods_[i].name;
        teardown(mods_[i]); closeLib(mods_[i].handle);
        std::error_code ec; if (mods_[i].copyPath != path) fs::remove(mods_[i].copyPath, ec);
        mods_.erase(mods_.begin() + long(i)); --i;
        std::string err;
        if (load(path, err)) done.push_back(name); else if (ctx.log) ctx.log("module reload failed: " + err);
    }
    return done;
}

void ModuleHost::unloadAll() {
    for (auto& m : mods_) {
        teardown(m); closeLib(m.handle);
        std::error_code ec; if (m.copyPath != m.path) fs::remove(m.copyPath, ec);
    }
    mods_.clear(); commands_.clear();
}

void ModuleHost::restart() {   // fresh state for a new play session
    for (auto& m : mods_) {
        teardown(m);
        std::string e; instantiate(m, e);
        if (!e.empty() && ctx.log) ctx.log("module restart failed: " + e);
    }
    time = 0;
}

void ModuleHost::update(float dt) {
    time += dt;
    for (auto& m : mods_) if (m.mod && m.mod->update && m.state) { currentModule_ = m.name; m.mod->update(m.state, dt); }
}
void ModuleHost::event(const char* type, const char* a, const char* b) {
    for (auto& m : mods_) if (m.mod && m.mod->on_event && m.state) { currentModule_ = m.name; m.mod->on_event(m.state, type, a ? a : "", b ? b : ""); }
}

bool ModuleHost::runCommand(const std::string& line, std::string& output) {
    size_t sp = line.find(' ');
    std::string name = line.substr(0, sp), args = sp == std::string::npos ? "" : line.substr(sp + 1);
    auto it = commands_.find(name);
    if (it == commands_.end()) return false;
    lastOutput_.clear(); currentModule_ = it->second.module;
    auto prev = ctx.log;
    ctx.log = [&](const std::string& m) { lastOutput_ += (lastOutput_.empty() ? "" : "\n") + m; };
    it->second.fn(it->second.user, args.c_str(), this);
    ctx.log = prev;
    output = lastOutput_;
    return true;
}
std::vector<std::string> ModuleHost::commandHelp() const { std::vector<std::string> v; for (auto& kv : commands_) v.push_back(kv.first + " - " + kv.second.help + " [" + kv.second.module + "]"); return v; }
std::vector<std::string> ModuleHost::moduleNames() const { std::vector<std::string> v; for (auto& m : mods_) v.push_back(m.name); return v; }

} // namespace foundry::module
