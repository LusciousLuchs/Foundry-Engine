#pragma once
// Foundry job system: a thin layer over enkiTS (third_party/enkiTS, zlib licence).
//
//   JobSystem js;                                   // hardware threads - 1 workers (+ the calling thread)
//   Job a = js.run([] { generateChunk(); });        // fire and forget, or keep the handle
//   js.parallelFor(n, 64, [&](uint32_t b, uint32_t e, uint32_t thread) { for (uint32_t i = b; i < e; ++i) ...; });
//   js.wait(a);                                     // the waiting thread helps run other jobs
//   js.postToMain([] { uploadMesh(); });            // from a worker: run later on the main thread
//   js.runMainQueue();                              // main loop, once per frame
//
// `thread` passed to job bodies is in [0, threadCount()) and is stable for the duration of the call: use it to index
// per-thread scratch buffers. Jobs may submit and wait for other jobs.
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace enki { class TaskScheduler; }

namespace foundry::jobs {

struct JobState;
// Shared handle to a submitted job. Dropping it does not cancel the job.
class Job {
public:
    Job() = default;
    bool valid() const { return s_ != nullptr; }
    bool done() const;
private:
    friend class JobSystem;
    explicit Job(std::shared_ptr<JobState> s) : s_(std::move(s)) {}
    std::shared_ptr<JobState> s_;
};

class JobSystem {
public:
    explicit JobSystem(int workerThreads = -1);   // -1 = hardware threads - 1; 0 = everything runs in wait()
    ~JobSystem();                                 // waits for all jobs
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    uint32_t threadCount() const;                 // workers + the creating thread
    uint32_t currentThread() const;               // index of the calling thread (0 = the creating thread)

    Job run(std::function<void()> fn);
    // Splits [0, count) into ranges of at least minRange and runs them in parallel. Returns immediately.
    Job parallel(uint32_t count, uint32_t minRange, std::function<void(uint32_t begin, uint32_t end, uint32_t thread)> fn);
    // parallel() + wait().
    void parallelFor(uint32_t count, uint32_t minRange, const std::function<void(uint32_t begin, uint32_t end, uint32_t thread)>& fn);

    void wait(const Job& job);
    void waitAll();

    // Main-thread queue: post from anywhere, run on the thread that calls runMainQueue().
    void postToMain(std::function<void()> fn);
    size_t runMainQueue(size_t maxItems = SIZE_MAX);   // returns how many ran
    size_t mainQueueSize() const;

private:
    void prune();
    std::unique_ptr<enki::TaskScheduler> ts_;
    mutable std::mutex mu_;
    std::vector<std::shared_ptr<JobState>> inflight_;   // keeps fire-and-forget jobs alive until they finish
    std::vector<std::function<void()>> mainQueue_;
};

} // namespace foundry::jobs
