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

// #251 form A: the engine's parallel-for (here: the caller and two std::threads).
void LIBERA_INTEROP_CALL parallelFor(void*, uint32_t count, LiberaParallelTask task, void* context)
{
    ++accepted;
    std::atomic<uint32_t> next{0};
    const auto body = [&] { for (auto index = next.fetch_add(1); index < count; index = next.fetch_add(1)) task(context, index); };
    std::thread first(body), second(body);
    body();
    first.join();
    second.join();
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

    // #153: a default cache grows its pools in chunks and reports them.
    {
        auto growing = LiberaPreparedCacheHandle{};
        require(libera_prepared_cache_create(&growing) == LIBERA_OK && growing);
        require(libera_prepared_cache_prepare(growing, bytes.data(), bytes.size(), 2, 1, nullptr) == LIBERA_OK);
        LiberaSpawnableHostHandle hosts[5]{};
        for (auto& host : hosts)
            require(libera_prepared_cache_acquire(growing, bytes.data(), bytes.size(), 2, 1, nullptr, &host) == LIBERA_OK);
        auto stats = LiberaPreparedCacheStats{};
        stats.structSize = sizeof(stats);
        require(libera_prepared_cache_stats(growing, &stats) == LIBERA_OK);
        require(stats.pools == 1 && stats.hosts >= 5 && stats.active == 5 && stats.growths >= 1 && stats.reservedBytes > 0 &&
            !stats.exhausted && !stats.memoryBudgetBytes);
        for (auto host : hosts) require(libera_spawnable_host_release(host) == LIBERA_OK);
        // A budget smaller than one host prepares nothing.
        require(libera_prepared_cache_set_limits(growing, 0, 0, 1) == LIBERA_OK);
        auto other = LiberaSpawnableHostOptions{};
        other.structSize = sizeof(other);
        other.eventCapacity = 64;
        require(libera_prepared_cache_prepare(growing, bytes.data(), bytes.size(), 2, 1, &other) == LIBERA_INSUFFICIENT_WORK);
        require(libera_prepared_cache_release(growing) == LIBERA_OK);
    }

    auto cache = LiberaPreparedCacheHandle{};
    require(libera_prepared_cache_create(&cache) == LIBERA_OK && cache);
    require(libera_prepared_cache_set_limits(cache, 2, 0, 0) == LIBERA_OK); // pools stop at two hosts
    require(libera_prepared_cache_prepare(cache, bytes.data(), bytes.size(), 2, 1, nullptr) == LIBERA_OK);
    auto first = LiberaSpawnableHostHandle{}, second = LiberaSpawnableHostHandle{}, third = LiberaSpawnableHostHandle{};
    require(libera_prepared_cache_acquire(cache, bytes.data(), bytes.size(), 2, 1, nullptr, &first) == LIBERA_OK);
    require(libera_prepared_cache_acquire(cache, bytes.data(), bytes.size(), 2, 1, nullptr, &second) == LIBERA_OK);
    require(first && second && first != second);
    // At its maximum the pool refuses instead of growing.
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

    // A world on the engine's parallel-for (#251 form A): results come back joined.
    auto options = LiberaEffectWorldOptions{};
    options.structSize = sizeof(options);
    options.maximumEffects = 8;
    options.lanes = 3;
    options.minimumParallelWorkSet = 1;
    options.minimumParallelWork = 0;
    options.parallelFor = parallelFor;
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
    // #256 async advance: a task claims the world and advances; the game thread is refused until it claims it back.
    {
        auto status = int32_t{LIBERA_NOT_READY};
        auto task = std::thread([&] {
            if (libera_effect_world_claim_owner_thread(world) != LIBERA_OK) return;
            LiberaEffectFrame frames[] = {{second, 11 / 60.0, 1 / 60.0, 0, 0}};
            status = libera_effect_world_advance(world, frames, 1);
        });
        task.join();
        require(status == LIBERA_OK);
        LiberaEffectFrame frames[] = {{second, 12 / 60.0, 1 / 60.0, 0, 0}};
        require(libera_effect_world_advance(world, frames, 1) == LIBERA_BUSY);
        require(libera_effect_world_claim_owner_thread(world) == LIBERA_OK);
        require(libera_effect_world_advance(world, frames, 1) == LIBERA_OK && frames[0].result == LIBERA_OK);
    }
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
