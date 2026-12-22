// #278: the shared GPU particle pools (LiberaFxGodotGpuPool.h, docs/design/gpu-children.md §8).
#include "LiberaFxGodotGpuPool.h"
#include "LiberaFxGodotTestReadback.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

#include <algorithm>
#include <atomic>
#include <chrono>

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <unordered_map>

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
// A chunk stays within one dispatch (65535 x 64 threads) and 256 MiB of particles and custom data.
constexpr std::uint64_t kLbPoolMaximumThreads = 65535ull * 64ull;
constexpr std::uint64_t kLbPoolMaximumChunkBytes = 256ull * 1024ull * 1024ull;
// The first chunk holds up to 32 slots within 8 MiB: chunks are dispatched one by one, so a pool that started at one slot
// and doubled split 16 systems over 5 chunks (10 dispatches and uploads where one buffer takes 2).
constexpr std::uint64_t kLbPoolFirstChunkSlots = 32;
constexpr std::uint64_t kLbPoolFirstChunkBytes = 8ull * 1024ull * 1024ull;

std::unordered_map<std::uint64_t, std::vector<std::unique_ptr<GpuPool>>>& registry()
{
    static std::unordered_map<std::uint64_t, std::vector<std::unique_ptr<GpuPool>>> pools;
    return pools;
}

std::atomic<std::uint64_t> totalPools{0}, totalChunks{0}, totalSlots{0}, totalUsed{0}, totalBytes{0}, totalUsedBytes{0},
    totalAllocations{0};
std::atomic<bool> waiting{false}; // a chunk waits out its hold

auto seconds() -> double
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void trimOnRenderThread()
{
    auto* server = RenderingServer::get_singleton();
    if (auto* device = server ? server->get_rendering_device() : nullptr) trimGpuPools(*device);
}

auto customWords(const GpuPool& pool) -> std::uint64_t
{
    return std::uint64_t{pool.capacity} * pool.customStride;
}

auto slotBytes(const GpuPool& pool) -> std::uint64_t
{
    return std::uint64_t{pool.capacity} * kLbParticleStride + customWords(pool) * 4u;
}

void fnv(std::uint64_t& hash, const std::uint8_t* bytes, std::size_t count)
{
    for (auto index = std::size_t{}; index < count; ++index)
    {
        hash ^= bytes[index];
        hash *= 1099511628211ull;
    }
}

auto keyOf(const Emitter& emitter) -> std::uint64_t
{
    std::uint64_t hash = 14695981039346656037ull;
    const std::uint32_t shape[] = {emitter.capacity, emitter.customFloatStride, static_cast<std::uint32_t>(emitter.kernels.size())};
    fnv(hash, reinterpret_cast<const std::uint8_t*>(shape), sizeof(shape));
    for (const auto& kernel : emitter.kernels) fnv(hash, kernel.packet.ptr(), static_cast<std::size_t>(kernel.packet.size()));
    return hash;
}

void recount()
{
    auto pools = std::uint64_t{}, chunks = std::uint64_t{}, slots = std::uint64_t{}, used = std::uint64_t{};
    auto bytes = std::uint64_t{}, usedBytes = std::uint64_t{};
    for (const auto& [key, list] : registry())
        for (const auto& pool : list)
        {
            ++pools;
            for (const auto& chunk : pool->chunks)
            {
                ++chunks;
                slots += chunk->slots;
                used += chunk->live;
                bytes += chunk->slots * slotBytes(*pool);
                usedBytes += chunk->live * slotBytes(*pool);
            }
        }
    totalPools = pools;
    totalChunks = chunks;
    totalSlots = slots;
    totalUsed = used;
    totalBytes = bytes;
    totalUsedBytes = usedBytes;
}

void freeRid(RenderingDevice& device, RID& rid)
{
    if (rid.is_valid()) device.free_rid(rid);
    rid = RID{};
}

auto clearSlot(RenderingDevice& device, const GpuPoolChunk& chunk, std::uint32_t slot) -> bool
{
    const auto& pool = *chunk.pool;
    const auto particleBytes = std::uint64_t{pool.capacity} * kLbParticleStride;
    const auto custom = customWords(pool) * 4u;
    return device.buffer_clear(chunk.particles, static_cast<std::uint32_t>(slot * particleBytes),
               static_cast<std::uint32_t>(particleBytes)) == OK &&
        (custom == 0 ||
            device.buffer_clear(chunk.custom, static_cast<std::uint32_t>(slot * custom), static_cast<std::uint32_t>(custom)) == OK);
}

