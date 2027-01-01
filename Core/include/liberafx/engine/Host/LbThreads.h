#pragma once
// #251 (docs/design/thread-provider.md): LIBERA FX never creates simulation threads. The game hands it either one
// parallel-for function (form A) or threads of its own that run WorkerThreads::workerMain (form B).
#include "liberafx/Numbers.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <cstdint>
#include <memory>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

using ParallelTask = void (*)(void* context, std::uint32_t index) noexcept;
// Runs task(context, i) once for every i in [0, count) on any threads, and returns when all have run.
using ParallelForFunction = void (*)(void* user, std::uint32_t count, ParallelTask task, void* context) noexcept;

// #259: runs task(context, 0) exactly once on another thread, later (fire and forget). Returns false when it did not
// take the job (it never runs then); Core then does that work on the calling thread.
using BackgroundFunction = bool (*)(void* user, ParallelTask task, void* context) noexcept;

inline constexpr std::uint32_t kLbMaxThreadLanes = LIBERA_MAX_WORKER_THREADS + 1;

struct Threads final {
    // Threads the parallel-for may run at once, the caller included. 1 = serial.
    std::uint32_t lanes = 1;
    ParallelForFunction parallelFor = nullptr;
    void* user = nullptr;
    // #259, optional: work that must not hold up a frame (the prepared-host pool's growth and freeing). Unset, that
    // work runs on the thread that asks for it.
    BackgroundFunction background = nullptr;
    void* backgroundUser = nullptr;
    bool parallel() const noexcept { return parallelFor != nullptr && lanes > 1; }
};

// Runs the tasks through threads.parallelFor, or on the calling thread when it is not set (or count is 1).
LIBERA_RUNTIME_CORE_API void parallelFor(const Threads& threads, std::uint32_t count, ParallelTask task,
                                         void* context) noexcept;

// Hands task(context, 0) to threads.background; false when unset or refused (the caller then runs it itself).
LIBERA_RUNTIME_CORE_API bool runInBackground(const Threads& threads, ParallelTask task, void* context) noexcept;

// Form B: the engine starts `workers` threads of its own; each calls workerMain(index) once, which blocks and runs
// LIBERA FX work until stop(). threads() is the parallel-for over them (the caller helps, so lanes = workers + 1).
// A batch waits only for the workers that joined it: a worker that is not running yet never stalls a frame.
// threads().background queues jobs that an idle worker runs (#259); stop() runs the jobs still queued.
class LIBERA_RUNTIME_CORE_API WorkerThreads final {
public:
    static Result create(std::uint32_t workers, std::unique_ptr<WorkerThreads>& out) noexcept;
    ~WorkerThreads();
    WorkerThreads(const WorkerThreads&) = delete;
    WorkerThreads& operator=(const WorkerThreads&) = delete;
    // index in [0, workers); one thread per index. Returns after stop() (at once if already stopped, or for a
    // repeated or out-of-range index: InvalidArgument).
    Result workerMain(std::uint32_t index) noexcept;
    // Wakes every worker so workerMain returns; later batches run on the caller. Safe to call more than once.
    void stop() noexcept;
    // True while a worker is inside workerMain.
    bool busy() const noexcept;
    Threads threads() noexcept;
    std::uint32_t workers() const noexcept;

    struct Impl;

private:
    explicit WorkerThreads(std::unique_ptr<Impl>) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace liberafx
