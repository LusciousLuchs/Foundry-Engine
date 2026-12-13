#include "core/Jobs.hpp"
#include "TaskScheduler.h"
#include <algorithm>
#include <thread>

namespace foundry::jobs {

struct JobState : enki::ITaskSet {
    std::function<void(uint32_t, uint32_t, uint32_t)> fn;
    void ExecuteRange(enki::TaskSetPartition r, uint32_t thread) override { fn(r.start, r.end, thread); }
};

bool Job::done() const { return !s_ || s_->GetIsComplete(); }

JobSystem::JobSystem(int workers) : ts_(std::make_unique<enki::TaskScheduler>()) {
    enki::TaskSchedulerConfig cfg;
    cfg.numTaskThreadsToCreate = workers < 0 ? std::max(1u, std::thread::hardware_concurrency()) - 1 : uint32_t(workers);
    ts_->Initialize(cfg);
}

JobSystem::~JobSystem() {
    ts_->WaitforAllAndShutdown();
}

uint32_t JobSystem::threadCount() const { return ts_->GetNumTaskThreads(); }
uint32_t JobSystem::currentThread() const { return ts_->GetThreadNum(); }

void JobSystem::prune() {   // mu_ held
    inflight_.erase(std::remove_if(inflight_.begin(), inflight_.end(), [](const auto& s) { return s->GetIsComplete(); }), inflight_.end());
}

Job JobSystem::parallel(uint32_t count, uint32_t minRange, std::function<void(uint32_t, uint32_t, uint32_t)> fn) {
    auto s = std::make_shared<JobState>();
    s->fn = std::move(fn);
    s->m_SetSize = std::max(1u, count);
    s->m_MinRange = std::max(1u, minRange);
    if (count == 0) s->fn = [](uint32_t, uint32_t, uint32_t) {};
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (inflight_.size() > 256) prune();
        inflight_.push_back(s);
    }
    ts_->AddTaskSetToPipe(s.get());
    return Job(s);
}

Job JobSystem::run(std::function<void()> fn) {
    return parallel(1, 1, [f = std::move(fn)](uint32_t, uint32_t, uint32_t) { f(); });
}

void JobSystem::parallelFor(uint32_t count, uint32_t minRange, const std::function<void(uint32_t, uint32_t, uint32_t)>& fn) {
    if (count == 0) return;
    wait(parallel(count, minRange, fn));
}

void JobSystem::wait(const Job& job) {
    if (job.s_) ts_->WaitforTask(job.s_.get());
}

void JobSystem::waitAll() {
    std::vector<std::shared_ptr<JobState>> all;
    for (;;) {   // jobs may submit more jobs while we wait
        {
            std::lock_guard<std::mutex> lock(mu_);
            prune();
            if (inflight_.empty()) return;
            all = inflight_;
        }
        for (auto& s : all) ts_->WaitforTask(s.get());
    }
}

void JobSystem::postToMain(std::function<void()> fn) {
    std::lock_guard<std::mutex> lock(mu_);
    mainQueue_.push_back(std::move(fn));
}

size_t JobSystem::runMainQueue(size_t maxItems) {
    std::vector<std::function<void()>> items;
    {
        std::lock_guard<std::mutex> lock(mu_);
        size_t n = std::min(maxItems, mainQueue_.size());
        items.assign(std::make_move_iterator(mainQueue_.begin()), std::make_move_iterator(mainQueue_.begin() + ptrdiff_t(n)));
        mainQueue_.erase(mainQueue_.begin(), mainQueue_.begin() + ptrdiff_t(n));
    }
    for (auto& f : items) f();
    return items.size();
}

size_t JobSystem::mainQueueSize() const {
    std::lock_guard<std::mutex> lock(mu_);
    return mainQueue_.size();
}

} // namespace foundry::jobs
