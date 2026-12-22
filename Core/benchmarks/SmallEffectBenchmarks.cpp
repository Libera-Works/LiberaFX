// #153: the per-instance cost of many small effects (one effect per bullet). Prepares a pool of hosts for one package,
// then repeats acquire -> advance frames -> return for every host, and prints bytes per host (at rest and while
// playing), per-frame CPU time per host, acquire/return time per host and the allocations each phase made.
// Bytes and allocations come from a counting global operator new (exact for Core, which allocates only through it).
// LIBERAFX_TRACE_ALLOC=<bytes> prints the preparation's allocations of at least that size, LIBERAFX_TRACE_FRAMES=1
// every allocation of the last cycle's frames (with call stacks in a LIBERAFX_TRACE_STACKS RelWithDebInfo build).
// LIBERAFX_TRACE_LIVE=<bytes> (that build only) prints what the prepared pool still holds, grouped by call site.
#include "../tests/CountingAllocator.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::small_effect_benchmark
{
using Clock = std::chrono::steady_clock;
double microseconds(Clock::time_point start)
{
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}
void check(Result status, const char *what)
{
    if (status != Result::Ok)
        throw std::runtime_error(std::string(what) + ": native result " + std::to_string(static_cast<int>(status)));
}
struct Phase final
{
    double microseconds = 0;
    std::uint64_t allocations = 0;
};
} // namespace liberafx::small_effect_benchmark

int main(int argc, char **argv)
{
    using namespace liberafx;
    using namespace small_effect_benchmark;
    namespace counting = counting_allocator;
    try
    {
#ifndef NDEBUG
        throw std::runtime_error("Use a Release build.");
#endif
        if (argc < 3)
            throw std::runtime_error("Usage: small_effect_benchmarks <.lfxp> <instances> [frames=60] [cycles=3] "
                                     "[initialCapacity=instances] [growthChunk=0]");
        const auto instances = static_cast<std::size_t>(std::stoul(argv[2]));
        const auto frames = argc > 3 ? std::stoi(argv[3]) : 60;
        const auto cycles = argc > 4 ? std::stoi(argv[4]) : 3;
        const auto initial = argc > 5 ? static_cast<std::size_t>(std::stoul(argv[5])) : instances;
        const auto chunk = argc > 6 ? static_cast<std::size_t>(std::stoul(argv[6])) : 0;
        if (!instances || frames < 1 || cycles < 1) throw std::runtime_error("Invalid arguments.");
        auto stream = std::ifstream(argv[1], std::ios::binary);
        if (!stream) throw std::runtime_error("Missing package.");
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});

        auto leases = std::vector<SpawnableHostLease>(instances);
        auto hosts = std::vector<SpawnableHost *>(instances);
        const auto baseBytes = counting::liveBytes();
        auto package = SpawnablePackage{};
        check(loadSpawnablePackage(bytes.data(), bytes.size(), package), "load");
        auto options = SpawnableHostPoolOptions{};
        options.capacity = initial;
        options.maximumCapacity = std::max(instances, initial);
        options.growthChunk = chunk;
        auto pool = std::unique_ptr<SpawnableHostPool>{};
        const auto packageBytes = counting::liveBytes() - baseBytes;
        if (const char *trace = std::getenv("LIBERAFX_TRACE_ALLOC")) counting::gTraceBytesAtLeast = std::stoul(trace);
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
        if (const char *live = std::getenv("LIBERAFX_TRACE_LIVE")) counting::gLiveSitesAtLeast = std::stoul(live);
#endif
        auto start = Clock::now();
        check(SpawnableHostPool::create(package, options, pool), "prepare");
        const auto prepareUs = microseconds(start);
        counting::gTraceBytesAtLeast = 0;
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
        if (counting::gLiveSitesAtLeast)
        {
            counting::printLiveSites(4, 25);
            counting::gLiveSitesAtLeast = 0;
        }
#endif
        const auto restBytes = counting::liveBytes() - baseBytes - packageBytes;
        const auto restStats = pool->stats();

        std::vector<Phase> acquire, frame, firstFrame, release;
        auto activeBytes = std::int64_t{};
        auto checksum = std::size_t{};
        const auto delta = 1.0 / 60.0;
        for (auto cycle = 0; cycle <= cycles; ++cycle) // cycle 0 warms up (and grows the pool when asked to)
        {
            auto allocations = counting::allocations();
            start = Clock::now();
            for (auto index = std::size_t{}; index < instances; ++index)
                check(pool->acquire(leases[index], hosts[index]), "acquire");
            const auto acquired = Phase{microseconds(start), counting::allocations() - allocations};

            allocations = counting::allocations();
            start = Clock::now();
            for (auto *host : hosts) check(host->advance(0, 0), "first advance");
            const auto first = Phase{microseconds(start), counting::allocations() - allocations};

            allocations = counting::allocations();
            start = Clock::now();
            if (cycle == cycles && std::getenv("LIBERAFX_TRACE_FRAMES")) counting::gTraceBytesAtLeast = 1;
            for (auto step = 1; step <= frames; ++step)
                for (auto *host : hosts) check(host->advance(step * delta, delta), "advance");
            counting::gTraceBytesAtLeast = 0;
            const auto advanced = Phase{microseconds(start) / frames, (counting::allocations() - allocations)};
            activeBytes = counting::liveBytes() - baseBytes - packageBytes;
            auto statistics = EffectStatistics{};
            check(hosts.front()->statistics(statistics), "statistics");
            checksum += statistics.cpuParticles;

            allocations = counting::allocations();
            start = Clock::now();
            for (const auto &lease : leases) check(pool->release(lease), "release");
            const auto released = Phase{microseconds(start), counting::allocations() - allocations};
            if (cycle)
            {
                acquire.push_back(acquired);
                firstFrame.push_back(first);
                frame.push_back(advanced);
                release.push_back(released);
            }
        }
        const auto stats = pool->stats();
        const auto perHost = [&](double value) { return value / static_cast<double>(instances); };
        std::cout << std::fixed << std::setprecision(3) << "# package=" << argv[1] << " instances=" << instances
                  << " frames=" << frames << " cycles=" << cycles << " initial_capacity=" << restStats.capacity
                  << " final_capacity=" << stats.capacity << " growths=" << stats.growths
                  << " cpu_particles_first_host=" << checksum / cycles << '\n';
        std::cout << "package_bytes," << packageBytes << '\n';
        std::cout << "prepare_us_per_host," << perHost(prepareUs) << '\n';
        std::cout << "bytes_per_host_at_rest," << perHost(static_cast<double>(restBytes)) << '\n';
        std::cout << "bytes_per_host_active," << perHost(static_cast<double>(activeBytes)) << '\n';
        std::cout << "pool_estimate_bytes_per_host," << stats.bytesPerHost << '\n';
        const auto print = [&](const char *name, const std::vector<Phase> &samples)
        {
            auto low = samples.front().microseconds, high = low;
            auto allocations = std::uint64_t{};
            for (const auto &sample : samples)
            {
                low = std::min(low, sample.microseconds);
                high = std::max(high, sample.microseconds);
                allocations = std::max(allocations, sample.allocations);
            }
            std::cout << name << "_us_per_host," << perHost(low) << ',' << perHost(high) << ",max_allocations,"
                      << allocations << '\n';
        };
        print("acquire", acquire);
        print("first_advance", firstFrame);
        print("frame", frame);
        print("release", release);
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
