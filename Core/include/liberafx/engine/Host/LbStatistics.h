#pragma once

// #128 / #94 section 6: limits and costs (docs/design/limits-and-costs.md). Statistics of one effect (one
// SpawnableHost) and of its CPU Particle systems, plus the counters that count every drop, truncation and skip.
// Limit ids, classes and counters come from Editor/Assets/Limits/Limits.json through LbLimits.generated.h.

#include "liberafx/engine/Host/LbLimits.generated.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

// Same order as the "counters" of Limits.json (static_assert below).
enum class StatisticsCounter : std::uint32_t {
    CpuSpawns = 0,                // spawns beyond a CPU system's capacity
    CpuEvents = 1,                // Event Points beyond what a system keeps in a step
    CpuSignals = 2,               // signals beyond a system's signal queue
    FieldTruncations = 3,         // Field binds that left sources out (Max Sources)
    ParticleFieldTruncations = 4, // Particle Field gathers beyond 65536 particles
    FluidDrops = 5,               // engine: fluids that did not run (fluid memory cap)
    VisibilitySkips = 6,          // engine: render data builds skipped (not visible)
    QualityStopSpawns = 7,        // spawns dropped while their Spawnable Group is stopped at the quality tier (#231, #254)
    SignalValueRejects = 8,       // signal firings with a value rejected over the per-frame limit (#257)
    GroupInstanceRejects = 9,     // spawns left out: the Spawnable Group ran as many instances as it may (#376)
    GroupMemoryRejects = 10,      // spawns left out: the Spawnable Group's instances use all the memory they may (#376)
    SignalPropertyDrops = 11,     // Output Signals that came without Output Properties: too many were unread (#290)
    RendererMissing = 12,         // engine: draws whose project renderer is not registered, once per scope instance (#302)
    GpuEventSpawns = 13,          // engine: children of GPU Event Points beyond the reader's capacity in one step (#399)
    Count = 14
};
static_assert(static_cast<std::uint32_t>(StatisticsCounter::Count) == limits::kLbCounterCount,
    "StatisticsCounter must follow the counters of Editor/Assets/Limits/Limits.json");

// #151: why a CPU Particle stage (Spawn or Update) ran on the interpreter instead of the batch path (blocks of 32
// particles over columns, docs/design/cpu-particle-speed.md). None: the last step ran on the batch path. The values
// are the C ABI's LIBERA_CPU_BATCH_FALLBACK_* (liberafx/Statistics.h); names: cpuBatchFallbackName.
enum class CpuBatchFallback : std::uint8_t {
    None = 0,             // batch path
    NotRun = 1,           // the stage has not run yet (or has no Signal entry)
    Disabled = 2,         // the host turned batching off (comparisons, LiberaSpawnableHostConfig.cpuParticleBatching = 0)
    GameIo = 3,           // a Game I/O port whose value the plan cannot place
    EnumSelect = 4,       // an Enum Select whose choice is neither a literal nor Current Phase
    Logical = 5,          // a Logical node the batch path does not take (Loop Clock, Signal Capture, Previous Value with a Reset)
    BranchGuard = 6,      // a node in a branch chosen by neither a literal nor Current Phase
    StatefulNode = 7,     // another node with per-particle state
    CustomNodeState = 8,  // a custom node with state, set-up or clean-up
    ParticleRead = 9,     // a particle operation the batch path does not take (one with shared state)
    Operation = 10,       // a VM operation without a block kernel
    SignalFlow = 11,      // a Signal node the batch path does not take, or a flow of more than 256 commands
    BoundCustomInput = 12,// a Particle Input bound to a custom node's input
    Columns = 13,         // the plan needs more than 4096 columns
    OutOfMemory = 14,
    SpawnNeedsUpdate = 15,// Spawn runs in blocks only when Update does
    Events = 16,          // this step delivered particle events or signals into the system
    ValueError = 17,      // a block failed (non-finite value, lane error): the system stays on the interpreter
    TimeContext = 18,     // the step's time or quality was refused by the stage VM
    Count = 19
};

