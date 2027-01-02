// #139: prepared playback cache and effect world options through the C ABI (liberafx/Playback.h).
#include "liberafx/LiberaFX.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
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

// #259: the game's background function: each job on a thread the test (the game) keeps.
std::atomic<int> backgroundJobs{0};
std::vector<std::thread> jobs;
int32_t LIBERA_INTEROP_CALL runInBackground(void*, LiberaParallelTask task, void* context)
{
    ++backgroundJobs;
    jobs.emplace_back([task, context] { task(context, 0); });
    return 1;
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::puts("interop playback: no package given");
        return 77;
    }
    auto file = std::ifstream(argv[1], std::ios::binary);
    require(file.good());
    const auto bytes = std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());

    auto plan = LiberaEffectPlanHandle{};
    require(libera_effect_plan_hold(bytes.data(), bytes.size(), &plan) == LIBERA_OK);

    // #153: a default cache grows its pools in chunks and reports them.
    {
        auto growing = LiberaPreparedCacheHandle{};
        require(libera_prepared_cache_create(&growing) == LIBERA_OK && growing);
        require(libera_prepared_cache_prepare(growing, plan, 2, 1, nullptr) == LIBERA_OK);
        LiberaSpawnableHostHandle hosts[5]{};
        for (auto& host : hosts)
            require(libera_prepared_cache_acquire(growing, plan, 2, 1, nullptr, &host) == LIBERA_OK);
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
        require(libera_prepared_cache_prepare(growing, plan, 2, 1, &other) == LIBERA_INSUFFICIENT_WORK);
        require(libera_prepared_cache_take_refusal(growing) && !libera_prepared_cache_take_refusal(growing) && !libera_prepared_cache_take_refusal(0));
        require(libera_prepared_cache_release(growing) == LIBERA_OK);
    }

    // #259: the game's threads for the pools: growth runs as a job on the game's background function.
    {
        auto threaded = LiberaPreparedCacheHandle{};
        require(libera_prepared_cache_create(&threaded) == LIBERA_OK && threaded);
        auto threads = LiberaThreads{};
        threads.structSize = sizeof(threads) - 8;
        require(libera_prepared_cache_set_threads(threaded, &threads) == LIBERA_INVALID_ARGUMENT);
        threads.structSize = sizeof(threads);
        threads.lanes = 3;
        threads.parallelFor = parallelFor;
        threads.runInBackground = runInBackground;
        require(libera_prepared_cache_set_threads(threaded, &threads) == LIBERA_OK);
        require(libera_prepared_cache_prepare(threaded, plan, 2, 1, nullptr) == LIBERA_OK);
        LiberaSpawnableHostHandle hosts[5]{};
        for (auto& host : hosts)
            require(libera_prepared_cache_acquire(threaded, plan, 2, 1, nullptr, &host) == LIBERA_OK);
        require(backgroundJobs.load() >= 1);
        for (auto host : hosts) require(libera_spawnable_host_release(host) == LIBERA_OK);
        require(libera_prepared_cache_release(threaded) == LIBERA_OK);
        auto pool = LiberaSpawnableHostPoolHandle{};
        auto worker = LiberaWorkerThreadsHandle{};
        require(libera_worker_threads_create(1, &worker) == LIBERA_OK);
        threads.workerThreads = worker; // form B runs background jobs itself: no runInBackground with it
        threads.parallelFor = nullptr;
        require(libera_spawnable_host_pool_create_ex(bytes.data(), bytes.size(), nullptr, &threads, &pool) ==
            LIBERA_INVALID_ARGUMENT);
        threads.runInBackground = nullptr;
        require(libera_spawnable_host_pool_create_ex(bytes.data(), bytes.size(), nullptr, &threads, &pool) ==
            LIBERA_OK && pool);
        require(libera_spawnable_host_pool_release(pool) == LIBERA_OK);
        require(libera_worker_threads_stop(worker) == LIBERA_OK && libera_worker_threads_release(worker) == LIBERA_OK);
        for (auto& job : jobs) job.join();
    }

    auto cache = LiberaPreparedCacheHandle{};
    require(libera_prepared_cache_create(&cache) == LIBERA_OK && cache);
    const auto text = std::string("[limits]\npreparedHostPool = 9\n[tier.Low]\npreparedHostPool = 2\n");
    auto profile = LiberaRuntimeProfileHandle{};
    char said[128];
    require(libera_runtime_profile_parse(text.data(), static_cast<uint32_t>(text.size()), &profile, said, sizeof(said)) == LIBERA_OK);
    require(libera_prepared_cache_use_profile(cache, profile, 200) == LIBERA_INVALID_ARGUMENT);
    require(libera_prepared_cache_use_profile(cache, profile + 1000, 0) == LIBERA_INVALID_HANDLE);
    require(libera_prepared_cache_use_profile(cache, 0, 0) == LIBERA_OK);
    require(libera_prepared_cache_use_profile(cache, profile, 0) == LIBERA_OK); // pools stop at two hosts
    require(libera_runtime_profile_release(profile) == LIBERA_OK);
    require(libera_prepared_cache_prepare(cache, plan, 2, 1, nullptr) == LIBERA_OK);
    auto first = LiberaSpawnableHostHandle{}, second = LiberaSpawnableHostHandle{}, third = LiberaSpawnableHostHandle{};
    require(libera_prepared_cache_acquire(cache, plan, 2, 1, nullptr, &first) == LIBERA_OK);
    require(libera_prepared_cache_acquire(cache, plan, 2, 1, nullptr, &second) == LIBERA_OK);
    require(first && second && first != second);
    // At its maximum the pool refuses instead of growing.
    require(libera_prepared_cache_acquire(cache, plan, 2, 1, nullptr, &third) != LIBERA_OK && !third);
    require(libera_spawnable_host_advance(first, 1 / 60.0, 1 / 60.0) == LIBERA_OK);
    require(libera_spawnable_host_release(first) == LIBERA_OK);
    require(libera_prepared_cache_acquire(cache, plan, 2, 1, nullptr, &third) == LIBERA_OK && third);
    auto compatible = LiberaSpawnableHostHandle{};
    require(libera_prepared_cache_acquire_compatible(cache, plan, nullptr, &compatible) ==
        LIBERA_NOT_READY && !compatible); // full: a plain host (#647)
    auto other = LiberaSpawnableHostOptions{};
    other.structSize = sizeof(other);
    other.cpuParticleBatching = 0;
    require(libera_prepared_cache_acquire_compatible(cache, plan, &other, &compatible) ==
        LIBERA_NOT_READY);
    require(libera_prepared_cache_prepare(cache, plan, 1, 1, &other) == LIBERA_OK);
    require(libera_prepared_cache_acquire_compatible(cache, plan, &other, &compatible) == LIBERA_OK &&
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
        require(libera_effect_world_advance(world, frames, 3, 1 / 60.0) == LIBERA_OK);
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
            status = libera_effect_world_advance(world, frames, 1, 1 / 60.0);
        });
        task.join();
        require(status == LIBERA_OK);
        LiberaEffectFrame frames[] = {{second, 12 / 60.0, 1 / 60.0, 0, 0}};
        require(libera_effect_world_advance(world, frames, 1, 1 / 60.0) == LIBERA_BUSY);
        require(libera_effect_world_claim_owner_thread(world) == LIBERA_OK);
        require(libera_effect_world_advance(world, frames, 1, 1 / 60.0) == LIBERA_OK && frames[0].result == LIBERA_OK);
    }
    require(libera_effect_world_release(world) == LIBERA_OK);

    require(libera_spawnable_host_release(second) == LIBERA_OK);
    require(libera_prepared_cache_release(cache) == LIBERA_OK);
    // Hosts acquired before the cache went keep working and return to their own pool.
    require(libera_spawnable_host_advance(third, 11 / 60.0, 1 / 60.0) == LIBERA_OK);
    require(libera_spawnable_host_release(third) == LIBERA_OK);
    require(libera_spawnable_host_release(compatible) == LIBERA_OK);

    // #135: the pools go with the last handle of the bytes, not with the cache and not with the first handle; there is no limit for their number.
    {
        auto again = LiberaEffectPlanHandle{};
        require(libera_effect_plan_hold(bytes.data(), bytes.size(), &again) == LIBERA_OK && again != plan);
        require(libera_prepared_cache_create(&cache) == LIBERA_OK);
        require(libera_prepared_cache_prepare(cache, nullptr, 1, 1, nullptr) == LIBERA_INVALID_HANDLE);
        for (auto index = 0u; index < 70; ++index) {
            other.eventCapacity = 64 + index;
            require(libera_prepared_cache_prepare(cache, plan, 1, 1, &other) == LIBERA_OK);
        }
        auto pools = LiberaPreparedCacheStats{};
        pools.structSize = sizeof(pools);
        libera_effect_plan_release(plan);
        require(libera_prepared_cache_stats(cache, &pools) == LIBERA_OK && pools.pools == 70);
        require(libera_prepared_cache_acquire_compatible(cache, again, &other, &compatible) == LIBERA_OK);
        libera_effect_plan_release(again);
        require(libera_prepared_cache_stats(cache, &pools) == LIBERA_OK && pools.pools == 0);
        require(libera_spawnable_host_advance(compatible, 1 / 60.0, 1 / 60.0) == LIBERA_OK);
        require(libera_spawnable_host_release(compatible) == LIBERA_OK && libera_prepared_cache_release(cache) == LIBERA_OK);
    }
    std::puts("interop playback: prepared cache, effect world on an engine scheduler");
    return 0;
}
