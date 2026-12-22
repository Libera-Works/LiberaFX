// #309 (docs/design/gpu-live-particles.md §6): the threads of a Spawn dispatch over the spawn ranges only. Core's reference
// of LiberaGpuSpawnThread (GpuParticle.lsl) runs each slot's range once, in order, and nothing else.
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace batch = liberafx::gpu_batch;

namespace {

struct Range {
    std::uint32_t start, count;
};

void check(std::uint32_t capacity, const std::vector<Range>& ranges)
{
    const auto slots = static_cast<std::uint32_t>(ranges.size());
    auto rows = std::vector<std::uint8_t>(std::size_t{slots} * batch::kLbInstanceRows * 16);
    for (auto slot = 0u; slot < slots; ++slot) {
        std::memcpy(rows.data() + std::size_t{slot} * batch::kLbInstanceRows * 16, &ranges[slot].start, 4);
        std::memcpy(rows.data() + std::size_t{slot} * batch::kLbInstanceRows * 16 + 4, &ranges[slot].count, 4);
    }
    auto expected = std::vector<std::uint32_t>{};
    for (auto slot = 0u; slot < slots; ++slot)
        for (auto n = 0u; n < ranges[slot].count && n < capacity; ++n)
            expected.push_back(slot * capacity + (ranges[slot].start + n) % capacity);
    const auto threads = batch::assignSpawnThreads(rows.data(), slots, capacity);
    LIBERAFX_CHECK(threads == expected.size());
    for (auto n = 0u; n < threads; ++n)
        LIBERAFX_CHECK(batch::spawnThread(rows.data(), slots, capacity, n) == expected[n]);
    // The rest of the last group of 64.
    for (auto n = threads; n < threads + 64; ++n)
        LIBERAFX_CHECK(batch::spawnThread(rows.data(), slots, capacity, n) == 0xffffffffu);
}

} // namespace

int main()
{
    check(256, {{0, 0}});
    check(256, {{0, 1}});
    check(256, {{250, 20}});                                          // wraps around the ring
    check(100, {{99, 100}});                                          // the whole ring, not a multiple of 64
    check(8, {{3, 20}});                                              // more than the ring holds: every slot once
    check(256, {{5, 3}, {0, 0}, {0, 0}, {255, 2}, {7, 64}});          // idle slots between
    check(256, {{0, 0}, {0, 0}, {10, 1}, {0, 0}});                    // idle slots at both ends
    check(64, {{0, 64}, {1, 64}, {63, 64}});
    auto many = std::vector<Range>{};
    for (auto slot = 0u; slot < 500; ++slot) many.push_back({slot * 37 % 300, slot * 11 % 7 == 0 ? 0 : slot * 11 % 7});
    check(300, many);
    LIBERAFX_CHECK(batch::spawnThread(nullptr, 0, 256, 0) == 0xffffffffu);
    std::puts("GPU batch: the spawn threads cover every range once.");
}
