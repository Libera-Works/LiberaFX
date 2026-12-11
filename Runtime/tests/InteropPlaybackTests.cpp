// #139: prepared playback cache and effect world options through the C ABI (liberafx/LbInteropPlayback.h).
#include "liberafx/LbInteropPlayback.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

std::atomic<int> accepted{0};

uint32_t LIBERA_INTEROP_CALL enqueue(void*, LiberaJob job, void* data)
{
    ++accepted;
    std::thread([job, data]() { job(data); }).detach();
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::puts("interop playback: no package given");
        return 77;
    }
    auto file = std::ifstream(argv[1], std::ios::binary);
    require(file.good());
    const auto bytes = std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());

    auto cache = LiberaPreparedCacheHandle{};
    require(libera_prepared_cache_create(&cache) == LIBERA_OK && cache);
    require(libera_prepared_cache_prepare(cache, bytes.data(), bytes.size(), 2, 1, nullptr) == LIBERA_OK);
    auto first = LiberaSpawnableHostHandle{}, second = LiberaSpawnableHostHandle{}, third = LiberaSpawnableHostHandle{};
    require(libera_prepared_cache_acquire(cache, bytes.data(), bytes.size(), 2, 1, nullptr, &first) == LIBERA_OK);
    require(libera_prepared_cache_acquire(cache, bytes.data(), bytes.size(), 2, 1, nullptr, &second) == LIBERA_OK);
    require(first && second && first != second);
    // The pool never grows during play.
    require(libera_prepared_cache_acquire(cache, bytes.data(), bytes.size(), 2, 1, nullptr, &third) != LIBERA_OK && !third);
    require(libera_spawnable_host_advance(first, 1 / 60.0, 1 / 60.0) == LIBERA_OK);
    require(libera_spawnable_host_release(first) == LIBERA_OK);
    require(libera_prepared_cache_acquire(cache, bytes.data(), bytes.size(), 2, 1, nullptr, &third) == LIBERA_OK && third);
    auto compatible = LiberaSpawnableHostHandle{};
    require(libera_prepared_cache_acquire_compatible(cache, bytes.data(), bytes.size(), nullptr, &compatible) ==
        LIBERA_INSUFFICIENT_WORK && !compatible);
    auto other = LiberaSpawnableHostOptions{};
    other.structSize = sizeof(other);
    other.cpuParticleBatching = 0;
    require(libera_prepared_cache_acquire_compatible(cache, bytes.data(), bytes.size(), &other, &compatible) ==
        LIBERA_NOT_READY);
    require(libera_prepared_cache_prepare(cache, bytes.data(), bytes.size(), 1, 1, &other) == LIBERA_OK);
    require(libera_prepared_cache_acquire_compatible(cache, bytes.data(), bytes.size(), &other, &compatible) == LIBERA_OK &&
        compatible);

    // A world on the engine's job system: jobs go through enqueue, results come back joined.
    auto options = LiberaEffectWorldOptions{};
    options.structSize = sizeof(options);
    options.maximumEffects = 8;
    options.workers = 3;
    options.minimumParallelWorkSet = 1;
    options.minimumParallelWork = 0;
    options.enqueue = enqueue;
    auto world = LiberaEffectWorldHandle{};
    require(libera_effect_world_create_ex(&options, &world) == LIBERA_OK && world);
    for (auto frame = 1; frame <= 10; ++frame) {
        LiberaEffectFrame frames[] = {{second, frame / 60.0, 1 / 60.0, 0, 0}, {third, frame / 60.0, 1 / 60.0, 0, 0},
            {compatible, frame / 60.0, 1 / 60.0, 0, 0}};
        require(libera_effect_world_advance(world, frames, 3) == LIBERA_OK);
        for (const auto& entry : frames) require(entry.result == LIBERA_OK);
    }
    auto stats = LiberaEffectWorldStats{};
    stats.structSize = sizeof(stats);
    require(libera_effect_world_stats(world, &stats) == LIBERA_OK && stats.maximumEffects == 8 && stats.workers == 3 &&
        stats.lastEffects == 3);
    require(accepted.load() > 0);
    require(libera_effect_world_release(world) == LIBERA_OK);

    require(libera_spawnable_host_release(second) == LIBERA_OK);
    require(libera_prepared_cache_release(cache) == LIBERA_OK);
    // Hosts acquired before the cache went keep working and return to their own pool.
    require(libera_spawnable_host_advance(third, 11 / 60.0, 1 / 60.0) == LIBERA_OK);
    require(libera_spawnable_host_release(third) == LIBERA_OK);
    require(libera_spawnable_host_release(compatible) == LIBERA_OK);
    std::puts("interop playback: prepared cache, effect world on an engine scheduler");
    return 0;
}
