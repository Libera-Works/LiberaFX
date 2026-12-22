#pragma once
// #151 part 3 (docs/design/cpu-particle-speed.md): lanes for one CPU Particle system's Update. SpawnableHost::advance
// (or EffectWorld's big-effect phase, #251 docs/design/thread-provider.md) sets the lanes of its thread (LaneScope);
// System::updateBatches reads them. A thread without a scope (a task of EffectWorld's small-effect phase, a test)
// runs on one lane, so effect-level and system-level parallelism never nest.
#include "liberafx/engine/Host/LbThreads.h"

#include <cstdint>

namespace liberafx::cpu_particle_parallel {
// Most lanes one system uses (the caller included).
inline constexpr std::uint32_t kLbMaxLanes = kLbMaxThreadLanes;

struct Lanes final {
    Threads threads{};                     // the game's threads (#251); one lane or no parallel-for = serial
    std::uint32_t particlesPerLane = 1024; // live particles a system needs per lane before it uses another one
    std::uint32_t worker = 0;              // #384: which BatchWorks::Worker this thread uses
    auto count() const noexcept -> std::uint32_t { return threads.parallel() ? threads.lanes : 1u; }
};

// The lanes of the calling thread (one lane outside a LaneScope).
auto currentLanes() noexcept -> const Lanes&;

class LaneScope final {
public:
    explicit LaneScope(const Lanes& lanes) noexcept;
    ~LaneScope();
    LaneScope(const LaneScope&) = delete;
    LaneScope& operator=(const LaneScope&) = delete;

private:
    Lanes saved_;
};

using Task = ParallelTask;
// Runs task(context, 0 .. count - 1), each once, on the lanes' threads; returns when all have run.
inline void run(const Lanes& lanes, std::uint32_t count, Task task, void* context) noexcept
{
    parallelFor(lanes.threads, count, task, context);
}
} // namespace liberafx::cpu_particle_parallel
