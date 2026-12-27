// #574 (docs/design/gpu-children.md §8.3): where GPU systems get their particles: chunks, slots, growth, hold time and release.
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPool.h"

#include <cstdio>
#include <vector>

namespace pool = liberafx::gpu_pool;

int main()
{
    const std::uint8_t spawn[] = {1, 2, 3}, update[] = {4, 5}, other[] = {4, 6};
    const pool::Packet packets[] = {{spawn, 3}, {update, 2}}, changed[] = {{spawn, 3}, {other, 2}};
    auto small = pool::Program{256, 256, 8, packets, 2}; // 21 KiB a system
    const auto systemBytes = std::uint64_t{small.capacity} * liberafx::gpu::kLbGpuParticleStrideBytes + small.customWords * 4;
    {
        auto pools = pool::ParticlePools{};
        auto places = std::vector<pool::Place>{};
        auto made = std::vector<std::uint32_t>{};
        for (auto index = 0; index < 130; ++index)
        {
            const auto taken = pools.take(small);
            LIBERAFX_CHECK(taken.place.pool == 0 && taken.newChunk == (taken.place.slot == 0));
            if (taken.newChunk) made.push_back(taken.slots);
            places.push_back(taken.place);
        }
        LIBERAFX_CHECK((made == std::vector<std::uint32_t>{32, 32, 64, 128})); // each as large as all before it
        LIBERAFX_CHECK(pools.totals().pools == 1 && pools.totals().chunks == 4 && pools.totals().slots == 256 && pools.totals().usedSlots == 130);
        LIBERAFX_CHECK(pools.totals().bytes == 256 * systemBytes && pools.totals().usedBytes == 130 * systemBytes);

        // The lowest free slot of the first chunk that has one; it has to be cleared.
        LIBERAFX_CHECK(pools.release(places[40], 1) && pools.release(places[5], 1) && !pools.release(places[5], 1) && !pools.waiting());
        auto again = pools.take(small);
        LIBERAFX_CHECK(!again.newChunk && again.place.chunk == places[5].chunk && again.place.slot == 5);
        again = pools.take(small);
        LIBERAFX_CHECK(!again.newChunk && again.place.chunk == places[40].chunk && again.place.slot == 8);

        // An empty chunk waits; one that is taken again in time stays.
        const auto last = places[128].chunk;
        LIBERAFX_CHECK(pools.release(places[128], 10) && pools.release(places[129], 11) && pools.waiting());
        LIBERAFX_CHECK(pools.trim(12.9).empty());
        for (auto index = 0; index < 2; ++index) LIBERAFX_CHECK(!pools.take(small).newChunk);
        LIBERAFX_CHECK(!pools.waiting() && pools.trim(100).empty());
        LIBERAFX_CHECK(pools.release(places[128], 100) && pools.release(places[129], 100));
        LIBERAFX_CHECK((pools.trim(102) == std::vector<std::uint32_t>{last}) && pools.trim(200).empty());
        LIBERAFX_CHECK(pools.totals().chunks == 3 && pools.totals().allocations == 4 && !pools.release(places[128], 200));
        const auto next = pools.take(small);
        LIBERAFX_CHECK(next.newChunk && next.place.chunk == last && next.slots == 128); // the number is given out again
        for (const auto& place : places) pools.release(place, 300);
        pools.release(next.place, 300);
        LIBERAFX_CHECK(pools.trim(302).size() == 4 && pools.totals().pools == 0 && pools.totals().bytes == 0 && pools.totals().usedBytes == 0);
        LIBERAFX_CHECK(!pools.waiting());
    }
    {
        // A program with other packets has a pool of its own; so has the same one with another size.
        auto pools = pool::ParticlePools{};
        auto twin = small;
        twin.packets = changed;
        const auto a = pools.take(small), b = pools.take(twin);
        twin = small;
        twin.capacity = 512;
        const auto c = pools.take(twin), d = pools.take(small);
        LIBERAFX_CHECK(a.place.pool != b.place.pool && c.place.pool != a.place.pool && c.place.pool != b.place.pool && d.place.pool == a.place.pool);
        LIBERAFX_CHECK(pools.live(a.place.pool) == 2 && pools.live(b.place.pool) == 1 && pools.live(99) == 0);
        LIBERAFX_CHECK(a.place.chunk != b.place.chunk && d.place.chunk == a.place.chunk && d.place.slot == 1);

        // The engine had no memory: nothing is left of the chunk.
        const auto before = pools.totals().allocations;
        twin.capacity = 1024;
        const auto failed = pools.take(twin);
        pools.drop(failed);
        LIBERAFX_CHECK(pools.totals().pools == 3 && pools.totals().chunks == 3 && pools.totals().allocations == before && !pools.waiting());

        // A slot of a chunk that has its buffers is not dropped, also when the chunk was empty.
        LIBERAFX_CHECK(pools.release(b.place, 5));
        twin = small;
        twin.packets = changed;
        const auto old = pools.take(twin);
        LIBERAFX_CHECK(!old.newChunk && old.place.chunk == b.place.chunk);
        pools.drop(old);
        LIBERAFX_CHECK(pools.live(old.place.pool) == 1 && pools.totals().chunks == 3 && pools.totals().allocations == before);
    }
    {
        // A large system gets no place that nobody asked for, and a chunk never needs more than one dispatch or too many bytes.
        auto pools = pool::ParticlePools{};
        auto large = small;
        large.capacity = 100000; // 8 MB a system, 3.2 MB of registers
        auto made = std::vector<std::uint32_t>{};
        for (auto index = 0; index < 100; ++index)
            if (const auto taken = pools.take(large); taken.newChunk) made.push_back(taken.slots);
        LIBERAFX_CHECK((made == std::vector<std::uint32_t>{1, 1, 2, 4, 8, 16, 32, 33, 33}));
        large.registerWords = 60; // 24 MB of registers
        made.clear();
        for (auto index = 0; index < 30; ++index)
            if (const auto taken = pools.take(large); taken.newChunk) made.push_back(taken.slots);
        LIBERAFX_CHECK((made == std::vector<std::uint32_t>{1, 1, 2, 4, 8, 11, 11}));
        large.capacity = 65535 * 64;
        LIBERAFX_CHECK(pools.take(large).slots == 1);
        ++large.capacity;
        LIBERAFX_CHECK(pools.take(large).place.chunk == pool::kLbNone);
        large.capacity = 0;
        LIBERAFX_CHECK(pools.take(large).place.chunk == pool::kLbNone);
    }
    std::puts("GPU particle pools: ok");
    return 0;
}