inline const char* cpuBatchFallbackName(CpuBatchFallback value) noexcept
{
    switch (value) {
    case CpuBatchFallback::None: return "batch";
    case CpuBatchFallback::NotRun: return "notRun";
    case CpuBatchFallback::Disabled: return "disabled";
    case CpuBatchFallback::GameIo: return "gameIo";
    case CpuBatchFallback::EnumSelect: return "enumSelect";
    case CpuBatchFallback::Logical: return "logical";
    case CpuBatchFallback::BranchGuard: return "branchGuard";
    case CpuBatchFallback::StatefulNode: return "statefulNode";
    case CpuBatchFallback::CustomNodeState: return "customNodeState";
    case CpuBatchFallback::ParticleRead: return "particleRead";
    case CpuBatchFallback::Operation: return "operation";
    case CpuBatchFallback::SignalFlow: return "signalFlow";
    case CpuBatchFallback::BoundCustomInput: return "boundCustomInput";
    case CpuBatchFallback::Columns: return "columns";
    case CpuBatchFallback::OutOfMemory: return "outOfMemory";
    case CpuBatchFallback::SpawnNeedsUpdate: return "spawnNeedsUpdate";
    case CpuBatchFallback::Events: return "events";
    case CpuBatchFallback::ValueError: return "valueError";
    case CpuBatchFallback::TimeContext: return "timeContext";
    case CpuBatchFallback::Count: break;
    }
    return "unknown";
}

// #264: how the CPU particle worlds of one Spawnable template's instances advanced together (a group): on the game's
// threads (None), or one after another and why. The values are the C ABI's LIBERA_CPU_GROUP_FALLBACK_*; names:
// cpuGroupFallbackName.
enum class CpuGroupFallback : std::uint8_t {
    None = 0,              // the group's worlds advanced on the game's threads
    NotRun = 1,            // no group of two or more instance worlds has advanced yet
    Disabled = 2,          // the host turned instance groups off (comparisons): each world advances in the instance loop
    OneThread = 3,         // the game gave no threads (or one): one after another
    Small = 4,             // too few live particles to be worth more than one thread (instanceGroupParticlesPerTask)
    ProjectCustomNode = 5, // a stage binds a project custom node not declared worker-safe (node = its type id)
    PhaseTimers = 6,       // a LIBERAFX_PHASE_TIMERS build (benchmarks): its timers are single-threaded
    Count = 7
};

inline const char* cpuGroupFallbackName(CpuGroupFallback value) noexcept
{
    switch (value) {
    case CpuGroupFallback::None: return "threads";
    case CpuGroupFallback::NotRun: return "notRun";
    case CpuGroupFallback::Disabled: return "disabled";
    case CpuGroupFallback::OneThread: return "oneThread";
    case CpuGroupFallback::Small: return "small";
    case CpuGroupFallback::ProjectCustomNode: return "projectCustomNode";
    case CpuGroupFallback::PhaseTimers: return "phaseTimers";
    case CpuGroupFallback::Count: break;
    }
    return "unknown";
}

// #264: the instance groups of the last advance that ran one (NotRun until one has). The reason is that frame's most
// telling one (a project custom node first, then
// phase timers, one thread, few particles, then the game's threads).
struct CpuGroupPath final {
    CpuGroupFallback fallback = CpuGroupFallback::NotRun;
    std::array<std::uint8_t, 16> node{}; // ProjectCustomNode: the custom node's type id
    std::uint32_t worlds = 0;            // instance worlds of the largest group in the last frame
    std::uint32_t lanes = 0;             // threads the largest group ran on (1 = one after another)
    std::uint64_t groups = 0;            // groups of two or more worlds since the host started
    std::uint64_t serialGroups = 0;      // of those, the ones that ran one after another
};

// One stage's path: the reason of its last step and the program node that caused it (zero when no single node does).
struct CpuStagePath final {
    CpuBatchFallback fallback = CpuBatchFallback::NotRun;
    std::array<std::uint8_t, 16> node{};
    std::uint64_t batchedRuns = 0;     // particle evaluations on the batch path since the scope started
    std::uint64_t interpretedRuns = 0; // particle evaluations on the interpreter
    std::uint32_t lanes = 0;           // threads the last step's batched Update ran on (#151 part 3; 0 = not batched)
};

