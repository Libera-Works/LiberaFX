#pragma once
// #251: the game's threads for the native tests (docs/design/thread-provider.md). Form B: TestWorkerThreads starts
// std::threads that run WorkerThreads::workerMain. Form A: SpawnParallelFor is a parallel-for that starts its own
// fixed set of std::threads and records how many tasks ran at once.
#include "liberafx/engine/Host/LbThreads.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace liberafx::test_threads {
class TestWorkerThreads final {
public:
    explicit TestWorkerThreads(std::uint32_t workers)
    {
        if (workers == 0 || WorkerThreads::create(workers, workers_) != Result::Ok) return;
        for (auto index = 0u; index < workers; ++index)
            threads_.emplace_back([this, index] { (void)workers_->workerMain(index); });
    }
    ~TestWorkerThreads()
    {
        if (!workers_) return;
        workers_->stop();
        for (auto& thread : threads_) thread.join();
    }
    TestWorkerThreads(const TestWorkerThreads&) = delete;
    TestWorkerThreads& operator=(const TestWorkerThreads&) = delete;
    auto threads() -> Threads { return workers_ ? workers_->threads() : Threads{}; }
    // Until at least one worker is inside workerMain (a batch or job started before runs on the caller instead).
    void waitReady() const
    {
        while (workers_ && !workers_->busy()) std::this_thread::yield();
    }

private:
    std::unique_ptr<WorkerThreads> workers_;
    std::vector<std::thread> threads_;
};

// Form A as a game provides it: one parallel-for function. Behind it, threads this helper keeps (started on first
// use, `lanes - 1` of them); it records how many tasks ran at once.
struct SpawnParallelFor final {
    std::uint32_t lanes = 2;
    std::atomic<std::uint32_t> calls{0}, peak{0}, running{0};
    std::unique_ptr<TestWorkerThreads> pool;
    struct Call final {
        SpawnParallelFor* self;
        ParallelTask task;
        void* context;
    };
    static void counted(void* context, std::uint32_t index) noexcept
    {
        auto& call = *static_cast<Call*>(context);
        const auto now = call.self->running.fetch_add(1) + 1;
        auto seen = call.self->peak.load();
        while (seen < now && !call.self->peak.compare_exchange_weak(seen, now)) {}
        call.task(call.context, index);
        call.self->running.fetch_sub(1);
    }
    static void run(void* user, std::uint32_t count, ParallelTask task, void* context) noexcept
    {
        auto& self = *static_cast<SpawnParallelFor*>(user);
        self.calls.fetch_add(1);
        auto call = Call{&self, task, context};
        parallelFor(self.pool ? self.pool->threads() : Threads{}, count, &SpawnParallelFor::counted, &call);
    }
    auto threads() -> Threads
    {
        if (!pool && lanes > 1) pool = std::make_unique<TestWorkerThreads>(lanes - 1);
        return {lanes, &SpawnParallelFor::run, this};
    }
};
} // namespace liberafx::test_threads
