#pragma once
// CPU profiling zones.
//
//   void JoltWorld::step(...) { FOUNDRY_ZONE("physics.step"); ... }
//   FOUNDRY_FRAME_MARK();                         // once per frame (Renderer::endFrame does this)
//   foundry::prof::forEach([](const foundry::prof::Site& s) { printf("%s %.2f ms\n", s.name, s.lastMs()); });
//
// Built in: each zone site accumulates time and call counts; FOUNDRY_FRAME_MARK publishes the totals of the frame
// that just ended (lastMs / lastCalls) and keeps a smoothed average (avgMs). Zones may run on any thread (job
// workers add to the same site). Cost: two steady_clock reads and two relaxed atomic adds per zone.
//
// Tracy: configure with -DFOUNDRY_TRACY_DIR=<tracy checkout> (v0.11+) and zones/frames are also sent to the Tracy
// profiler (FOUNDRY_TRACY is defined, TracyClient.cpp is compiled in).
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <vector>
#ifdef FOUNDRY_TRACY
#include <tracy/Tracy.hpp>
#endif

namespace foundry::prof {

struct Site {
    const char* name;
    std::atomic<int64_t> ns{0};
    std::atomic<uint32_t> calls{0};
    double last = 0, avg = 0;   // milliseconds, updated by frameMark
    uint32_t lastN = 0;
    double lastMs() const { return last; }
    double avgMs() const { return avg; }
    uint32_t lastCalls() const { return lastN; }
};

struct Registry {
    std::mutex m;
    std::vector<Site*> sites;
    uint64_t frames = 0;
};
inline Registry& registry() { static Registry r; return r; }

inline Site* registerSite(Site* s) {
    Registry& r = registry();
    std::lock_guard<std::mutex> lock(r.m);
    r.sites.push_back(s);
    return s;
}

class Scope {
public:
    explicit Scope(Site& s) : s_(s), t0_(std::chrono::steady_clock::now()) {}
    ~Scope() {
        s_.ns.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0_).count(), std::memory_order_relaxed);
        s_.calls.fetch_add(1, std::memory_order_relaxed);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
private:
    Site& s_;
    std::chrono::steady_clock::time_point t0_;
};

// Publishes this frame's totals and starts the next frame.
inline void frameMark() {
    Registry& r = registry();
    std::lock_guard<std::mutex> lock(r.m);
    for (Site* s : r.sites) {
        s->last = double(s->ns.exchange(0, std::memory_order_relaxed)) * 1e-6;
        s->lastN = s->calls.exchange(0, std::memory_order_relaxed);
        s->avg = r.frames == 0 ? s->last : s->avg * 0.95 + s->last * 0.05;
    }
    ++r.frames;
}

template <class F>
inline void forEach(F&& f) {
    Registry& r = registry();
    std::lock_guard<std::mutex> lock(r.m);
    for (const Site* s : r.sites) f(*s);
}

} // namespace foundry::prof

#define FOUNDRY_PROF_CAT2(a, b) a##b
#define FOUNDRY_PROF_CAT(a, b) FOUNDRY_PROF_CAT2(a, b)
#define FOUNDRY_ZONE_BUILTIN(name)                                                                                           \
    static ::foundry::prof::Site* FOUNDRY_PROF_CAT(foundry_site_, __LINE__) = ::foundry::prof::registerSite(new ::foundry::prof::Site{name}); \
    ::foundry::prof::Scope FOUNDRY_PROF_CAT(foundry_scope_, __LINE__)(*FOUNDRY_PROF_CAT(foundry_site_, __LINE__))

#ifdef FOUNDRY_TRACY
#define FOUNDRY_ZONE(name) ZoneScopedN(name); FOUNDRY_ZONE_BUILTIN(name)
#define FOUNDRY_FRAME_MARK() do { ::foundry::prof::frameMark(); FrameMark; } while (0)
#else
#define FOUNDRY_ZONE(name) FOUNDRY_ZONE_BUILTIN(name)
#define FOUNDRY_FRAME_MARK() ::foundry::prof::frameMark()
#endif