// A new chunk as large as the pool so far (the first: up to 32 slots in 8 MiB), within one dispatch and the byte bound.
auto addChunk(RenderingDevice& device, GpuPool& pool) -> GpuPoolChunk*
{
    auto existing = std::uint64_t{};
    for (const auto& chunk : pool.chunks) existing += chunk->slots;
    const auto perSlot = std::max<std::uint64_t>(1, slotBytes(pool));
    const auto limit = std::max<std::uint64_t>(1, std::min(kLbPoolMaximumThreads / std::max<std::uint64_t>(1, pool.capacity),
        kLbPoolMaximumChunkBytes / perSlot));
    const auto first = std::clamp<std::uint64_t>(kLbPoolFirstChunkBytes / perSlot, 1, kLbPoolFirstChunkSlots);
    const auto slots = static_cast<std::uint32_t>(std::min(std::max(first, existing), limit));
    auto chunk = std::make_unique<GpuPoolChunk>();
    chunk->pool = &pool;
    chunk->slots = slots;
    chunk->used.assign(slots, false);
    chunk->particles = device.storage_buffer_create(static_cast<std::uint32_t>(std::uint64_t{slots} * pool.capacity * kLbParticleStride));
    chunk->custom = device.storage_buffer_create(static_cast<std::uint32_t>(std::max<std::uint64_t>(4, slots * customWords(pool) * 4u)));
    if (!chunk->particles.is_valid() || !chunk->custom.is_valid())
    {
        freeRid(device, chunk->particles);
        freeRid(device, chunk->custom);
        return nullptr;
    }
    pool.chunks.push_back(std::move(chunk));
    ++totalAllocations;
    return pool.chunks.back().get();
}
} // namespace

auto canPoolEmitter(const Emitter& emitter, bool captureExecution, bool copySource) noexcept -> bool
{
    if (!gpuBatching() || captureExecution || copySource || emitter.privateValidation || emitter.privateSelectionFixture ||
        emitter.batchFallback != static_cast<std::uint8_t>(liberafx::gpu_batch::Fallback::None) || emitter.capacity == 0 ||
        emitter.kernels.size() != 2)
        return false;
    return std::all_of(emitter.kernels.begin(), emitter.kernels.end(), [](const auto& kernel) { return !kernel.packet.is_empty(); });
}

auto allocateGpuPoolSlot(RenderingDevice& device, const Emitter& emitter, std::uint32_t registerCount,
    EmitterResources& resources) -> bool
{
    const auto key = keyOf(emitter);
    auto& list = registry()[key];
    GpuPool* pool = nullptr;
    for (auto& candidate : list)
    {
        if (candidate->capacity != emitter.capacity || candidate->customStride != emitter.customFloatStride ||
            candidate->registerCount != registerCount)
            continue;
        if (candidate->packets[0] == emitter.kernels[0].packet && candidate->packets[1] == emitter.kernels[1].packet)
        {
            pool = candidate.get();
            break;
        }
    }
    if (!pool)
    {
        auto created = std::make_unique<GpuPool>();
        created->key = key;
        created->capacity = emitter.capacity;
        created->customStride = emitter.customFloatStride;
        created->registerCount = registerCount;
        created->packets = {emitter.kernels[0].packet, emitter.kernels[1].packet};
        list.push_back(std::move(created));
        pool = list.back().get();
    }
    GpuPoolChunk* chunk = nullptr;
    auto slot = std::uint32_t{};
    for (auto& candidate : pool->chunks)
    {
        if (candidate->live == candidate->slots) continue;
        chunk = candidate.get();
        slot = static_cast<std::uint32_t>(std::find(chunk->used.begin(), chunk->used.end(), false) - chunk->used.begin());
        break;
    }
    if (!chunk && (chunk = addChunk(device, *pool)) != nullptr) slot = 0;
    if (!chunk || !clearSlot(device, *chunk, slot))
    {
        if (pool->chunks.empty())
            list.erase(std::find_if(list.begin(), list.end(), [&](const auto& entry) { return entry.get() == pool; }));
        if (list.empty()) registry().erase(key);
        recount();
        return false;
    }
    chunk->used[slot] = true;
    ++chunk->live;
    chunk->emptySince = -1;
    resources.particles = chunk->particles;
    resources.customStorage = chunk->custom;
    resources.poolPlace = {chunk, slot};
    resources.particleBase = slot * pool->capacity;
    recount();
    return true;
}

