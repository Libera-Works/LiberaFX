#include "liberafx/engine/Fields/LbFluidGridPool.h"

#include <iostream>
#include <stdexcept>
#include <vector>

// #123 (docs/design/fluid-prealloc.md): the pool bookkeeping the three engines share.
namespace {

using namespace liberafx::gpu;

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

struct FakeGrid {
    int id = 0;
};

struct Device {
    int created = 0;
    std::vector<int> destroyed;
    bool fail = false;

    auto allocate()
    {
        return [this](const FluidGridKey&, FakeGrid& grid) {
            if (fail) return false;
            grid.id = ++created;
            return true;
        };
    }
    auto destroy()
    {
        return [this](FakeGrid&& grid) { destroyed.push_back(grid.id); };
    }
};

const auto small2D = FluidGridKey{FluidGridKind::Fluid2D, 64, 64, 1};  // 576 KiB
const auto large2D = FluidGridKey{FluidGridKind::Fluid2D, 128, 128, 1}; // 2.25 MiB
const auto volume = FluidGridKey{FluidGridKind::Fluid3D, 64, 64, 64};   // 36 MiB

void keysAndBytes()
{
    auto s2 = Fluid2DSettings{};
    s2.width = 96;
    s2.height = 32;
    require(fluidGridKey(s2) == (FluidGridKey{FluidGridKind::Fluid2D, 96, 32, 1}), "2D key");
    auto s3 = Fluid3DSettings{};
    s3.width = 16;
    s3.height = 24;
    s3.depth = 8;
    require(fluidGridKey(s3) == (FluidGridKey{FluidGridKind::Fluid3D, 16, 24, 8}), "3D key");
    require(fluidGridBytes(volume) == 64ull * 64 * 64 * 144, "3D bytes = 144 per cell");
    require(fluidGridBytes(fluidGridKey(s3)) == fluid3DCellCount(s3) * 144, "3D bytes match the scope budget");
    require(fluidGridKey(s2) != (FluidGridKey{FluidGridKind::Fluid3D, 96, 32, 1}), "kind is part of the key");
}

void prewarmThenPlayAllocatesNothing()
{
    auto device = Device{};
    auto pool = FluidGridPool<FakeGrid>{};
    require(pool.prewarm(volume, 2, device.allocate()) == 2, "prewarm two");
    require(pool.prewarm(volume, 2, device.allocate()) == 2, "prewarm again is a no-op");
    require(pool.statistics().allocations == 2 && device.created == 2, "two allocations");
    auto a = FakeGrid{}, b = FakeGrid{};
    require(pool.acquire(volume, a, device.allocate(), device.destroy()) == FluidGridAcquire::Reused, "play 1 reuses");
    require(pool.acquire(volume, b, device.allocate(), device.destroy()) == FluidGridAcquire::Reused, "play 2 reuses");
    require(device.created == 2 && pool.statistics().reuses == 2, "no allocation on play");
    require(pool.statistics().live == 2 && pool.statistics().idle == 0, "both live");
    auto c = FakeGrid{};
    require(pool.acquire(volume, c, device.allocate(), device.destroy()) == FluidGridAcquire::Allocated, "third allocates");
    pool.release(volume, a, device.destroy());
    pool.release(volume, b, device.destroy());
    pool.release(volume, c, device.destroy());
    require(pool.statistics().live == 0 && pool.statistics().idle == 3 && pool.statistics().liveBytes == 0, "all idle");
    auto d = FakeGrid{};
    require(pool.acquire(volume, d, device.allocate(), device.destroy()) == FluidGridAcquire::Reused && d.id == c.id,
        "newest idle reused first");
    auto e = FakeGrid{};
    require(pool.acquire(small2D, e, device.allocate(), device.destroy()) == FluidGridAcquire::Allocated,
        "another size allocates");
    require(device.destroyed.empty(), "nothing destroyed without a cap");
}

void capacityEvictsIdleThenDrops()
{
    auto device = Device{};
    auto pool = FluidGridPool<FakeGrid>{};
    pool.setCapacity(fluidGridBytes(large2D) + fluidGridBytes(small2D), device.destroy());
    require(pool.prewarm(small2D, 1, device.allocate()) == 1, "prewarm small");
    auto big = FakeGrid{};
    require(pool.acquire(large2D, big, device.allocate(), device.destroy()) == FluidGridAcquire::Allocated, "large fits");
    auto big2 = FakeGrid{};
    // live large + idle small + large > cap: the idle small set is evicted, then it still does not fit.
    require(pool.acquire(large2D, big2, device.allocate(), device.destroy()) == FluidGridAcquire::Dropped, "over the cap drops");
    require(pool.statistics().drops == 1 && pool.statistics().evictions == 1 && device.destroyed.size() == 1,
        "idle evicted before the drop");
    auto small = FakeGrid{};
    require(pool.acquire(small2D, small, device.allocate(), device.destroy()) == FluidGridAcquire::Allocated,
        "small fits next to large");
    require(pool.prewarm(volume, 1, device.allocate()) == 0, "prewarm stops at the cap");
    pool.release(large2D, big, device.destroy());
    auto again = FakeGrid{};
    require(pool.acquire(small2D, again, device.allocate(), device.destroy()) == FluidGridAcquire::Allocated,
        "room for another small evicts the idle large");
    pool.release(small2D, small, device.destroy());
    pool.release(small2D, again, device.destroy());
    pool.setCapacity(fluidGridBytes(small2D), device.destroy());
    require(pool.statistics().idleBytes <= fluidGridBytes(small2D), "lowering the cap evicts idle sets");
    pool.trim(device.destroy());
    require(pool.statistics().idle == 0 && pool.statistics().idleBytes == 0, "trim empties the pool");
    require(device.destroyed.size() == static_cast<std::size_t>(device.created), "every set destroyed once");
}

void idleLimitAndFailures()
{
    auto device = Device{};
    auto pool = FluidGridPool<FakeGrid>{};
    pool.setIdleLimit(fluidGridBytes(small2D) * 2, device.destroy());
    require(pool.prewarm(small2D, 5, device.allocate()) == 2, "prewarm stops at the idle limit");
    auto grids = std::vector<FakeGrid>(3);
    for (auto& grid : grids) pool.acquire(small2D, grid, device.allocate(), device.destroy());
    for (auto& grid : grids) pool.release(small2D, grid, device.destroy());
    require(pool.statistics().idle == 2 && device.destroyed.size() == 1, "release keeps the idle limit");
    device.fail = true;
    auto failed = FakeGrid{};
    require(pool.acquire(large2D, failed, device.allocate(), device.destroy()) == FluidGridAcquire::Failed &&
            pool.statistics().live == 0,
        "a failed allocation is not live");
    auto live = FakeGrid{};
    require(pool.acquire(small2D, live, device.allocate(), device.destroy()) == FluidGridAcquire::Reused, "reuse needs no device");
    pool.forget(small2D);
    require(pool.statistics().live == 0 && pool.statistics().liveBytes == 0, "forget drops a live set");
}

} // namespace

int main()
{
    try
    {
        keysAndBytes();
        prewarmThenPlayAllocatesNothing();
        capacityEvictsIdleThenDrops();
        idleLimitAndFailures();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fluid grid pool tests passed\n";
    return 0;
}
