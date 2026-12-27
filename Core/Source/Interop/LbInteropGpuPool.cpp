// #574 the pools of GPU particles through the C ABI (liberafx/GpuPool.h).
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuPool.h"

#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <vector>

// The map lock guards the lookup of a handle only; the pools themselves are used from one thread at a time.
namespace interop_gpu_pool_detail {
namespace pool = liberafx::gpu_pool;

static_assert(LIBERA_GPU_POOL_NONE == pool::kLbNone);

std::mutex& poolsMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<LiberaGpuPoolsHandle, std::unique_ptr<pool::ParticlePools>>& all()
{
    static std::unordered_map<LiberaGpuPoolsHandle, std::unique_ptr<pool::ParticlePools>> map;
    return map;
}

LiberaGpuPoolsHandle nextPools = 0;

pool::ParticlePools* find(LiberaGpuPoolsHandle handle)
{
    const std::lock_guard lock(poolsMutex());
    const auto found = all().find(handle);
    return found == all().end() ? nullptr : found->second.get();
}

pool::Place place(const LiberaGpuPoolSlot& slot) { return {slot.pool, slot.chunk, slot.slot}; }
} // namespace interop_gpu_pool_detail

using namespace interop_gpu_pool_detail;

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_create(LiberaGpuPoolsHandle* outPools)
{
    if (!outPools) return LIBERA_INVALID_ARGUMENT;
    *outPools = 0;
    try
    {
        auto pools = std::make_unique<pool::ParticlePools>();
        const std::lock_guard lock(poolsMutex());
        const auto handle = ++nextPools;
        all().emplace(handle, std::move(pools));
        *outPools = handle;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_release(LiberaGpuPoolsHandle handle)
{
    const std::lock_guard lock(poolsMutex());
    return all().erase(handle) ? LIBERA_OK : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_take(LiberaGpuPoolsHandle handle, const LiberaGpuPoolProgram* program,
    LiberaGpuPoolSlot* outSlot)
{
    if (!outSlot) return LIBERA_INVALID_ARGUMENT;
    *outSlot = {LIBERA_GPU_POOL_NONE, LIBERA_GPU_POOL_NONE, LIBERA_GPU_POOL_NONE, 0, 0};
    if (!program || program->structSize != sizeof(LiberaGpuPoolProgram) || (program->packetCount != 0 && !program->packets))
        return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < program->packetCount; ++index)
        if (program->packets[index].size != 0 && !program->packets[index].data) return LIBERA_INVALID_ARGUMENT;
    auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    try
    {
        auto packets = std::vector<pool::Packet>{};
        packets.reserve(program->packetCount);
        for (auto index = 0u; index < program->packetCount; ++index)
            packets.push_back({static_cast<const std::uint8_t*>(program->packets[index].data), static_cast<std::size_t>(program->packets[index].size)});
        const auto taken = pools->take({program->capacity, program->customWords, program->registerWords, packets.data(), program->packetCount});
        *outSlot = {taken.place.pool, taken.place.chunk, taken.place.slot, taken.slots, taken.newChunk ? 1u : 0u};
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_drop(LiberaGpuPoolsHandle handle, const LiberaGpuPoolSlot* slot)
{
    if (!slot) return LIBERA_INVALID_ARGUMENT;
    auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    pools->drop({place(*slot), slot->slots, slot->newChunk != 0});
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_give_back(LiberaGpuPoolsHandle handle, const LiberaGpuPoolSlot* slot, double now)
{
    if (!slot) return LIBERA_INVALID_ARGUMENT;
    auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    return pools->release(place(*slot), now) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_trim(LiberaGpuPoolsHandle handle, double now, double hold, const uint32_t** outChunks,
    uint32_t* outCount)
{
    if (!outChunks || !outCount) return LIBERA_INVALID_ARGUMENT;
    *outChunks = nullptr;
    *outCount = 0;
    auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    try
    {
        const auto& freed = pools->trim(now, hold < 0 ? pool::kLbHoldSeconds : hold);
        *outChunks = freed.data();
        *outCount = static_cast<uint32_t>(freed.size());
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_totals(LiberaGpuPoolsHandle handle, LiberaGpuPoolTotals* outTotals)
{
    if (!outTotals || outTotals->structSize != sizeof(LiberaGpuPoolTotals)) return LIBERA_INVALID_ARGUMENT;
    const auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    const auto& totals = pools->totals();
    *outTotals = {sizeof(LiberaGpuPoolTotals), pools->waiting() ? 1u : 0u, totals.pools, totals.chunks, totals.slots, totals.usedSlots,
        totals.bytes, totals.usedBytes, totals.allocations};
    return LIBERA_OK;
}
