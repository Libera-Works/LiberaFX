// #251 (docs/design/thread-provider.md): the game's threads through the C ABI.
#include "LbInteropThreads.h"

#include <mutex>
#include <unordered_map>
#include <vector>

namespace liberafx::interop_detail {
namespace interop_threads_detail {
struct ParallelForAdapter final {
    LiberaParallelFor function = nullptr;
    void* user = nullptr;
};
struct BackgroundAdapter final {
    LiberaRunInBackground function = nullptr;
    void* user = nullptr;
};
// Own lock, not registryMutex: a worker blocks in libera_worker_threads_main for the life of the game, and an effect
// world advance holds registryMutex while the workers run its tasks.
inline std::mutex threadsMutex;
inline std::unordered_map<LiberaWorkerThreadsHandle, std::shared_ptr<WorkerThreads>> workerThreads;
// Worlds and hosts keep raw Threads pointers: an object that was ever bound, and every adapter, stays until the
// library unloads (an engine makes a handful).
inline std::vector<std::shared_ptr<WorkerThreads>> retained;
inline std::vector<std::unique_ptr<ParallelForAdapter>> adapters;
inline std::vector<std::unique_ptr<BackgroundAdapter>> backgroundAdapters;
inline LiberaWorkerThreadsHandle nextWorkerThreads = 1;

inline void runAdapter(void* user, std::uint32_t count, ParallelTask task, void* context) noexcept
{
    const auto& adapter = *static_cast<const ParallelForAdapter*>(user);
    // Core's task and LiberaParallelTask are the same plain C function (two arguments, the C convention).
    adapter.function(adapter.user, count, reinterpret_cast<LiberaParallelTask>(task), context);
}

inline bool runBackground(void* user, ParallelTask task, void* context) noexcept
{
    const auto& adapter = *static_cast<const BackgroundAdapter*>(user);
    return adapter.function(adapter.user, reinterpret_cast<LiberaParallelTask>(task), context) != 0;
}

inline auto find(LiberaWorkerThreadsHandle handle) -> std::shared_ptr<WorkerThreads>
{
    auto lock = std::lock_guard<std::mutex>(threadsMutex);
    const auto found = workerThreads.find(handle);
    return found == workerThreads.end() ? nullptr : found->second;
}
} // namespace interop_threads_detail
using namespace interop_threads_detail;

auto toThreads(std::uint32_t lanes, LiberaParallelFor function, void* user, LiberaWorkerThreadsHandle handle,
               Threads& out) -> LiberaResult
{
    out = {};
    if (handle != 0)
    {
        if (function != nullptr) return LIBERA_INVALID_ARGUMENT;
        auto lock = std::lock_guard<std::mutex>(threadsMutex);
        const auto found = workerThreads.find(handle);
        if (found == workerThreads.end()) return LIBERA_INVALID_HANDLE;
        retained.push_back(found->second);
        out = found->second->threads();
        return LIBERA_OK;
    }
    if (function == nullptr) return LIBERA_OK;
    if (lanes == 0 || lanes > kLbMaxThreadLanes) return LIBERA_INVALID_ARGUMENT;
    auto lock = std::lock_guard<std::mutex>(threadsMutex);
    auto* adapter = static_cast<ParallelForAdapter*>(nullptr);
    for (const auto& existing : adapters)
        if (existing->function == function && existing->user == user) adapter = existing.get();
    if (adapter == nullptr)
    {
        adapters.push_back(std::make_unique<ParallelForAdapter>(ParallelForAdapter{function, user}));
        adapter = adapters.back().get();
    }
    out = {lanes, runAdapter, adapter};
    return LIBERA_OK;
}

auto toThreads(const LiberaThreads* threads, Threads& out) -> LiberaResult
{
    out = {};
    if (threads == nullptr) return LIBERA_OK;
    if (threads->structSize < sizeof(LiberaThreads)) return LIBERA_INVALID_ARGUMENT;
    const auto result = toThreads(threads->lanes, threads->parallelFor, threads->parallelForUser,
                                  threads->workerThreads, out);
    if (result != LIBERA_OK || threads->runInBackground == nullptr) return result;
    if (threads->workerThreads != 0) return LIBERA_INVALID_ARGUMENT; // form B runs background jobs itself
    auto lock = std::lock_guard<std::mutex>(threadsMutex);
    auto* adapter = static_cast<BackgroundAdapter*>(nullptr);
    for (const auto& existing : backgroundAdapters)
        if (existing->function == threads->runInBackground && existing->user == threads->backgroundUser)
            adapter = existing.get();
    if (adapter == nullptr)
    {
        backgroundAdapters.push_back(
            std::make_unique<BackgroundAdapter>(BackgroundAdapter{threads->runInBackground, threads->backgroundUser}));
        adapter = backgroundAdapters.back().get();
    }
    out.background = runBackground;
    out.backgroundUser = adapter;
    return LIBERA_OK;
}
} // namespace liberafx::interop_detail

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_create(uint32_t workers, LiberaWorkerThreadsHandle* outThreads)
{
    if (outThreads == nullptr) return LIBERA_INVALID_ARGUMENT;
    *outThreads = 0;
    try
    {
        auto created = std::unique_ptr<liberafx::WorkerThreads>{};
        const auto result = liberafx::WorkerThreads::create(workers, created);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        auto lock = std::lock_guard<std::mutex>(threadsMutex);
        const auto handle = nextWorkerThreads++;
        workerThreads.emplace(handle, std::shared_ptr<liberafx::WorkerThreads>(std::move(created)));
        *outThreads = handle;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_main(LiberaWorkerThreadsHandle threads, uint32_t index)
{
    const auto found = find(threads);
    if (!found) return LIBERA_INVALID_HANDLE;
    return toLiberaResult(found->workerMain(index));
}

LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_stop(LiberaWorkerThreadsHandle threads)
{
    const auto found = find(threads);
    if (!found) return LIBERA_INVALID_HANDLE;
    found->stop();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_release(LiberaWorkerThreadsHandle threads)
{
    auto lock = std::lock_guard<std::mutex>(threadsMutex);
    const auto found = workerThreads.find(threads);
    if (found == workerThreads.end()) return LIBERA_INVALID_HANDLE;
    if (found->second->busy()) return LIBERA_BUSY;
    found->second->stop();
    workerThreads.erase(found);
    return LIBERA_OK;
}
