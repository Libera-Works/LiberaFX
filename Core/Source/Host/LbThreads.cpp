// #251 (docs/design/thread-provider.md): the game's threads (LbThreads.h).
#include "liberafx/engine/Host/LbThreads.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <new>
#include <vector>

namespace liberafx {

void parallelFor(const Threads& threads, std::uint32_t count, ParallelTask task, void* context) noexcept
{
    if (count == 0 || task == nullptr) return;
    if (count == 1 || !threads.parallel())
    {
        for (auto index = 0u; index < count; ++index) task(context, index);
        return;
    }
    threads.parallelFor(threads.user, count, task, context);
}

bool runInBackground(const Threads& threads, ParallelTask task, void* context) noexcept
{
    return task != nullptr && threads.background != nullptr && threads.background(threads.backgroundUser, task, context);
}

struct WorkerThreads::Impl final {
    struct Batch final {
        ParallelTask task = nullptr;
        void* context = nullptr;
        std::uint32_t count = 0;
        std::atomic<std::uint32_t> next{0};
        std::uint32_t joined = 0; // workers inside drain (under mutex)
        void drain() noexcept
        {
            for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < count;
                 index = next.fetch_add(1, std::memory_order_relaxed))
                task(context, index);
        }
    };
    std::uint32_t workers = 0;
    std::mutex mutex, caller;
    std::condition_variable wake, done;
    std::vector<std::uint8_t> entered;
    struct Job final {
        ParallelTask task = nullptr;
        void* context = nullptr;
    };
    std::deque<Job> jobs; // #259: background jobs, run by an idle worker

    Batch* current = nullptr;
    std::uint64_t generation = 0;
    std::uint32_t inside = 0;
    bool stopping = false;

    // Taken only while a worker is inside workerMain and before stop(): a queued job always runs.
    static bool queue(void* user, ParallelTask task, void* context) noexcept
    {
        auto& self = *static_cast<Impl*>(user);
        {
            auto lock = std::lock_guard<std::mutex>(self.mutex);
            if (self.stopping || self.inside == 0) return false;
            try { self.jobs.push_back({task, context}); }
            catch (...) { return false; }
        }
        self.wake.notify_one();
        return true;
    }

    static void run(void* user, std::uint32_t count, ParallelTask task, void* context) noexcept
    {
        auto& self = *static_cast<Impl*>(user);
        // One batch at a time: a second caller (another world advancing on another thread) runs serially.
        auto callerLock = std::unique_lock<std::mutex>(self.caller, std::try_to_lock);
        auto batch = Batch{};
        batch.task = task;
        batch.context = context;
        batch.count = count;
        auto published = false;
        if (callerLock.owns_lock())
        {
            auto lock = std::lock_guard<std::mutex>(self.mutex);
            if (!self.stopping && self.inside != 0)
            {
                self.current = &batch;
                ++self.generation;
                published = true;
            }
        }
        if (published) self.wake.notify_all();
        batch.drain();
        if (!published) return;
        auto lock = std::unique_lock<std::mutex>(self.mutex);
        self.current = nullptr; // late workers no longer join
        self.done.wait(lock, [&] { return batch.joined == 0; });
    }
};

WorkerThreads::WorkerThreads(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

WorkerThreads::~WorkerThreads()
{
    stop();
    auto lock = std::unique_lock<std::mutex>(impl_->mutex);
    impl_->done.wait(lock, [&] { return impl_->inside == 0; });
}

Result WorkerThreads::create(std::uint32_t workers, std::unique_ptr<WorkerThreads>& out) noexcept
{
    out.reset();
    if (workers == 0 || workers >= kLbMaxThreadLanes) return Result::InvalidArgument;
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->workers = workers;
        impl->entered.assign(workers, 0);
        out.reset(new WorkerThreads(std::move(impl)));
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

Result WorkerThreads::workerMain(std::uint32_t index) noexcept
{
    auto& self = *impl_;
    auto lock = std::unique_lock<std::mutex>(self.mutex);
    if (index >= self.workers || self.entered[index] != 0) return Result::InvalidArgument;
    self.entered[index] = 1;
    ++self.inside;
    auto seen = self.generation;
    for (;;)
    {
        self.wake.wait(lock, [&] {
            return self.stopping || (self.current != nullptr && self.generation != seen) || !self.jobs.empty();
        });
        if (self.stopping) break;
        // A frame's batch first; a background job only when there is none to join.
        if (self.current == nullptr || self.generation == seen)
        {
            const auto job = self.jobs.front();
            self.jobs.pop_front();
            lock.unlock();
            job.task(job.context, 0);
            lock.lock();
            continue;
        }
        seen = self.generation;
        auto* batch = self.current;
        ++batch->joined;
        lock.unlock();
        batch->drain();
        lock.lock();
        if (--batch->joined == 0) self.done.notify_all();
    }
    --self.inside;
    self.done.notify_all();
    return Result::Ok;
}

void WorkerThreads::stop() noexcept
{
    auto left = std::deque<Impl::Job>{};
    {
        auto lock = std::lock_guard<std::mutex>(impl_->mutex);
        impl_->stopping = true;
        left.swap(impl_->jobs);
    }
    impl_->wake.notify_all();
    for (const auto& job : left) job.task(job.context, 0); // queued jobs still run once
}

bool WorkerThreads::busy() const noexcept
{
    auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return impl_->inside != 0;
}

Threads WorkerThreads::threads() noexcept
{
    return {impl_->workers + 1, &Impl::run, impl_.get(), &Impl::queue, impl_.get()};
}

std::uint32_t WorkerThreads::workers() const noexcept { return impl_->workers; }

} // namespace liberafx
