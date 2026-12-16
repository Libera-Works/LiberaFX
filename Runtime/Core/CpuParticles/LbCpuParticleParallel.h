#pragma once
// #151 part 3 (docs/design/cpu-particle-speed.md): lanes for one CPU Particle system's Update. SpawnableHost::advance
// sets the lanes of its thread (LaneScope); System::updateBatches reads them. A thread without a scope (an EffectWorld
// worker, a test) runs on one lane, so instance-level and system-level parallelism never nest.
#include "liberafx/platform/LbJobScheduler.h"

#include <cstdint>

namespace liberafx::cpu_particle_parallel {
// Most lanes one system uses (the caller included); also the most threads of the process-wide pool plus one.
inline constexpr std::uint32_t kLbMaxLanes = 16;

struct Lanes final {
    std::uint32_t count = 1;  // lanes including the calling thread; 1 = serial
    JobScheduler scheduler{}; // engine jobs; null enqueue = the process-wide pool
    std::uint32_t particlesPerLane = 1024; // live particles a system needs per lane before it uses another one
};

// The lanes of the calling thread (count 1 outside a LaneScope).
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

// Lanes for a host option: 0 = automatic (the hardware threads, at most 8), otherwise at most kLbMaxLanes.
auto resolveLanes(std::uint32_t requested) noexcept -> std::uint32_t;

using Task = void (*)(void* context, std::uint32_t task) noexcept;
// Runs task(context, 0 .. count - 1), each once, on up to lanes.count lanes; returns when all have run. The caller
// runs tasks too; helpers are enqueued on the scheduler (or the pool), and a refused enqueue costs only a lane.
void run(const Lanes& lanes, std::uint32_t count, Task task, void* context) noexcept;
} // namespace liberafx::cpu_particle_parallel
