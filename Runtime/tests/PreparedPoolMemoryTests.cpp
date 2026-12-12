// #153: what prepared pools hold with the default settings, counted exactly with a counting operator new.
// - A Direct Draw sprite effect (one sprite card) stays a few tens of KiB per host, and its acquire, frames and
//   return allocate nothing once warm.
// - A large package (Fireworks: 13 CPU systems, child templates) prepared with the defaults stays under a bound.
// - The pool's byte estimate tracks the counted bytes, and a shared budget caps what a cache prepares.
#include "CountingAllocator.h"
#include "TestCheck.h"
#include "liberafx/host/LbPreparedPlayback.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace liberafx::prepared_pool_memory_tests
{
namespace counting = counting_allocator;
inline constexpr std::int64_t kLbMiB = 1024 * 1024;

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
    LIBERAFX_CHECK(perHost < 48 * 1024);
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

void largePackage(const std::string &root)
{
    const auto bytes = read(root + "/fireworks/Fireworks.lfxp");
    const auto package = load(bytes);
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    const auto held = prepare(package, pool);
    const auto stats = pool->stats();
    std::printf("Fireworks: %lld bytes for %zu default prepared hosts (estimate %llu)\n", static_cast<long long>(held),
                stats.capacity, static_cast<unsigned long long>(stats.reservedBytes));
    // 2026-12-12 before #153: 256 hosts x 11 MB (2.8 GB); now 16 hosts x about 1.2 MB.
    LIBERAFX_CHECK(held < 48 * kLbMiB);
    LIBERAFX_CHECK(held / static_cast<std::int64_t>(stats.capacity) < 4 * kLbMiB);
    LIBERAFX_CHECK(stats.reservedBytes * 2 > static_cast<std::uint64_t>(held) &&
                   stats.reservedBytes < 2 * static_cast<std::uint64_t>(held));
    pool.reset();

    // A cache budget (the profile's preparedPoolMemoryMiB) caps what is prepared.
    auto cache = host::PreparedPlaybackCache{};
    cache.setLimits(0, 0, 4 * kLbMiB);
    const auto before = counting::liveBytes();
    LIBERAFX_CHECK(cache.prepare(bytes.data(), bytes.size(), SpawnableHostPoolOptions{}) == Result::Ok);
    const auto capped = counting::liveBytes() - before;
    const auto cacheStats = cache.stats();
    std::printf("Fireworks with a 4 MiB budget: %zu hosts, %lld bytes counted, %llu estimated\n", cacheStats.hosts,
                static_cast<long long>(capped), static_cast<unsigned long long>(cacheStats.reservedBytes));
    LIBERAFX_CHECK(cacheStats.pools == 1 && cacheStats.hosts >= 1 && cacheStats.hosts < kLbDefaultPreparedHosts);
    LIBERAFX_CHECK(cacheStats.reservedBytes <= 4u * kLbMiB && cacheStats.memoryBudgetBytes == 4u * kLbMiB);
    // Counted bytes include the package copy and allocator rounding the estimate leaves out.
    LIBERAFX_CHECK(capped < 8 * kLbMiB);
    auto playbacks = std::vector<host::PlaybackHost>(cacheStats.hosts + 1);
    for (auto index = std::size_t{}; index < cacheStats.hosts; ++index)
        LIBERAFX_CHECK(cache.acquire(bytes.data(), bytes.size(), SpawnableHostPoolOptions{}, playbacks[index]) ==
                       Result::Ok);
    LIBERAFX_CHECK(cache.acquire(bytes.data(), bytes.size(), SpawnableHostPoolOptions{}, playbacks.back()) ==
                   Result::InsufficientWork);
    LIBERAFX_CHECK(cache.stats().exhausted == 1);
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
    std::puts("Prepared pools stay within their memory bounds and allocate nothing once warm.");
    return 0;
}
