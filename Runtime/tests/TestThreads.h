#pragma once
// #251: the game's threads for the native tests (docs/design/thread-provider.md). Form B: TestWorkerThreads starts
// std::threads that run WorkerThreads::workerMain. Form A: SpawnParallelFor is a parallel-for that starts its own
// std::threads on every call and records how many ran at once.
#include "liberafx/platform/LbThreads.h"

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

private:
    std::unique_ptr<WorkerThreads> workers_;
    std::vector<std::thread> threads_;
};

struct SpawnParallelFor final {
    std::uint32_t lanes = 2;
    std::atomic<std::uint32_t> calls{0}, peak{0}, running{0};
    static void run(void* user, std::uint32_t count, ParallelTask task, void* context) noexcept
    {
        auto& self = *static_cast<SpawnParallelFor*>(user);
        self.calls.fetch_add(1);
        auto next = std::atomic<std::uint32_t>{0};
        const auto body = [&] {
            const auto now = self.running.fetch_add(1) + 1;
            auto seen = self.peak.load();
            while (seen < now && !self.peak.compare_exchange_weak(seen, now)) {}
            for (auto index = next.fetch_add(1); index < count; index = next.fetch_add(1)) task(context, index);
            self.running.fetch_sub(1);
        };
        auto helpers = std::vector<std::thread>{};
        try
        {
            for (auto helper = 1u; helper < std::min(self.lanes, count); ++helper) helpers.emplace_back(body);
        }
        catch (...)
        {
        }
        body();
        for (auto& thread : helpers) thread.join();
    }
    auto threads() -> Threads { return {lanes, &SpawnParallelFor::run, this}; }
};
} // namespace liberafx::test_threads
