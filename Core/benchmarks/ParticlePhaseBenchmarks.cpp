// #151: where one CPU particle effect's frame goes. Steps one host at 1/60 s, warms up to the steady state, then
// reports the mean wall time per frame of SpawnableHost::advance and, when built with LIBERAFX_PHASE_TIMERS, of each
// phase of the step (LbPhaseTimers.h). Unlike particle_host_benchmarks the particle count may change (continuous
// emission). Usage: particle_phase_benchmarks <CPU .lfxp> <warmup frames> <frames> [--interpreter]
// #270: --checksum prints, after the frames, a hash of every CPU system's particles (id, position, colour, size bits),
// so two compiles of one effect can be compared bit for bit. #298: the hash covers every measured frame;
// --fixed-step N runs the package at N steps a second and --varying-scale changes the time scale every frame.
// #151: the hash also covers age, lifetime and the published events; each system's stages are listed with their path.
#include "../tests/TestThreads.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../Source/Host/LbPhaseTimers.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <new>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

// Allocations while measuring (operator new of the whole process, counted only between warm-up and the report).
static std::uint64_t allocationCount = 0, allocationBytes = 0;
static bool countAllocations = false;
void* operator new(std::size_t size)
{
    if (countAllocations) { ++allocationCount; allocationBytes += size; }
    if (auto* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc{};
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

int main(int argc, char** argv)
{
    using namespace liberafx;
    try
    {
        // #270 measure: the cost of moving one column word at a chunk width (TSC cycles per word): a copy kernel
        // (one load, one store) and an add (two loads, one add, one store) over 64 columns, as the VM's column steps
        // read and write them. It is the floor of a step's column traffic at that width.
        if (argc >= 3 && std::string(argv[1]) == "--column-floor")
        {
            const auto width = static_cast<std::size_t>(std::stoul(argv[2]));
            constexpr std::size_t kColumns = 64;
            auto scratch = std::vector<float>(kColumns * width, 1.0f);
            auto run = [&](bool add) {
                auto best = 1e30;
                for (auto repeat = 0; repeat < 200; ++repeat)
                {
                    const auto start = phase_timers::cycleCounter();
                    for (auto pass = 0; pass < 16; ++pass)
                        for (auto column = std::size_t{}; column + 2 < kColumns; ++column)
                        {
                            auto* out = scratch.data() + (column + 2) * width;
                            const auto* a = scratch.data() + column * width;
                            const auto* b = scratch.data() + (column + 1) * width;
                            if (add)
                                for (auto p = std::size_t{}; p < width; ++p) out[p] = a[p] + b[p];
                            else
                                for (auto p = std::size_t{}; p < width; ++p) out[p] = a[p];
                        }
                    const auto cycles = static_cast<double>(phase_timers::cycleCounter() - start);
                    best = std::min(best, cycles / (16.0 * (kColumns - 2) * width));
                }
                return best;
            };
            const auto copy = run(false), add = run(true);
            std::cout << "width,copy_cycles_per_word,add_cycles_per_result\n" << width << ',' << copy << ',' << add << '\n';
            return scratch[width] > 1e30f ? 1 : 0;
        }
        if (argc < 4)
            throw std::runtime_error("Usage: particle_phase_benchmarks <CPU .lfxp> <warmup frames> <frames> [--interpreter] "
                                     "[--lanes N] [--per-lane N] [--checksum] [--fixed-step N] [--varying-scale]");
        const auto warmup = std::stoi(argv[2]), frames = std::stoi(argv[3]);
        if (warmup < 0 || frames < 1) throw std::runtime_error("Invalid frame counts.");
        auto options = SpawnableHostOptions{};
        // #151 part 3 / #251: --lanes 1 is one thread; the default is the hardware threads, at most 8, on worker threads
        // the benchmark starts (form B of docs/design/thread-provider.md).
        auto lanes = std::min(8u, std::max(1u, std::thread::hardware_concurrency()));
        auto checksum = false, varyingScale = false;
        auto fixedStep = std::uint32_t{};
        for (auto index = 4; index < argc; ++index)
        {
            const auto option = std::string(argv[index]);
            if (option == "--interpreter") options.cpuParticleBatching = false;
            else if (option == "--checksum") checksum = true;
            else if (option == "--varying-scale") varyingScale = true;
            else if (option == "--fixed-step" && index + 1 < argc) fixedStep = static_cast<std::uint32_t>(std::stoul(argv[++index]));
            else if (option == "--lanes" && index + 1 < argc) lanes = static_cast<std::uint32_t>(std::stoul(argv[++index]));
            else if (option == "--per-lane" && index + 1 < argc) options.cpuParticlesPerLane = static_cast<std::uint32_t>(std::stoul(argv[++index]));
            else throw std::runtime_error("Unknown option.");
        }
        auto stream = std::ifstream(argv[1], std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
        auto package = SpawnablePackage{};
        if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok || package.cpuPrograms.size() < 24)
            throw std::runtime_error("The package does not load or has no CPU system.");
        if (fixedStep != 0) package.fixedStepRate = fixedStep;
        std::uint8_t system[16]{};
        std::memcpy(system, package.cpuPrograms.data() + 8, 16);
        if (lanes == 0 || lanes > kLbMaxThreadLanes) throw std::runtime_error("Invalid lane count.");
        auto gameThreads = test_threads::TestWorkerThreads{lanes - 1};
        options.threads = gameThreads.threads();
        auto host = std::unique_ptr<SpawnableHost>{};
        if (SpawnableHost::create(package, options, host) != Result::Ok || host->advance(0, 0) != Result::Ok)
            throw std::runtime_error("The host does not start.");
        for (auto frame = 1; frame <= warmup; ++frame)
            if (host->advance(frame / 60.0, 1.0 / 60) != Result::Ok) throw std::runtime_error("advance failed");
        // FNV-1a over every system's particles in storage order (the system order of the package), every measured frame.
        auto systems = std::unique_ptr<CpuParticleWorld>{};
        if (checksum && CpuParticleWorld::create(package.cpuPrograms.data(), package.cpuPrograms.size(), nullptr, 0, systems) != Result::Ok)
            throw std::runtime_error("The CPU systems cannot be listed.");
        auto hash = std::uint64_t{14695981039346656037ull};
        auto particles = std::size_t{}, events = std::size_t{};
        const auto hashBytes = [&](const void* data, std::size_t size) {
            for (auto index = std::size_t{}; index < size; ++index)
                hash = (hash ^ static_cast<const unsigned char*>(data)[index]) * 1099511628211ull;
        };
        const auto hashFrame = [&] {
            particles = 0;
            for (auto index = std::size_t{}; index < systems->systemCount(); ++index)
            {
                std::uint8_t id[16]{};
                auto count = std::size_t{};
                if (systems->systemIdAt(index, id) != Result::Ok || host->cpuParticleCount(id, count) != Result::Ok)
                    throw std::runtime_error("A CPU system cannot be read.");
                for (auto particle = std::size_t{}; particle < count; ++particle)
                {
                    auto snapshot = CpuParticleSnapshot{};
                    if (host->cpuParticleAt(id, particle, snapshot) != Result::Ok) throw std::runtime_error("A particle cannot be read.");
                    snapshot.reserved = 0;
                    unsigned char bytes[sizeof(snapshot)];
                    std::memcpy(bytes, &snapshot, sizeof(snapshot));
                    for (const auto byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
                }
                for (auto particle = std::size_t{}; particle < count; ++particle)
                {
                    auto timing = CpuParticleTiming{};
                    if (host->cpuParticleTiming({}, id, particle, timing) != Result::Ok) throw std::runtime_error("A particle's timing cannot be read.");
                    const double clocks[2] = {timing.age, timing.life};
                    hashBytes(clocks, sizeof(clocks));
                }
                particles += count;
            }
            // #151: the events the particles published, in their order.
            auto event = CpuParticleEvent{};
            while (host->popCpuParticleEvent(event))
            {
                hashBytes(&event, sizeof(event));
                ++events;
            }
        };
        phase_timers::totals() = {};
        phase_timers::stepTotals() = {};
        auto total = 0.0;
        countAllocations = true;
        for (auto frame = warmup + 1; frame <= warmup + frames; ++frame)
        {
            if (varyingScale && host->setTimeScale(0.5 + 0.25 * (frame % 7)) != Result::Ok) throw std::runtime_error("The time scale is refused.");
            const auto start = std::chrono::steady_clock::now();
            if (host->advance(frame / 60.0, 1.0 / 60) != Result::Ok) throw std::runtime_error("advance failed");
            total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (checksum) hashFrame();
        }
        countAllocations = false;
        if (checksum)
            std::cout << "# checksum=" << std::hex << hash << std::dec << ",systems=" << systems->systemCount()
                      << ",particles=" << particles << ",events=" << events << '\n';
        auto live = std::size_t{};
        host->cpuParticleCount(system, live);
        std::cout << std::fixed << std::setprecision(4) << "# batching=" << (options.cpuParticleBatching ? "auto" : "disabled")
                  << ",lanes=" << lanes << ",per_lane=" << options.cpuParticlesPerLane << ",warmup_frames=" << warmup << ",frames=" << frames << ",live_particles=" << live
#if defined(LIBERAFX_PHASE_TIMERS)
                  << ",phase_timers=on"
#else
                  << ",phase_timers=off"
#endif
                  << ",allocations_per_frame=" << static_cast<double>(allocationCount) / frames
                  << ",allocated_bytes_per_frame=" << static_cast<double>(allocationBytes) / frames
                  << "\nphase,mean_ms_per_frame,calls_per_frame\nadvance_wall," << total / frames << ",1\n";
        const auto& all = phase_timers::totals();
        for (auto phase = std::size_t{}; phase < phase_timers::kLbPhaseCount; ++phase)
            if (all.calls[phase] != 0)
                std::cout << phase_timers::phaseName(phase) << ',' << all.nanoseconds[phase] / 1e6 / frames << ','
                          << static_cast<double>(all.calls[phase]) / frames << '\n';
        // #151: what each CPU system's Spawn (0) and Update (1) ran on, and the node that kept it off the batch path.
        auto effect = EffectStatistics{};
        auto systemStatistics = std::vector<SystemStatistics>{};
        if (host->statistics(effect, &systemStatistics) != Result::Ok) throw std::runtime_error("No statistics.");
        std::cout << "system,stage,path,batched_runs,interpreted_runs,live_particles,node\n";
        for (auto index = std::size_t{}; index < systemStatistics.size(); ++index)
            for (auto stage = 0u; stage < 2; ++stage)
            {
                const auto& path = systemStatistics[index].stages[stage];
                std::cout << index << ',' << stage << ',' << cpuBatchFallbackName(path.fallback) << ',' << path.batchedRuns << ','
                          << path.interpretedRuns << ',' << systemStatistics[index].particles << ',' << std::hex << std::setfill('0');
                for (const auto byte : path.node) std::cout << std::setw(2) << unsigned{byte};
                std::cout << std::dec << std::setfill(' ') << '\n';
            }
        // Batch value steps (timer builds only), most expensive first: kind (BatchStepKind), op, cycles per frame.
        struct Row { std::size_t kind, op; double cycles, blocks, particles, words; };
        auto rows = std::vector<Row>{};
        const auto& steps = phase_timers::stepTotals();
        for (auto kind = std::size_t{}; kind < phase_timers::kLbStepKinds; ++kind)
            for (auto op = std::size_t{}; op < phase_timers::kLbStepOps; ++op)
                if (steps.blocks[kind][op] != 0)
                    rows.push_back({kind, op, static_cast<double>(steps.cycles[kind][op]) / frames, static_cast<double>(steps.blocks[kind][op]) / frames,
                                    static_cast<double>(steps.particles[kind][op]) / frames, static_cast<double>(steps.words[kind][op]) / frames});
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.cycles > b.cycles; });
        if (!rows.empty()) std::cout << "step_kind,op,kcycles_per_frame,blocks_per_frame,particles_per_frame,column_words_per_frame\n";
        for (const auto& row : rows)
            std::cout << row.kind << ',' << row.op << ',' << row.cycles / 1000 << ',' << row.blocks << ',' << row.particles << ',' << row.words << '\n';
        // #292: per-particle Calls split into gathering the inputs, the node body and writing back, in cycles per
        // particle; the counter's own cost (a back-to-back pair) is printed so it can be taken off each part.
        auto calls = std::vector<std::size_t>{};
        for (auto op = std::size_t{}; op < phase_timers::kLbStepOps; ++op)
            if (steps.callParticles[op] != 0) calls.push_back(op);
        std::sort(calls.begin(), calls.end(), [&](std::size_t a, std::size_t b) {
            return steps.callGather[a] + steps.callBody[a] + steps.callWrite[a] > steps.callGather[b] + steps.callBody[b] + steps.callWrite[b];
        });
        if (!calls.empty())
        {
            auto pair = std::uint64_t{};
            for (auto i = 0; i < 1000; ++i)
            {
                const auto a = phase_timers::cycleCounter();
                pair += phase_timers::cycleCounter() - a;
            }
            std::cout << "counter_pair_cycles," << static_cast<double>(pair) / 1000 << '\n'
                      << "call_op,operation,type_id,particles_per_frame,gather_cycles_per_particle,body_cycles_per_particle,write_cycles_per_particle\n";
        }
        for (const auto op : calls)
        {
            const auto n = static_cast<double>(steps.callParticles[op]);
            std::cout << op << ',';
            if (steps.callOperation[op] == UINT32_MAX) std::cout << "node"; else std::cout << "0x" << std::hex << steps.callOperation[op] << std::dec;
            std::cout << ',';
            for (const auto byte : steps.callTypeId[op]) std::cout << std::hex << std::setw(2) << std::setfill('0') << unsigned{byte};
            std::cout << std::dec << std::setfill(' ') << std::setprecision(1) << ',' << n / frames << ',' << steps.callGather[op] / n << ','
                      << steps.callBody[op] / n << ',' << steps.callWrite[op] / n << std::setprecision(4) << '\n';
        }
        // #270: the value steps by how often their result can change (docs/design/vm-speed.md B).
        if (!rows.empty()) std::cout << "step_changes,kcycles_per_frame,blocks_per_frame\n";
        constexpr const char* kChanges[4] = {"constant", "instance", "frame", "particle"};
        for (auto changes = 0u; changes < 4; ++changes)
            if (steps.classBlocks[changes] != 0)
                std::cout << kChanges[changes] << ',' << static_cast<double>(steps.classCycles[changes]) / frames / 1000 << ','
                          << static_cast<double>(steps.classBlocks[changes]) / frames << '\n';
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
