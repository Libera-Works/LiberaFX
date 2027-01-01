#pragma once

// Fluid grid preallocation and pooling (#123, docs/design/fluid-prealloc.md).
//
// The grids of Fluid 2D and Fluid 3D are engine resources (Unreal RDG buffers, Godot RenderingDevice
// buffers, Unity ComputeBuffers). This header holds the rules all three engines share: the pool key
// (kind and cell counts), the nominal size of one grid set, and the pool bookkeeping (reuse on play,
// return on stop, prewarm, the memory cap and the idle limit). Engines supply the allocate and destroy
// callbacks; the pool never touches a GPU API. C ABI hosts use it through libera_fluid_grid_pool_*.
//
// Rules:
//  - acquire(key): an idle grid set of the same key is reused (no allocation). Otherwise a new one is
//    allocated when live + idle + new <= capacity; idle sets of other keys are destroyed oldest first
//    to make room. When it still does not fit, the request is dropped and counted (the fluid does not
//    run; the effect keeps running), like other #109 limits.
//  - release(key, grid): the set becomes idle (newest last). Idle memory is kept within idleLimit
//    (and capacity); the oldest idle sets are destroyed first.
//  - prewarm(key, count): allocates until `count` idle sets of the key exist. It never destroys other
//    idle sets and stops at the capacity or the idle limit.
//  - capacity 0 = unlimited (no profile key). The idle limit defaults to 256 MiB.
//
// Not thread safe: each engine uses one pool from one thread (or under its own lock).

#include "liberafx/Numbers.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"

#include <cstdint>
#include <list>
#include <utility>

namespace liberafx::gpu {

enum class FluidGridKind : std::uint32_t { Fluid2D = 0, Fluid3D = 1 };

struct FluidGridKey final {
    FluidGridKind kind = FluidGridKind::Fluid2D;
    std::uint32_t width = 0, height = 0, depth = 1; // depth is 1 for Fluid 2D.

    friend auto operator==(const FluidGridKey& a, const FluidGridKey& b) noexcept -> bool
    {
        return a.kind == b.kind && a.width == b.width && a.height == b.height && a.depth == b.depth;
    }
    friend auto operator!=(const FluidGridKey& a, const FluidGridKey& b) noexcept -> bool { return !(a == b); }
};

// Nominal bytes per cell of one grid set, the same rule as the scope budgets: Fluid 2D seven float4
// grids plus the dye (half4), field (float4) and colour (half4) outputs; Fluid 3D seven float4 grids
// plus the two-float4 Published grid. Both are 144 bytes. Engines whose formats differ still count this.
inline constexpr std::uint64_t kLbFluidGridBytesPerCell = 144;
// The default idle limit when the game sets none.
inline constexpr std::uint64_t kLbFluidGridDefaultIdleLimit = LIBERA_FLUID_GRID_IDLE_BYTES;

inline auto fluidGridKey(const Fluid2DSettings& settings) noexcept -> FluidGridKey
{
    return {FluidGridKind::Fluid2D, settings.width, settings.height, 1};
}

inline auto fluidGridKey(const Fluid3DSettings& settings) noexcept -> FluidGridKey
{
    return {FluidGridKind::Fluid3D, settings.width, settings.height, settings.depth};
}

inline auto fluidGridCells(const FluidGridKey& key) noexcept -> std::uint64_t
{
    return static_cast<std::uint64_t>(key.width) * key.height * key.depth;
}

inline auto fluidGridBytes(const FluidGridKey& key) noexcept -> std::uint64_t
{
    return fluidGridCells(key) * kLbFluidGridBytesPerCell;
}

// The counters engines report (and tests read through their hooks).
struct FluidGridPoolStatistics final {
    std::uint64_t allocations = 0; // grid sets created (play or prewarm)
    std::uint64_t reuses = 0;      // plays served from an idle set
    std::uint64_t drops = 0;       // plays refused by the cap
    std::uint64_t evictions = 0;   // idle sets destroyed for room, the idle limit or trim
    std::uint64_t liveBytes = 0, idleBytes = 0;
    std::uint32_t live = 0, idle = 0;
};

enum class FluidGridAcquire : std::uint8_t { Reused, Allocated, Dropped, Failed };

template <class Grid>
class FluidGridPool final {
public:
    // Bytes of live + idle sets; 0 = unlimited. Lowering it destroys idle sets until they fit.
    template <class Destroy>
    void setCapacity(std::uint64_t bytes, Destroy&& destroy)
    {
        capacity_ = bytes;
        enforceIdle(destroy);
    }
    template <class Destroy>
    void setIdleLimit(std::uint64_t bytes, Destroy&& destroy)
    {
        idleLimit_ = bytes;
        enforceIdle(destroy);
    }
    auto capacity() const noexcept -> std::uint64_t { return capacity_; }
    auto idleLimit() const noexcept -> std::uint64_t { return idleLimit_; }

