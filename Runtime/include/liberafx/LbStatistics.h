#pragma once

// #128 / #94 section 6: limits and costs (docs/design/limits-and-costs.md). Statistics of one effect (one
// SpawnableHost) and of its CPU Particle systems, plus the counters that count every drop, truncation and skip.
// Limit ids, classes and counters come from Assets/Limits/Limits.json through LbLimits.generated.h.

#include "liberafx/LbLimits.generated.h"
#include <array>
#include <cstdint>
#include <cstring>

namespace liberafx {

// Same order as the "counters" of Limits.json (static_assert below).
enum class StatisticsCounter : std::uint32_t {
    CpuSpawns = 0,                // spawns beyond a CPU system's capacity
    CpuEvents = 1,                // particle events beyond the event queue
    CpuSignals = 2,               // signals beyond a system's signal queue
    FieldTruncations = 3,         // Field binds that left sources out (Max Sources)
    ParticleFieldTruncations = 4, // Particle Field gathers beyond 65536 particles
    FluidDrops = 5,               // engine: fluids that did not run (fluid memory cap)
    VisibilitySkips = 6,          // engine: render data builds skipped (not visible)
    Count = 7
};
static_assert(static_cast<std::uint32_t>(StatisticsCounter::Count) == limits::kLbCounterCount,
    "StatisticsCounter must follow the counters of Assets/Limits/Limits.json");

// One CPU Particle system, summed over every live scope (effect root and Spawnable instances) that runs it.
struct SystemStatistics final {
    std::array<std::uint8_t, 16> id{};
    std::uint32_t scopes = 0;          // live scopes running the system
    std::uint64_t particles = 0;       // live particles
    std::uint64_t capacity = 0;        // allocated particle slots
    std::uint64_t bytes = 0;           // particle storage bytes
    std::uint64_t droppedSpawns = 0, droppedEvents = 0, droppedSignals = 0; // since the host started, ended scopes too
};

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
