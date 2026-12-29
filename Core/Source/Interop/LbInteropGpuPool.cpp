// #574 the pools of GPU particles through the C ABI (liberafx/GpuPool.h).
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPool.h"
#include "liberafx/engine/Gpu/LbGpuSpawnClock.h"
#include "liberafx/engine/Gpu/LbGpuStepOrder.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <vector>

// The map lock guards the lookup of a handle only; the pools themselves are used from one thread at a time.
namespace interop_gpu_pool_detail {
namespace pool = liberafx::gpu_pool;

struct Pools
{
    pool::ParticlePools particles;
    liberafx::gpu_batch::StepOrder order;
    std::vector<LiberaGpuStepRun> runs;
};

static_assert(LIBERA_GPU_POOL_NONE == pool::kLbNone);

std::mutex& poolsMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<LiberaGpuPoolsHandle, std::unique_ptr<Pools>>& all()
{
    static std::unordered_map<LiberaGpuPoolsHandle, std::unique_ptr<Pools>> map;
    return map;
}

LiberaGpuPoolsHandle nextPools = 0;

Pools* find(LiberaGpuPoolsHandle handle)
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
        auto pools = std::make_unique<Pools>();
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
    if (!program || program->structSize != sizeof(LiberaGpuPoolProgram) || (program->packetCount != 0 && !program->packets) ||
        !liberafx::gpu::gpuParticleLayoutKnown(program->particleLayout))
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
        const auto taken = pools->particles.take({program->capacity, program->particleLayout, program->customWords, program->registerWords, packets.data(), program->packetCount});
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
    pools->particles.drop({place(*slot), slot->slots, slot->newChunk != 0});
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_give_back(LiberaGpuPoolsHandle handle, const LiberaGpuPoolSlot* slot, double now)
{
    if (!slot) return LIBERA_INVALID_ARGUMENT;
    auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    return pools->particles.release(place(*slot), now) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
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
        const auto& freed = pools->particles.trim(now, hold < 0 ? pool::kLbHoldSeconds : hold);
        *outChunks = freed.data();
        *outCount = static_cast<uint32_t>(freed.size());
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_plan_steps(LiberaGpuPoolsHandle handle, const LiberaGpuStepEntry* entries, uint32_t count,
    const LiberaGpuStepRun** outRuns, uint32_t* outRunCount, const uint32_t** outOrder)
{
    if (!outRuns || !outRunCount || !outOrder) return LIBERA_INVALID_ARGUMENT;
    *outRuns = nullptr;
    *outRunCount = 0;
    *outOrder = nullptr;
    if (count != 0 && !entries) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < count; ++index)
        if (entries[index].fallback >= static_cast<uint32_t>(liberafx::gpu_batch::Fallback::Count)) return LIBERA_INVALID_ARGUMENT;
    auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    try
    {
        pools->order.clear();
        for (auto index = 0u; index < count; ++index)
        {
            const auto& entry = entries[index];
            pools->order.add({entry.system, entry.step != 0, static_cast<liberafx::gpu_batch::Fallback>(entry.fallback),
                {entry.pool, entry.chunk, entry.slot}, {entry.textures[0], entry.textures[1], entry.textures[2], entry.textures[3]}});
        }
        pools->runs.clear();
        for (const auto& run : pools->order.plan()) pools->runs.push_back({run.first, run.count, run.batch ? 1u : 0u});
        *outRuns = pools->runs.data();
        *outRunCount = static_cast<uint32_t>(pools->runs.size());
        *outOrder = pools->order.entries().data();
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_pools_totals(LiberaGpuPoolsHandle handle, LiberaGpuPoolTotals* outTotals)
{
    if (!outTotals || outTotals->structSize != sizeof(LiberaGpuPoolTotals)) return LIBERA_INVALID_ARGUMENT;
    const auto* pools = find(handle);
    if (!pools) return LIBERA_INVALID_HANDLE;
    const auto& totals = pools->particles.totals();
    *outTotals = {sizeof(LiberaGpuPoolTotals), pools->particles.waiting() ? 1u : 0u, totals.pools, totals.chunks, totals.slots, totals.usedSlots,
        totals.bytes, totals.usedBytes, totals.allocations};
    return LIBERA_OK;
}

namespace interop_gpu_pool_detail {
using Clock = liberafx::gpu_spawn::SpawnClock;
using Step = liberafx::gpu_spawn::SpawnStep;
// The record is the clock itself; all zero is one that has not begun.
static_assert(sizeof(Clock) == sizeof(LiberaGpuSpawnClock) && std::is_trivially_copyable_v<Clock>);
static_assert(sizeof(Step) == sizeof(LiberaGpuSpawnStep) && std::is_trivially_copyable_v<Step>);

// Runs `use` on the clock of a record and writes it back.
template <class Use>
LiberaResult withClock(LiberaGpuSpawnClock* record, Use use)
{
    if (!record) return LIBERA_INVALID_ARGUMENT;
    auto clock = Clock{};
    std::memcpy(&clock, record, sizeof clock);
    if (!use(clock)) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(record, &clock, sizeof clock);
    return LIBERA_OK;
}

LiberaGpuSpawnStep record(const Step& step)
{
    return {step.start, step.count, step.bornBefore, step.frame, step.constraintTotal};
}
}

uint32_t LIBERA_INTEROP_CALL libera_gpu_spawn_clock_runs(const LiberaGpuSpawnClock* record, double moved)
{
    auto clock = Clock{};
    if (record) std::memcpy(&clock, record, sizeof clock);
    return clock.runs(moved) ? 1u : 0u;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_add_burst(LiberaGpuSpawnClock* clock, uint32_t count, uint32_t capacity)
{
    return withClock(clock, [&](Clock& births) { births.addBurst(count, capacity); return true; });
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_clear_burst(LiberaGpuSpawnClock* clock)
{
    return withClock(clock, [](Clock& births) { births.clearBurst(); return true; });
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_step(LiberaGpuSpawnClock* clock, uint32_t capacity, double rate, double seconds,
    LiberaGpuSpawnStep* outStep)
{
    if (!outStep) return LIBERA_INVALID_ARGUMENT;
    auto step = Step{};
    const auto result = withClock(clock, [&](Clock& births) { return births.step(capacity, rate, seconds, step); });
    *outStep = record(step);
    return result;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_place(LiberaGpuSpawnClock* clock, uint32_t capacity, uint32_t start, uint32_t count,
    LiberaGpuSpawnStep* outStep)
{
    if (!outStep) return LIBERA_INVALID_ARGUMENT;
    auto step = Step{};
    const auto result = withClock(clock, [&](Clock& births)
    {
        if (capacity == 0 || start > capacity || count > capacity) return false;
        step = births.place(capacity, start, count);
        return true;
    });
    *outStep = record(step);
    return result;
}

LiberaResult LIBERA_INTEROP_CALL libera_gpu_spawn_clock_stop(LiberaGpuSpawnClock* clock)
{
    return withClock(clock, [](Clock& births) { births.stop(); return true; });
}
