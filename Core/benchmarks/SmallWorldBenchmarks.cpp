// #281: what one CPU particle world costs a step, apart from its particles. One effect starts `worlds` instances of one
// Spawnable template, each with the same number of particles; the package is changed so that they are born in the first step
// and nothing follows (one CPU system a template; the others keep what they emit). After a warm-up the steps are
//   time    timed: the fastest step in microseconds, the whole advance and the particle part of it (cost timing)
//   count   run one instruction at a time (Windows x64): instructions a world and step, inside CpuParticleWorld::advance
//           and in the rest of the host. SMALL_WORLD_HITS=<file> writes "<rva> <count> <inside>" lines for a symbol map.
// Usage: small_world_benchmarks <package> <signal> <time|count> <worlds,...> <particles,...> [steps] [threads] [first step]
// First step -1: count also what starts the worlds (their signals and the first steps); take steps 1.
// Allocations are counted in both modes; a steady step has none.
#include "../tests/TestThreads.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <vector>
#if defined(_WIN32) && defined(_M_X64)
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#define LIBERAFX_COUNT_INSTRUCTIONS 1
#endif

static std::uint64_t allocations = 0;
void* operator new(std::size_t size)
{
    ++allocations;
    if (auto* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc{};
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

namespace
{
using namespace liberafx;

void check(Result result, const char* what)
{
    if (result == Result::Ok) return;
    std::fprintf(stderr, "%s: result %d\n", what, static_cast<int>(result));
    std::exit(1);
}

#if defined(LIBERAFX_COUNT_INSTRUCTIONS)
struct Count final
{
    std::uint64_t all = 0, inside = 0, entries = 0;
};
Count counted;
volatile bool counting = false;
std::size_t imageBase = 0, imageSize = 0, worldAdvance = 0, returnAddress = 0, entryStack = 0;
std::vector<std::uint32_t> hits[2];

LONG CALLBACK onStep(EXCEPTION_POINTERS* exception)
{
    if (exception->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    auto& context = *exception->ContextRecord;
    if (!counting)
    {
        context.EFlags &= ~0x100u;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (returnAddress == 0 && context.Rip == worldAdvance)
    {
        returnAddress = *reinterpret_cast<const std::size_t*>(context.Rsp);
        entryStack = context.Rsp;
        ++counted.entries;
    }
    else if (returnAddress != 0 && context.Rip == returnAddress && context.Rsp > entryStack) returnAddress = 0;
    ++counted.all;
    if (returnAddress != 0) ++counted.inside;
    if (const auto at = static_cast<std::size_t>(context.Rip) - imageBase; !hits[0].empty() && at < imageSize) ++hits[returnAddress != 0][at];
    context.EFlags |= 0x100u;
    return EXCEPTION_CONTINUE_EXECUTION;
}

void prepareCount()
{
    auto advance = &CpuParticleWorld::advance;
    static_assert(sizeof(advance) == sizeof(worldAdvance));
    std::memcpy(&worldAdvance, &advance, sizeof(worldAdvance));
    imageBase = reinterpret_cast<std::size_t>(GetModuleHandleA(nullptr));
    imageSize = reinterpret_cast<const IMAGE_NT_HEADERS*>(imageBase + reinterpret_cast<const IMAGE_DOS_HEADER*>(imageBase)->e_lfanew)->OptionalHeader.SizeOfImage;
    if (std::getenv("SMALL_WORLD_HITS") != nullptr)
        for (auto& list : hits) list.assign(imageSize, 0);
    AddVectoredExceptionHandler(1, onStep);
}
#endif

auto numbers(const char* text) -> std::vector<std::uint32_t>
{
    auto out = std::vector<std::uint32_t>{};
    for (const char* at = text; *at != 0;)
    {
        char* end = nullptr;
        out.push_back(static_cast<std::uint32_t>(std::strtoul(at, &end, 10)));
        at = *end == ',' ? end + 1 : end;
        if (end == at && *end != 0) break;
    }
    return out;
}

// Every template's first CPU system: its capacity, or more when that many need it, all particles at once, no rate and no Emission total. The payload starts
// with its version and count; a system with its id, capacity, seed, queue, rate, burst, warm-up and emission source.
void setParticles(SpawnablePackage& package, std::uint32_t particles)
{
    for (auto& one : package.templates)
    {
        if (one.cpuPrograms.size() < 80) continue;
        auto* system = one.cpuPrograms.data() + 8;
        auto capacity = std::uint32_t{};
        std::memcpy(&capacity, system + 16, 4);
        capacity = std::max(capacity, particles); // it decides how wide the working columns may get
        std::memcpy(system + 16, &capacity, 4);
        std::memset(system + 28, 0, 8);
        std::memcpy(system + 36, &particles, 4);
        std::memset(system + 48, 0, 16);
    }
}

struct Measured final
{
    double step = 1e30, particles = 1e30;
    std::uint64_t allocations = 0, live = 0;
    std::size_t worlds = 0;
};

auto measure(const std::vector<std::uint8_t>& bytes, const char* signal, bool count, std::uint32_t worlds, std::uint32_t particles,
    int steps, std::uint32_t threads, int first) -> Measured
{
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package), "load");
    setParticles(package, particles);
    auto options = SpawnableHostOptions{};
    options.maxActivePerTemplate = 4096;
    options.memoryBudgetBytesPerTemplate = std::uint64_t{64} << 20;
    options.eventCapacity = 4096;
    options.valuedSignalFiringsPerFrame = 4096; // all worlds start in one frame
    auto workers = test_threads::TestWorkerThreads(threads - 1);
    workers.waitReady();
    if (threads > 1) options.threads = workers.threads();
    auto host = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(std::move(package), options, host), "create");
    auto frame = 0;
    const auto drain = [&] { for (auto event = SpawnableHostEvent{}; host->popEvent(event);) {} };
    const auto advance = [&] {
        check(host->advance(frame / 60.0, frame == 0 ? 0 : 1 / 60.0), "advance");
        ++frame;
        drain();
    };
    advance();
    const double at[3] = {0, 0, 0};
    const auto start = [&] {
        for (auto world = 0u; world < worlds; ++world)
        {
            if (host->fireGameSignal(signal) != Result::Ok) check(host->fireGameSignal(signal, at, 3), "signal");
            if (world % 64 == 63) drain(); // the Spawns of this frame wait as events
        }
    };
    if (first >= 0) start();
    for (auto step = 0; step < first; ++step) advance();
    auto out = Measured{};
    host->setCostTiming(!count); // allocates its totals, so before the allocations are counted
    const auto before = allocations;
#if defined(LIBERAFX_COUNT_INSTRUCTIONS)
    if (count)
    {
        counted = {};
        returnAddress = 0;
        counting = true;
        __writeeflags(__readeflags() | 0x100);
        if (first < 0) start();
        for (auto step = 0; step < steps; ++step) advance();
        counting = false;
    }
    else
#endif
    {
        auto last = host->costTiming();
        for (auto step = 0; step < steps; ++step)
        {
            const auto from = std::chrono::steady_clock::now();
            advance();
            out.step = std::min(out.step, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count());
            const auto now = host->costTiming();
            out.particles = std::min(out.particles, static_cast<double>(now.particlesNs - last.particlesNs) / 1000);
            last = now;
        }
    }
    out.allocations = allocations - before;
    out.worlds = host->activeCount();
    auto statistics = EffectStatistics{};
    check(host->statistics(statistics), "statistics");
    out.live = statistics.cpuParticles;
    return out;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 6)
    {
        std::fprintf(stderr, "small_world_benchmarks <package> <signal> <time|count> <worlds,...> <particles,...> [steps] [threads] [first step]\n");
        return 2;
    }
    auto stream = std::ifstream(argv[1], std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    const auto count = std::string(argv[3]) == "count";
    const auto steps = argc > 6 ? std::atoi(argv[6]) : count ? 2 : 20;
    const auto threads = argc > 7 ? static_cast<std::uint32_t>(std::atoi(argv[7])) : 1u;
    const auto first = argc > 8 ? std::atoi(argv[8]) : 4;
#if defined(LIBERAFX_COUNT_INSTRUCTIONS)
    if (count) prepareCount();
#else
    if (count) return std::fprintf(stderr, "count needs Windows x64\n"), 2;
#endif
    std::printf(count ? "worlds particles live allocations inside/world outside/world inside/particle\n"
                      : "worlds particles live allocations step_us particles_us ns/world ns/particle\n");
    for (const auto worlds : numbers(argv[4]))
        for (const auto particles : numbers(argv[5]))
        {
            const auto one = measure(bytes, argv[2], count, worlds, particles, steps, threads, first);
            if (one.worlds != worlds || one.live != std::uint64_t{worlds} * particles)
                std::printf("(%zu worlds and %llu particles live) ", one.worlds, static_cast<unsigned long long>(one.live));
            std::printf("%6u %5u %8llu %4llu ", worlds, particles, static_cast<unsigned long long>(one.live), static_cast<unsigned long long>(one.allocations));
            const auto runs = static_cast<double>(worlds) * steps, each = std::max(1.0, static_cast<double>(particles));
#if defined(LIBERAFX_COUNT_INSTRUCTIONS)
            if (count)
            {
                const auto inside = static_cast<double>(counted.inside) / runs;
                std::printf("%10.1f %10.1f %8.2f\n", inside, static_cast<double>(counted.all - counted.inside) / runs, inside / each);
                continue;
            }
#endif
            std::printf("%10.2f %10.2f %9.1f %8.2f\n", one.step, one.particles, one.particles * 1000 / worlds, one.particles * 1000 / worlds / each);
        }
#if defined(LIBERAFX_COUNT_INSTRUCTIONS)
    if (const auto* path = std::getenv("SMALL_WORLD_HITS"); path != nullptr && count)
        if (auto* file = std::fopen(path, "w"))
        {
            for (auto inside = 0; inside < 2; ++inside)
                for (auto at = std::size_t{}; at < imageSize; ++at)
                    if (hits[inside][at] != 0) std::fprintf(file, "%zx %u %d\n", at, hits[inside][at], inside);
            std::fclose(file);
        }
#endif
    return 0;
}
