// #153: what prepared pools hold with the default settings, counted exactly with a counting operator new.
// - A Direct Draw sprite effect (one sprite card) stays a few tens of KiB per host, and its acquire, frames and
//   return allocate nothing once warm.
// - A large package (Fireworks: 13 CPU systems, child templates) prepared with the defaults stays under a bound.
// - The pool's byte estimate tracks the counted bytes, and a shared budget caps what a cache prepares.
// - trim gives a grown pool's idle hosts back (hosts in use untouched), the pool grows again afterwards, and the
//   automatic shrinking (trimIfIdle, off unless given seconds) waits for the pool to stay quiet.
// - The pools of an effect go with its last holder, and all of their memory with them.
#include "../CountingAllocator.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <thread>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace liberafx::prepared_pool_memory_tests
{
namespace counting = counting_allocator;
inline constexpr std::int64_t kLbMiB = 1024 * 1024;
// MSVC's checked iterators (Debug) give every container a heap-allocated proxy, which the counting allocator sees:
// 2026-12-14 the direct sprite host counted 23.0 KiB in Release and 25.5 KiB in Debug.
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL > 0
inline constexpr std::int64_t kLbDirectSpriteHostBytes = 28 * 1024;
#else
inline constexpr std::int64_t kLbDirectSpriteHostBytes = 24 * 1024;
#endif

std::vector<std::uint8_t> read(const std::string &path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(stream.good());
    return {std::istreambuf_iterator<char>(stream), {}};
}
SpawnablePackage load(const std::vector<std::uint8_t> &bytes)
{
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}
// Prepares a default pool and returns the counted bytes it holds.
std::int64_t prepare(const SpawnablePackage &package, std::unique_ptr<SpawnableHostPool> &pool)
{
    const auto before = counting::liveBytes();
    LIBERAFX_CHECK(SpawnableHostPool::create(package, SpawnableHostPoolOptions{}, pool) == Result::Ok);
    return counting::liveBytes() - before;
}

std::shared_ptr<host::PreparedPools> heldPools(const std::vector<std::uint8_t> &bytes)
{
    auto plan = std::shared_ptr<const host::EffectPlan>{};
    LIBERAFX_CHECK(host::processEffectPlans().get(bytes.data(), bytes.size(), plan) == Result::Ok);
    return host::PreparedPools::of(plan);
}

void directSprite(const std::string &root)
{
    const auto package = load(read(root + "/direct-sprite.lfxp"));
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    const auto bytes = prepare(package, pool);
    const auto stats = pool->stats();
    LIBERAFX_CHECK(stats.capacity == kLbDefaultPreparedHosts && stats.maximumCapacity == kLbDefaultMaximumPreparedHosts);
    const auto perHost = bytes / static_cast<std::int64_t>(stats.capacity);
    std::printf("direct sprite: %lld bytes per prepared host (estimate %llu)\n", static_cast<long long>(perHost),
                static_cast<unsigned long long>(stats.bytesPerHost));
    // 2026-12-13: 33.8 KiB before the descriptor tables were compacted and the stage bytecode shared; now ~21.4 KiB.
    LIBERAFX_CHECK(perHost < kLbDirectSpriteHostBytes);
    LIBERAFX_CHECK(stats.bytesPerHost * 2 > static_cast<std::uint64_t>(perHost) &&
                   stats.bytesPerHost < 2 * static_cast<std::uint64_t>(perHost));
    // Twelve of sixteen leaves a quarter chunk free, so no background growth starts: steady state allocates nothing.
    auto leases = std::array<SpawnableHostLease, 12>{};
    auto hosts = std::array<SpawnableHost *, 12>{};
    for (auto cycle = 0; cycle < 3; ++cycle)
    {
        const auto allocations = counting::allocations();
        for (auto index = std::size_t{}; index < hosts.size(); ++index)
            LIBERAFX_CHECK(pool->acquire(leases[index], hosts[index]) == Result::Ok);
        for (auto frame = 0; frame < 30; ++frame)
            for (auto *host : hosts) LIBERAFX_CHECK(host->advance(frame / 60.0, frame ? 1 / 60.0 : 0) == Result::Ok);
        for (const auto &lease : leases) LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
        if (cycle) LIBERAFX_CHECK(counting::allocations() == allocations);
    }
    // Bullets beyond the reservation: the pool grows in chunks instead of refusing.
    auto many = std::vector<SpawnableHostLease>(40);
    SpawnableHost *host = nullptr;
    for (auto &lease : many) LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    LIBERAFX_CHECK(pool->stats().capacity >= 40 && pool->stats().growths >= 2 && !pool->stats().exhausted);
    for (const auto &lease : many) LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
}

// Waits for the background thread trim hands freed hosts to.
void waitForLiveBytesBelow(std::int64_t limit)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (counting::liveBytes() >= limit && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    LIBERAFX_CHECK(counting::liveBytes() < limit);
}

void trim(const std::string &root)
{
    const auto bytes = read(root + "/direct-sprite.lfxp");
    const auto package = load(bytes);
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    (void)prepare(package, pool);
    LIBERAFX_CHECK(pool->trim() == Result::Ok && pool->stats().trimmed == 0); // nothing grown: nothing to free
    // A burst of 40 bullets grows the pool; five stay in flight.
    auto leases = std::vector<SpawnableHostLease>(40);
    SpawnableHost *host = nullptr;
    for (auto &lease : leases) LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    for (auto index = std::size_t{5}; index < leases.size(); ++index) LIBERAFX_CHECK(pool->release(leases[index]) == Result::Ok);
    const auto grown = pool->stats();
    LIBERAFX_CHECK(grown.capacity >= 40 && grown.peakHosts == grown.capacity && grown.peakActive == 40 && grown.active == 5);
    // Automatic shrinking waits until the pool has stayed at its starting size for the given time.
    // While playing (or not yet idle long enough) the check allocates nothing.
    const auto quietAllocations = counting::allocations();
    for (auto frame = 0; frame < 60; ++frame)
        LIBERAFX_CHECK(pool->trimIfIdle(0) == Result::Ok && pool->trimIfIdle(30) == Result::Ok);
    LIBERAFX_CHECK(counting::allocations() == quietAllocations);
    LIBERAFX_CHECK(pool->stats().capacity == grown.capacity);
    const auto liveBefore = counting::liveBytes();
    LIBERAFX_CHECK(pool->trim() == Result::Ok);
    const auto trimmed = pool->stats();
    LIBERAFX_CHECK(trimmed.capacity == kLbDefaultPreparedHosts && trimmed.active == 5 && trimmed.available == 11);
    LIBERAFX_CHECK(trimmed.trimmed == grown.capacity - kLbDefaultPreparedHosts);
    LIBERAFX_CHECK(trimmed.reservedBytes < grown.reservedBytes && trimmed.peakHosts == grown.peakHosts);
    const auto freedEstimate = static_cast<std::int64_t>(grown.reservedBytes - trimmed.reservedBytes);
    waitForLiveBytesBelow(liveBefore - freedEstimate / 2);
    std::printf("trim: %zu -> %zu hosts, about %lld KiB returned\n", grown.capacity, trimmed.capacity,
                static_cast<long long>((liveBefore - counting::liveBytes()) / 1024));
    // The hosts in flight are untouched.
    for (auto index = std::size_t{}; index < 5; ++index)
    {
        LIBERAFX_CHECK(pool->lookup(leases[index], host) == Result::Ok);
        LIBERAFX_CHECK(host->advance(0, 0) == Result::Ok && host->advance(1 / 60.0, 1 / 60.0) == Result::Ok);
    }
    // A lease to a freed slot stays invalid; the pool grows again (refilling freed slots first).
    auto again = std::vector<SpawnableHostLease>(30);
    for (auto &lease : again) LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    LIBERAFX_CHECK(pool->stats().capacity >= 35 && pool->stats().active == 35);
    for (const auto &lease : again) LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    for (auto index = std::size_t{}; index < 5; ++index) LIBERAFX_CHECK(pool->release(leases[index]) == Result::Ok);
    LIBERAFX_CHECK(pool->lookup(again.front(), host) == Result::InvalidHandle);
    // keep: a game that knows its usual load keeps that many.
    LIBERAFX_CHECK(pool->trim(20) == Result::Ok && pool->stats().capacity == 20);
    // trimIfIdle frees once nothing above the starting size has been in use for the given time.
    for (auto &lease : again) LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    for (const auto &lease : again) LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    LIBERAFX_CHECK(pool->trimIfIdle(0.05) == Result::Ok && pool->stats().capacity >= 30);
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    LIBERAFX_CHECK(pool->trimIfIdle(0.05) == Result::Ok && pool->stats().capacity == kLbDefaultPreparedHosts);

    // The cache: trim and update reach every pool; update does nothing until idle seconds are set.
    const auto pools = heldPools(bytes);
    auto cache = host::PreparedPlaybackCache{};
    LIBERAFX_CHECK(cache.prepare(pools, SpawnableHostPoolOptions{}) == Result::Ok);
    auto playbacks = std::vector<host::PlaybackHost>(24);
    for (auto &playback : playbacks)
        LIBERAFX_CHECK(cache.acquire(pools, SpawnableHostPoolOptions{}, playback) == Result::Ok);
    playbacks.clear();
    LIBERAFX_CHECK(cache.update() == Result::Ok && cache.stats().hosts >= 24);
    cache.setIdleTrimSeconds(0.01);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    LIBERAFX_CHECK(cache.update() == Result::Ok && cache.stats().hosts == kLbDefaultPreparedHosts);
    LIBERAFX_CHECK(cache.stats().trimmed >= 8 && cache.stats().peakActive == 24);
    LIBERAFX_CHECK(cache.trim() == Result::Ok);

    // #647: a number out of range is taken as the nearest in range; the same numbers find the pool again.
    auto small = host::PreparedPlaybackCache{};
    auto wrong = SpawnableHostPoolOptions{};
    wrong.capacity = 0;
    wrong.preparationWorkers = 99;
    auto playback = host::PlaybackHost{};
    LIBERAFX_CHECK(small.prepare(pools, wrong) == Result::Ok && small.stats().hosts == 1);
    LIBERAFX_CHECK(small.acquire(pools, wrong, playback) == Result::Ok && playback);

    auto full = host::PreparedPlaybackCache{};
    auto one = SpawnableHostPoolOptions{};
    one.capacity = 1;
    // The memory of the pools is the only limit, told once with the name of its setting until clear starts again.
    full.setLimits(0, 0, 1);
    LIBERAFX_CHECK(full.prepare(pools, one) == Result::InsufficientWork);
    const auto *said = full.takeRefusal();
    LIBERAFX_CHECK(said && std::string(said).find("preparedPoolMemoryMiB") != std::string::npos);
    LIBERAFX_CHECK(full.prepare(pools, one) == Result::InsufficientWork && !full.takeRefusal());
    full.clear();
    LIBERAFX_CHECK(full.prepare(pools, one) == Result::InsufficientWork && full.takeRefusal());
}

// #135: the pools belong to the loaded effect, as many as there are effects and settings. They go with its last holder, all of their memory
// with them; a play that is still on its way keeps the one pool of its host.
void poolsOfTheEffect(const std::string &root)
{
    const auto bytes = read(root + "/direct-sprite.lfxp");
    (void)heldPools(bytes); // what the process keeps after the first package
    auto cache = host::PreparedPlaybackCache{};
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 1;
    const auto round = [&](bool playing)
    {
        auto pools = heldPools(bytes);
        auto second = heldPools(bytes); // another asset with the same bytes
        LIBERAFX_CHECK(pools == second);
        for (auto index = std::size_t{}; index < 200; ++index)
        {
            options.host.eventCapacity = 64 + index;
            LIBERAFX_CHECK(cache.prepare(pools, options) == Result::Ok && !cache.takeRefusal());
        }
        LIBERAFX_CHECK(cache.stats().pools == 200);
        auto playback = host::PlaybackHost{};
        if (playing) LIBERAFX_CHECK(cache.acquire(pools, options, playback) == Result::Ok);
        pools.reset();
        LIBERAFX_CHECK(cache.stats().pools == 200);
        second.reset();
        LIBERAFX_CHECK(cache.stats().pools == 0 && host::processEffectPlans().size() == (playing ? 1u : 0u));
        LIBERAFX_CHECK(cache.trim() == Result::Ok && cache.update() == Result::Ok);
        if (!playing) return;
        // Loaded again while the play is on its way: nothing of the old pool is found.
        pools = heldPools(bytes);
        auto other = host::PlaybackHost{};
        LIBERAFX_CHECK(cache.acquire(pools, options, other) == Result::NotReady && !other);
        LIBERAFX_CHECK(playback->advance(0, 0) == Result::Ok && playback->advance(1 / 60.0, 1 / 60.0) == Result::Ok);
    };
    round(true);
    const auto before = counting::liveBytes();
    round(false);
    round(true);
    // Less than one pool: the table of shared program bytes keeps an empty entry of each program that has gone, until it has 64.
    LIBERAFX_CHECK(counting::liveBytes() - before < 1024);
    // A cache that goes takes its pools out of an effect that stays; those of another cache stay.
    const auto pools = heldPools(bytes);
    LIBERAFX_CHECK(cache.prepare(pools, options) == Result::Ok);
    const auto held = counting::liveBytes();
    {
        auto further = host::PreparedPlaybackCache{};
        LIBERAFX_CHECK(further.prepare(pools, options) == Result::Ok && further.stats().pools == 1 && cache.stats().pools == 1);
    }
    LIBERAFX_CHECK(counting::liveBytes() - held < 1024 && cache.stats().pools == 1); // the room of the list stays
    LIBERAFX_CHECK(cache.prepare(nullptr, options) == Result::InvalidArgument && !host::PreparedPools::of(nullptr));
}

void largePackage(const std::string &root)
{
    const auto bytes = read(root + "/fireworks/Fireworks.lfxp");
    const auto package = load(bytes);
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    const auto held = prepare(package, pool);
    const auto stats = pool->stats();
    std::printf("Fireworks: %lld bytes for %zu default prepared hosts (estimate %llu)\n", static_cast<long long>(held),
                stats.capacity, static_cast<unsigned long long>(stats.reservedBytes));
    // 2026-12-12 before #153: 256 hosts x 11 MB (2.8 GB); then 16 hosts x about 1.2 MB; 2026-12-13 (compact
    // descriptor tables, shared bytecode, Read By ID / Nearby / Path indexes only when used) about 0.7 MB; since the
    // program is read once for all effects of a package (#384) about 0.11 MB.
    LIBERAFX_CHECK(held < 16 * kLbMiB);
    LIBERAFX_CHECK(held / static_cast<std::int64_t>(stats.capacity) < kLbMiB / 4);
    LIBERAFX_CHECK(stats.reservedBytes * 2 > static_cast<std::uint64_t>(held) &&
                   stats.reservedBytes < 2 * static_cast<std::uint64_t>(held));
    pool.reset();

    // A cache budget (the profile's preparedPoolMemoryMiB) caps what is prepared.
    const auto pools = heldPools(bytes);
    auto cache = host::PreparedPlaybackCache{};
    cache.setLimits(0, 0, kLbMiB / 2);
    const auto before = counting::liveBytes();
    LIBERAFX_CHECK(cache.prepare(pools, SpawnableHostPoolOptions{}) == Result::Ok);
    const auto capped = counting::liveBytes() - before;
    const auto cacheStats = cache.stats();
    std::printf("Fireworks with a budget of half a MiB: %zu hosts, %lld bytes counted, %llu estimated\n", cacheStats.hosts,
                static_cast<long long>(capped), static_cast<unsigned long long>(cacheStats.reservedBytes));
    LIBERAFX_CHECK(cacheStats.pools == 1 && cacheStats.hosts >= 1 && cacheStats.hosts < kLbDefaultPreparedHosts);
    LIBERAFX_CHECK(cacheStats.reservedBytes <= kLbMiB / 2 && cacheStats.memoryBudgetBytes == kLbMiB / 2);
    // Counted bytes include the package copy and allocator rounding the estimate leaves out.
    LIBERAFX_CHECK(capped < 4 * kLbMiB);
    auto playbacks = std::vector<host::PlaybackHost>(cacheStats.hosts + 1);
    for (auto index = std::size_t{}; index < cacheStats.hosts; ++index)
        LIBERAFX_CHECK(cache.acquire(pools, SpawnableHostPoolOptions{}, playbacks[index]) ==
                       Result::Ok);
    LIBERAFX_CHECK(cache.acquire(pools, SpawnableHostPoolOptions{}, playbacks.back()) ==
                   Result::NotReady);
    LIBERAFX_CHECK(cache.stats().exhausted == 1);
    // #647 a player asks for any host that fits: a full pool is no error, it plays on an ordinary one.
    LIBERAFX_CHECK(cache.acquireCompatible(pools, SpawnableHostPoolOptions{}.host, playbacks.back()) ==
                   Result::NotReady && !playbacks.back());
    LIBERAFX_CHECK(cache.stats().exhausted == 2);
}

// #153 survey of what a prepared host held at a maximum size although it did not use it (2026-12-14, per host of
// a default pool, Release): per-particle VMs carried the root's two 512-byte Point Set count arrays and a VM for a
// stage the shared VM runs (Field Noise Sphere 3.4 MB -> 1.5 MB); every host kept its own copy of a static
// procedural Point Set plus the Point Attributes scratch (Logo Morph 4.1 MB -> 0.8 MB); spawn queues reserved 256
// capture lanes a command (Fireworks 2.3 MB -> 0.34 MB). Each host also plays a few frames.
void survey(const std::string &root)
{
    struct Case final
    {
        const char *path;
        std::int64_t perHostBound;
    };
    const Case cases[] = {
        {"/samples/FieldNoiseSphere.lfxp", 2 * kLbMiB},
        {"/samples/CpuLogoMorph.lfxp", 3 * kLbMiB / 2},
        {"/samples/Fireworks.lfxp", kLbMiB},
    };
    for (const auto &item : cases)
    {
        const auto package = load(read(root + item.path));
        auto pool = std::unique_ptr<SpawnableHostPool>{};
        const auto held = prepare(package, pool);
        const auto perHost = held / static_cast<std::int64_t>(pool->stats().capacity);
        std::printf("%s: %lld bytes per prepared host\n", item.path, static_cast<long long>(perHost));
        LIBERAFX_CHECK(perHost < item.perHostBound);
        auto lease = SpawnableHostLease{};
        SpawnableHost *host = nullptr;
        LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
        for (auto frame = 0; frame < 30; ++frame)
            LIBERAFX_CHECK(host->advance(frame / 60.0, frame ? 1 / 60.0 : 0) == Result::Ok);
        LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    }
}
// #384: Current Phase chooses a stage's plan, and the plans of each phase have working columns of their own. In its first
// life a pooled effect, and then a group of three instances, enters Loop and End for the first time: that allocates nothing.
void phaseChange(const std::string &root)
{
    const auto package = load(read(root + "/batch/CpuPhase.lfxp"));
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    (void)prepare(package, pool);
    for (const auto instances : {0, 3})
    {
        auto lease = SpawnableHostLease{};
        SpawnableHost *host = nullptr;
        LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
        for (auto frame = 0; frame < 90; ++frame)
        {
            const auto before = counting::allocations();
            if (frame > 0 && frame <= instances) LIBERAFX_CHECK(host->fireGameSignal("start") == Result::Ok);
            if (frame == 40) LIBERAFX_CHECK(host->fireGameSignal(instances ? "groupLoop" : "loop") == Result::Ok);
            if (frame == 60) LIBERAFX_CHECK(host->fireGameSignal(instances ? "groupEnd" : "end") == Result::Ok);
            LIBERAFX_CHECK(host->advance(frame / 60.0, frame ? 1 / 60.0 : 0) == Result::Ok);
            for (auto event = SpawnableHostEvent{}; host->popEvent(event);) {}
            // Alone no frame allocates; instances do while they start and when their particles need more slots.
            const auto changed = (frame >= 40 && frame < 44) || (frame >= 60 && frame < 64);
            if (instances == 0 || changed) LIBERAFX_CHECK(counting::allocations() == before);
        }
        LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    }
}
} // namespace liberafx::prepared_pool_memory_tests

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::puts("prepared pool memory: no fixture root given");
        return 77;
    }
    liberafx::prepared_pool_memory_tests::directSprite(argv[1]);
    liberafx::prepared_pool_memory_tests::largePackage(argv[1]);
    liberafx::prepared_pool_memory_tests::trim(argv[1]);
    liberafx::prepared_pool_memory_tests::poolsOfTheEffect(argv[1]);
    liberafx::prepared_pool_memory_tests::survey(argv[1]);
    liberafx::prepared_pool_memory_tests::phaseChange(argv[1]);
    std::puts("Prepared pools stay within their memory bounds and allocate nothing once warm.");
    return 0;
}