void releaseGpuPoolSlot(RenderingDevice& device, EmitterResources& resources)
{
    auto* chunk = resources.poolPlace.chunk;
    if (!chunk) return;
    chunk->used[resources.poolPlace.slot] = false;
    resources.particles = RID{};
    resources.customStorage = RID{};
    resources.poolPlace = {};
    resources.particleBase = 0;
    if (--chunk->live == 0)
    {
        chunk->emptySince = seconds(); // kept for the hold (trimGpuPools)
        waiting = true;
    }
    recount();
    (void)device;
}

// Frees the chunks that have been empty for `hold` seconds.
static void freeEmptyChunks(RenderingDevice& device, double hold)
{
    if (!waiting.load()) return;
    const auto now = seconds();
    auto stillWaiting = false;
    for (auto entry = registry().begin(); entry != registry().end();)
    {
        auto& list = entry->second;
        for (auto pool = list.begin(); pool != list.end();)
        {
            auto& chunks = (*pool)->chunks;
            for (auto chunk = chunks.begin(); chunk != chunks.end();)
            {
                auto& current = **chunk;
                if (current.live != 0 || current.emptySince < 0) { ++chunk; continue; }
                if (now - current.emptySince < hold) { stillWaiting = true; ++chunk; continue; }
                for (auto& scratch : current.scratch) releaseGpuBatchScratch(device, scratch);
                freeRid(device, current.particles);
                freeRid(device, current.custom);
                chunk = chunks.erase(chunk);
            }
            pool = chunks.empty() ? list.erase(pool) : std::next(pool);
        }
        entry = list.empty() ? registry().erase(entry) : std::next(entry);
    }
    waiting = stillWaiting;
    recount();
}

void trimGpuPools(RenderingDevice& device)
{
    freeEmptyChunks(device, kLbGpuPoolHoldSeconds);
}

static void freeEmptyChunksOnRenderThread()
{
    auto* server = RenderingServer::get_singleton();
    if (auto* device = server ? server->get_rendering_device() : nullptr) freeEmptyChunks(*device, 0);
}

void releaseGpuPools()
{
    auto* server = RenderingServer::get_singleton();
    if (!server) return; // the device went first and took its buffers with it
    server->call_on_render_thread(callable_mp_static(&freeEmptyChunksOnRenderThread));
    server->force_sync();
}

void requestGpuPoolTrim()
{
    static auto last = 0.0;
    const auto now = seconds();
    if (!waiting.load() || now - last < 0.5) return;
    last = now;
    if (auto* server = RenderingServer::get_singleton()) server->call_on_render_thread(callable_mp_static(&trimOnRenderThread));
}

auto clearGpuPoolSlot(RenderingDevice& device, const Emitter& emitter) -> bool
{
    const auto& resources = emitter.particleResources();
    if (!resources.poolPlace.chunk) return false;
    const auto& pool = *resources.poolPlace.chunk->pool;
    return device.buffer_clear(resources.particles, resources.particleBase * kLbParticleStride,
               pool.capacity * kLbParticleStride) == OK;
}

auto readOwnParticles(RenderingDevice& device, const EmitterResources& resources) -> PackedByteArray
{
    finishRecordedWork(device);
    if (!resources.poolPlace.chunk) return device.buffer_get_data(resources.particles);
    const auto& pool = *resources.poolPlace.chunk->pool;
    return device.buffer_get_data(resources.particles, resources.particleBase * kLbParticleStride, pool.capacity * kLbParticleStride);
}

auto readOwnCustom(RenderingDevice& device, const EmitterResources& resources) -> PackedByteArray
{
    finishRecordedWork(device);
    if (!resources.poolPlace.chunk) return device.buffer_get_data(resources.customStorage);
    const auto& pool = *resources.poolPlace.chunk->pool;
    const auto words = std::max<std::uint64_t>(1, customWords(pool));
    return device.buffer_get_data(resources.customStorage, static_cast<std::uint32_t>(resources.poolPlace.slot * customWords(pool) * 4u),
        static_cast<std::uint32_t>(words * 4u));
}

auto gpuPoolTotals() noexcept -> GpuPoolTotals
{
    return {totalPools.load(), totalChunks.load(), totalSlots.load(), totalUsed.load(), totalBytes.load(), totalUsedBytes.load(),
        totalAllocations.load()};
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
