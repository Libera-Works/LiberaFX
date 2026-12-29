#include "liberafx/engine/Gpu/LbGpuPool.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

#include <algorithm>
#include <cstring>

namespace liberafx::gpu_pool {

auto ParticlePools::Pool::slotBytes() const noexcept -> std::uint64_t
{
    return std::uint64_t{capacity} * gpu::gpuParticleBytes(particleLayout) + std::uint64_t{customWords} * 4;
}

auto ParticlePools::Pool::runs(const Program& program) const noexcept -> bool
{
    if (!alive || capacity != program.capacity || customWords != program.customWords || particleLayout != program.particleLayout ||
        registerWords != program.registerWords || packets.size() != program.packetCount)
        return false;
    for (auto index = std::size_t{}; index < packets.size(); ++index)
    {
        const auto& own = packets[index];
        const auto& other = program.packets[index];
        if (own.size() != other.size || (other.size != 0 && std::memcmp(own.data(), other.data, other.size) != 0)) return false;
    }
    return true;
}

auto ParticlePools::poolOf(const Program& program) -> std::uint32_t
{
    auto free = kLbNone;
    for (auto index = std::uint32_t{}; index < pools_.size(); ++index)
    {
        if (pools_[index].runs(program)) return index;
        if (!pools_[index].alive && free == kLbNone) free = index;
    }
    if (free == kLbNone)
    {
        free = static_cast<std::uint32_t>(pools_.size());
        pools_.emplace_back();
    }
    auto& pool = pools_[free];
    pool.alive = true;
    pool.capacity = program.capacity;
    pool.customWords = program.customWords;
    pool.particleLayout = program.particleLayout;
    pool.registerWords = program.registerWords;
    for (auto index = std::uint32_t{}; index < program.packetCount; ++index)
        pool.packets.emplace_back(program.packets[index].data, program.packets[index].data + program.packets[index].size);
    ++totals_.pools;
    return free;
}

auto ParticlePools::addChunk(std::uint32_t poolIndex) -> std::uint32_t
{
    auto& pool = pools_[poolIndex];
    auto before = std::uint64_t{};
    for (const auto chunk : pool.chunks) before += chunks_[chunk].used.size();
    const auto registerBytes = std::uint64_t{pool.capacity} * 4 * std::max(pool.registerWords, 1u);
    const auto limit = std::max<std::uint64_t>(1, std::min(kLbChunkThreads / pool.capacity, kLbChunkBytes / std::max(pool.slotBytes(), registerBytes)));
    const auto first = std::clamp<std::uint64_t>(kLbFirstChunkBytes / pool.slotBytes(), 1, kLbFirstChunkSlots);
    const auto slots = std::min(std::max(first, before), limit);

    auto index = std::uint32_t{};
    while (index < chunks_.size() && chunks_[index].pool != kLbNone) ++index;
    if (index == chunks_.size()) chunks_.emplace_back();
    chunks_[index].pool = poolIndex;
    chunks_[index].live = 0;
    chunks_[index].used.assign(static_cast<std::size_t>(slots), 0);
    pool.chunks.push_back(index);
    ++totals_.chunks;
    ++totals_.allocations;
    totals_.slots += slots;
    totals_.bytes += slots * pool.slotBytes();
    return index;
}

auto ParticlePools::take(const Program& program) -> Taken
{
    if (program.capacity == 0 || program.capacity > kLbChunkThreads) return {};
    const auto poolIndex = poolOf(program);
    auto& pool = pools_[poolIndex];
    auto taken = Taken{{poolIndex, kLbNone, 0}, 0, false};
    for (const auto chunk : pool.chunks)
        if (chunks_[chunk].live < chunks_[chunk].used.size())
        {
            taken.place.chunk = chunk;
            break;
        }
    taken.newChunk = taken.place.chunk == kLbNone;
    if (taken.newChunk) taken.place.chunk = addChunk(poolIndex);
    auto& chunk = chunks_[taken.place.chunk];
    taken.slots = static_cast<std::uint32_t>(chunk.used.size());
    taken.place.slot = static_cast<std::uint32_t>(std::find(chunk.used.begin(), chunk.used.end(), std::uint8_t{0}) - chunk.used.begin());
    chunk.used[taken.place.slot] = 1;
    if (chunk.live++ == 0 && !taken.newChunk) --emptyChunks_;
    ++pool.live;
    ++totals_.usedSlots;
    totals_.usedBytes += pool.slotBytes();
    return taken;
}

void ParticlePools::drop(const Taken& taken)
{
    if (!taken.newChunk || !release(taken.place, 0) || chunks_[taken.place.chunk].live != 0) return;
    --totals_.allocations;
    forget(taken.place.chunk);
}

auto ParticlePools::release(const Place& place, double now) -> bool
{
    if (place.chunk >= chunks_.size()) return false;
    auto& chunk = chunks_[place.chunk];
    if (chunk.pool == kLbNone || chunk.pool != place.pool || place.slot >= chunk.used.size() || chunk.used[place.slot] == 0) return false;
    chunk.used[place.slot] = 0;
    --pools_[chunk.pool].live;
    --totals_.usedSlots;
    totals_.usedBytes -= pools_[chunk.pool].slotBytes();
    if (--chunk.live == 0)
    {
        chunk.emptySince = now;
        ++emptyChunks_;
    }
    return true;
}

void ParticlePools::forget(std::uint32_t index)
{
    auto& chunk = chunks_[index];
    auto& pool = pools_[chunk.pool];
    const auto slots = std::uint64_t{chunk.used.size()};
    --emptyChunks_;
    --totals_.chunks;
    totals_.slots -= slots;
    totals_.bytes -= slots * pool.slotBytes();
    pool.chunks.erase(std::find(pool.chunks.begin(), pool.chunks.end(), index));
    if (pool.chunks.empty())
    {
        pool = {};
        --totals_.pools;
    }
    chunk = {};
}

auto ParticlePools::trim(double now, double hold) -> const std::vector<std::uint32_t>&
{
    freed_.clear();
    if (emptyChunks_ == 0) return freed_;
    for (auto index = std::uint32_t{}; index < chunks_.size(); ++index)
        if (chunks_[index].pool != kLbNone && chunks_[index].live == 0 && now - chunks_[index].emptySince >= hold)
        {
            forget(index);
            freed_.push_back(index);
        }
    return freed_;
}

} // namespace liberafx::gpu_pool