// One CPU Particle system, summed over every live scope (effect root and Spawnable instances) that runs it.
struct SystemStatistics final {
    std::array<std::uint8_t, 16> id{};
    std::uint32_t scopes = 0;          // live scopes running the system
    std::uint64_t particles = 0;       // live particles
    std::uint64_t capacity = 0;        // allocated particle slots
    std::uint64_t bytes = 0;           // particle storage bytes
    std::uint64_t droppedSpawns = 0, droppedEvents = 0, droppedSignals = 0; // since the host started, ended scopes too
    // #151: Spawn (0) and Update (1). The reason comes from the first live scope that ran the stage; the run counts
    // are summed over live scopes.
    std::array<CpuStagePath, 2> stages{};
};

// #376: the Spawnable Group that left out the most spawns at one of its two limits since the host started.
struct InstanceLimitReport final {
    std::array<std::uint8_t, 16> containerId{};
    std::uint64_t rejected = 0;
    std::uint64_t limit = 0;  // instances, or bytes when `memory`
    bool memory = false;
};
// The warning about it (#647). group: its name. setting: the engine's own setting that lowers this limit, as its user reads it.
LIBERA_RUNTIME_CORE_API auto instanceLimitText(const InstanceLimitReport& report, std::string_view group, std::string_view setting) -> std::string;

// An engine collects its numbers of an effect, and looks for losses to warn about, at the latest after this time (SpawnableHost::takeStatisticsTurn).
inline constexpr double kLbStatisticsSeconds = 0.25;

// What only the engine knows, replaced by each report (gauges of the last frame).
struct EngineStatistics final {
    std::uint64_t gpuCapacity = 0;   // GPU particle slots allocated
    std::uint64_t gpuBytes = 0;      // GPU buffers and textures owned by the effect (particles, fluids)
    std::uint64_t gpuTimeNs = 0;     // GPU time of the last frame (valid only when gpuTimeValid)
    std::uint64_t vertices = 0;      // vertices Libera built in the last frame (ribbons, metaballs)
    std::uint64_t renderBytes = 0;   // CPU-side render data (instance buffers, meshes)
    std::uint64_t instances = 0;     // sprite and model instances submitted in the last frame
    bool gpuTimeValid = false;
};

struct EffectStatistics final {
    std::uint32_t systems = 0;       // distinct CPU Particle systems with a live scope
    std::uint32_t scopes = 0;        // live scopes with CPU Particle worlds
    std::uint64_t cpuParticles = 0, cpuCapacity = 0, cpuBytes = 0;
    std::uint64_t advanceCount = 0;  // advances measured
    std::uint64_t advanceLastNs = 0, advanceMaxNs = 0, advanceTotalNs = 0; // CPU time of SpawnableHost::advance
    EngineStatistics engine{};
    std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)> counters{};
    // #251 (thread-provider.md §6a/§6b): what the effect world schedules this effect by: the work estimate, the
    // package's compiled cost weight (0 = none), and the measured effect-world advance time (EWMA, ns; 0 until measured).
    std::uint64_t scheduleWork = 0, scheduleWeight = 0, scheduleCostNs = 0;
    CpuGroupPath instanceGroups{}; // #264
};

// The registry entry of a limit id (null when unknown).
inline const limits::LimitEntry* findLimit(const char* id) noexcept
{
    if (!id) return nullptr;
    for (const auto& entry : limits::kLbLimits)
        if (std::strcmp(entry.id, id) == 0) return &entry;
    return nullptr;
}

inline const char* limitClassName(limits::LimitClass value) noexcept
{
    switch (value) {
    case limits::LimitClass::Temporary: return "temporary limit";
    case limits::LimitClass::Guard: return "feature not available yet";
    case limits::LimitClass::Constraint: return "real constraint";
    }
    return "limit";
}

// The counter's registry entry; its limit is the one a warning cites ("[limit cpu-particle-capacity: real constraint]").
inline const limits::CounterEntry& counterEntry(StatisticsCounter counter) noexcept
{
    return limits::kLbCounters[static_cast<std::uint32_t>(counter) % limits::kLbCounterCount];
}

} // namespace liberafx
