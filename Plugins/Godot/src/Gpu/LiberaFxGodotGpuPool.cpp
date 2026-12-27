// #278: the shared GPU particle pools (LiberaFxGodotGpuPool.h, docs/design/gpu-children.md §8).
#include "LiberaFxGodotGpuPool.h"
#include "LiberaFxGodotTestReadback.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace liberafx::godot_adapter::gpu_runtime_detail {

namespace
{
gpu_pool::ParticlePools& pools()
{
    static gpu_pool::ParticlePools all;
    return all;
}

// By Core's numbers; null: a number that is free.
std::vector<std::unique_ptr<GpuPoolChunk>>& chunks()
{
    static std::vector<std::unique_ptr<GpuPoolChunk>> all;
    return all;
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

void publish()
{
    const auto& totals = pools().totals();
    totalPools = totals.pools;
    totalChunks = totals.chunks;
    totalSlots = totals.slots;
    totalUsed = totals.usedSlots;
    totalBytes = totals.bytes;
    totalUsedBytes = totals.usedBytes;
    totalAllocations = totals.allocations;
    waiting = pools().waiting();
}

void freeRid(RenderingDevice& device, RID& rid)
{
    if (rid.is_valid()) device.free_rid(rid);
    rid = RID{};
}

auto clearSlot(RenderingDevice& device, const GpuPoolChunk& chunk, std::uint32_t slot) -> bool
{
    const auto particles = std::uint64_t{chunk.capacity} * kLbParticleStride;
    const auto custom = std::uint64_t{chunk.customWords} * 4u;
    return device.buffer_clear(chunk.particles, static_cast<std::uint32_t>(slot * particles), static_cast<std::uint32_t>(particles)) == OK &&
        (custom == 0 ||
            device.buffer_clear(chunk.custom, static_cast<std::uint32_t>(slot * custom), static_cast<std::uint32_t>(custom)) == OK);
}

// Its slots are cleared one by one, as they are taken.
auto makeChunk(RenderingDevice& device, const gpu_pool::Program& program, std::uint32_t slots) -> std::unique_ptr<GpuPoolChunk>
{
    auto chunk = std::make_unique<GpuPoolChunk>();
    chunk->capacity = program.capacity;
    chunk->customWords = program.customWords;
    chunk->registerWords = program.registerWords;
    chunk->particles = device.storage_buffer_create(static_cast<std::uint32_t>(std::uint64_t{slots} * program.capacity * kLbParticleStride));
    chunk->custom = device.storage_buffer_create(static_cast<std::uint32_t>(std::max<std::uint64_t>(4, std::uint64_t{slots} * program.customWords * 4u)));
    if (chunk->particles.is_valid() && chunk->custom.is_valid()) return chunk;
    freeRid(device, chunk->particles);
    freeRid(device, chunk->custom);
    return nullptr;
}
} // namespace

auto canPoolEmitter(const Emitter& emitter) noexcept -> bool
{
    if (!gpuBatching() ||
        emitter.batchFallback != static_cast<std::uint8_t>(liberafx::gpu_batch::Fallback::None) || emitter.capacity == 0 ||
        emitter.kernels.size() != 2)
        return false;
    return std::all_of(emitter.kernels.begin(), emitter.kernels.end(), [](const auto& kernel) { return !kernel.packet.is_empty(); });
}

auto allocateGpuPoolSlot(RenderingDevice& device, const Emitter& emitter, std::uint32_t registerCount,
    EmitterResources& resources) -> bool
{
    auto packets = std::array<gpu_pool::Packet, 2>{};
    for (auto index = std::size_t{}; index < packets.size(); ++index)
        packets[index] = {emitter.kernels[index].packet.ptr(), static_cast<std::size_t>(emitter.kernels[index].packet.size())};
    const auto program = gpu_pool::Program{emitter.capacity, emitter.capacity * emitter.customFloatStride, registerCount, packets.data(), 2};
    const auto taken = pools().take(program);
    const auto& place = taken.place;
    if (place.chunk == gpu_pool::kLbNone) return false;
    if (chunks().size() <= place.chunk) chunks().resize(place.chunk + std::size_t{1});
    auto& chunk = chunks()[place.chunk];
    if (taken.newChunk) chunk = makeChunk(device, program, taken.slots);
    if (!chunk || !clearSlot(device, *chunk, place.slot))
    {
        if (chunk) pools().release(place, seconds()); // a new one goes after the hold
        else pools().drop(taken);
        publish();
        return false;
    }
    resources.particles = chunk->particles;
    resources.customStorage = chunk->custom;
    resources.poolPlace = {chunk.get(), place};
    resources.particleBase = place.slot * emitter.capacity;
    publish();
    return true;
}

void releaseGpuPoolSlot(EmitterResources& resources)
{
    if (!resources.poolPlace.chunk) return;
    pools().release(resources.poolPlace.place, seconds());
    resources.particles = RID{};
    resources.customStorage = RID{};
    resources.poolPlace = {};
    resources.particleBase = 0;
    publish();
}

auto aloneInGpuPool(const EmitterResources& resources) noexcept -> bool
{
    return resources.poolPlace.chunk && pools().live(resources.poolPlace.place.pool) <= 1;
}

// Frees the chunks that have been empty for `hold` seconds.
static void freeEmptyChunks(RenderingDevice& device, double hold)
{
    for (const auto index : pools().trim(seconds(), hold))
    {
        auto& chunk = chunks()[index];
        for (auto& scratch : chunk->scratch) releaseGpuBatchScratch(device, scratch);
        freeRid(device, chunk->particles);
        freeRid(device, chunk->custom);
        chunk.reset();
    }
    publish();
}

void trimGpuPools(RenderingDevice& device)
{
    freeEmptyChunks(device, gpu_pool::kLbHoldSeconds);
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
    return device.buffer_clear(resources.particles, resources.particleBase * kLbParticleStride,
               resources.poolPlace.chunk->capacity * kLbParticleStride) == OK;
}

auto readOwnParticles(RenderingDevice& device, const EmitterResources& resources) -> PackedByteArray
{
    finishRecordedWork(device);
    if (!resources.poolPlace.chunk) return device.buffer_get_data(resources.particles);
    return device.buffer_get_data(resources.particles, resources.particleBase * kLbParticleStride,
        resources.poolPlace.chunk->capacity * kLbParticleStride);
}

auto gpuPoolTotals() noexcept -> gpu_pool::Totals
{
    return {totalPools.load(), totalChunks.load(), totalSlots.load(), totalUsed.load(), totalBytes.load(), totalUsedBytes.load(),
        totalAllocations.load()};
}

} // namespace liberafx::godot_adapter::gpu_runtime_detail