    // allocate(const FluidGridKey&, Grid&) -> bool; destroy(Grid&&).
    template <class Allocate, class Destroy>
    auto acquire(const FluidGridKey& key, Grid& out, Allocate&& allocate, Destroy&& destroy) -> FluidGridAcquire
    {
        const auto bytes = fluidGridBytes(key);
        for (auto it = idle_.rbegin(); it != idle_.rend(); ++it)
        {
            if (it->key != key) continue;
            out = std::move(it->grid);
            idle_.erase(std::next(it).base());
            statistics_.idleBytes -= bytes;
            --statistics_.idle;
            addLive(bytes);
            ++statistics_.reuses;
            return FluidGridAcquire::Reused;
        }
        while (capacity_ != 0 && !idle_.empty() && !fits(bytes)) evictOldest(destroy);
        if (capacity_ != 0 && !fits(bytes))
        {
            ++statistics_.drops;
            return FluidGridAcquire::Dropped;
        }
        auto grid = Grid{};
        if (!allocate(key, grid)) return FluidGridAcquire::Failed;
        out = std::move(grid);
        addLive(bytes);
        ++statistics_.allocations;
        return FluidGridAcquire::Allocated;
    }

    // A live set returns to the pool.
    template <class Destroy>
    void release(const FluidGridKey& key, Grid grid, Destroy&& destroy)
    {
        removeLive(fluidGridBytes(key));
        idle_.push_back(Entry{key, std::move(grid)});
        statistics_.idleBytes += fluidGridBytes(key);
        ++statistics_.idle;
        enforceIdle(destroy);
    }

    // A live set that is destroyed instead of returned (device loss, shutdown).
    void forget(const FluidGridKey& key) noexcept { removeLive(fluidGridBytes(key)); }

    // Allocates idle sets until `count` of the key exist; returns how many idle sets of the key exist.
    template <class Allocate>
    auto prewarm(const FluidGridKey& key, std::uint32_t count, Allocate&& allocate) -> std::uint32_t
    {
        const auto bytes = fluidGridBytes(key);
        auto have = idleCount(key);
        while (have < count)
        {
            if (capacity_ != 0 && !fits(bytes)) break;
            if (idleLimit_ != 0 && statistics_.idleBytes + bytes > idleLimit_) break;
            auto grid = Grid{};
            if (!allocate(key, grid)) break;
            idle_.push_back(Entry{key, std::move(grid)});
            statistics_.idleBytes += bytes;
            ++statistics_.idle;
            ++statistics_.allocations;
            ++have;
        }
        return have;
    }

    // Destroys every idle set (level unload, memory pressure).
    template <class Destroy>
    void trim(Destroy&& destroy)
    {
        while (!idle_.empty()) evictOldest(destroy);
    }

    auto idleCount(const FluidGridKey& key) const noexcept -> std::uint32_t
    {
        auto count = 0u;
        for (const auto& entry : idle_) count += entry.key == key ? 1u : 0u;
        return count;
    }
    auto statistics() const noexcept -> const FluidGridPoolStatistics& { return statistics_; }

private:
    struct Entry final {
        FluidGridKey key;
        Grid grid;
    };

    auto fits(std::uint64_t bytes) const noexcept -> bool
    {
        return statistics_.liveBytes + statistics_.idleBytes + bytes <= capacity_;
    }
    void addLive(std::uint64_t bytes) noexcept
    {
        statistics_.liveBytes += bytes;
        ++statistics_.live;
    }
    void removeLive(std::uint64_t bytes) noexcept
    {
        statistics_.liveBytes -= bytes < statistics_.liveBytes ? bytes : statistics_.liveBytes;
        if (statistics_.live != 0) --statistics_.live;
    }
    template <class Destroy>
    void evictOldest(Destroy& destroy)
    {
        auto entry = std::move(idle_.front());
        idle_.pop_front();
        statistics_.idleBytes -= fluidGridBytes(entry.key);
        --statistics_.idle;
        ++statistics_.evictions;
        destroy(std::move(entry.grid));
    }
    template <class Destroy>
    void enforceIdle(Destroy& destroy)
    {
        while (!idle_.empty() &&
            ((idleLimit_ != 0 && statistics_.idleBytes > idleLimit_) ||
                (capacity_ != 0 && statistics_.liveBytes + statistics_.idleBytes > capacity_)))
            evictOldest(destroy);
    }

    std::list<Entry> idle_; // oldest first
    std::uint64_t capacity_ = 0;
    std::uint64_t idleLimit_ = kLbFluidGridDefaultIdleLimit;
    FluidGridPoolStatistics statistics_;
};

} // namespace liberafx::gpu
