#pragma once

// #151: per-phase wall time of a CPU particle step, for benchmarks only. Compiled in only with
// LIBERAFX_PHASE_TIMERS (CMake option of the same name; never in shipped builds), so it costs nothing otherwise.
// Phases nest: a host advance contains the world advance, which contains each system's tick and its parts.
// Single-threaded accumulation: enable it only in single-threaded benchmark runs.

#include <cstddef>
#include <cstdint>

#if defined(LIBERAFX_PHASE_TIMERS)
#include <chrono>
#if defined(_M_X64) || defined(__x86_64__)
#define LIBERAFX_PHASE_TIMERS_TSC 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#endif
#endif

namespace liberafx::phase_timers
{
enum class Phase : std::uint8_t
{
    HostAdvance,   // SpawnableHost::advance, everything
    WorldAdvance,  // CpuParticleWorld::advance
    SystemTick,    // System::tick
    Inputs,        // tick: rate, matrices, bound inputs, start-of-step snapshots
    Update,        // tick: the Update stage of every live particle (batch or interpreter), deaths included
    Emission,      // tick: how many to spawn, slot reservation
    Spawn,         // tick: Spawn (and the newborns' Update) of this step's births
    Finish,        // tick: constraints, the active index list
    BatchValues,   // batch path: the value kernels of a block (inside Update or Spawn)
    BatchCommands, // batch path: the per-particle commands (stage output writes, Signal commands)
    // #276: the Spawnable instance loop (SpawnableHost::Impl::advanceInstanceLoop), per instance
    InstanceSetup,    // quality, time context, live captures and the CPU world's prepare (one pool call)
    InstanceCpuStep,  // its CPU world's signal delivery (the advance itself runs in the group)
    InstanceIdle,     // endInstanceIfIdle
    InstanceEvaluate, // GeneratorPool::evaluate: the instance's Effect Graph
    InstancePump,     // the pump after the instance
    CpuGroup,         // #264: a template's recorded CPU world advances
    // #276: the frame boundary (SpawnableHost::Impl::advanceFrameBoundary)
    FrameEvaluate,    // root graph, its CPU world and the instance loop (the instance phases above inside)
    FrameDispatch,    // scheduled routes and deferred signals
    FramePump,        // the pump after the instance loop
    FrameEnd,         // auto-end, owner-destroy notices and finishing retired instances
    InstanceCaptures, // inside InstanceSetup: the live inputs read from the owner and applied
    SpawnCaptures,    // a new instance's captured and live inputs, read from its owner at its Spawn event
    // #276 step 3 measure: inside InstanceEvaluate
    EvaluateVm,       // Instance::evaluate (the node loop) run from Instance::run
    EvaluateLogical,  // Instance::run's logical instruction pass after the node loop
    EvaluateSignals,  // GeneratorPool::evaluate: dispatchGeneratedSignals
    EvaluateNodes,    // calls only: nodes the node loop ran (no time)
    // #298: the World Field work around the particle steps, once a frame (a host on its own, or an EffectWorld)
    FieldCapture,       // every source, published Field, fluid and grid into the frame
    FieldLingerStep,    // the lingering wind: spread and fade
    FieldLingerDeposit, // the lingering wind: the published Fields' push
    FieldBind,          // every consumer's bindings (the three below inside)
    FieldBindLinger,    // a Collect Libera Fields' block of lingering wind
    FieldBindPoints,    // a Collect Libera Particles' points, grid and memory
    FieldSimulation,    // Simulation Fields: the velocity grid's step
    FieldUnbind,        // dropping the bindings after the advance
    Count
};

inline constexpr auto kLbPhaseCount = static_cast<std::size_t>(Phase::Count);

struct Totals
{
    std::uint64_t nanoseconds[kLbPhaseCount]{};
    std::uint64_t calls[kLbPhaseCount]{};
};

// Batch value steps by (step kind, VM op or custom node): time-stamp counter cycles (steady-clock nanoseconds off
// x86-64) and blocks.
inline constexpr std::size_t kLbStepKinds = 16, kLbStepOps = 1024;
struct StepTotals
{
    std::uint64_t cycles[kLbStepKinds][kLbStepOps]{};
    std::uint64_t blocks[kLbStepKinds][kLbStepOps]{};
    // #270 measure: particles evaluated (the sum of block sizes) and column words read and written (inputs and result,
    // times particles), to split a step's cost into per-block dispatch, column traffic and arithmetic.
    std::uint64_t particles[kLbStepKinds][kLbStepOps]{};
    std::uint64_t words[kLbStepKinds][kLbStepOps]{};
    // #270: by the step's change class (cpu_particle_detail::ValueChange: constant, instance, frame, particle).
    std::uint64_t classCycles[4]{};
    std::uint64_t classBlocks[4]{};
    // #292: per-particle Calls (kind Call) by the same key: cycles gathering the inputs from the columns (and setting
    // the current particle), in the node body, and checking and writing the outputs back; the Core particle operation
    // (Callback::operation, or UINT32_MAX for another node) and the node's type id, to name the row.
    std::uint64_t callGather[kLbStepOps]{};
    std::uint64_t callBody[kLbStepOps]{};
    std::uint64_t callWrite[kLbStepOps]{};
    std::uint64_t callParticles[kLbStepOps]{};
    std::uint32_t callOperation[kLbStepOps]{};
    std::uint8_t callTypeId[kLbStepOps][16]{};
};

inline auto cycleCounter() noexcept -> std::uint64_t
{
#if defined(LIBERAFX_PHASE_TIMERS_TSC)
    return __rdtsc();
#elif defined(LIBERAFX_PHASE_TIMERS)
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#else
    return 0;
#endif
}

#if !defined(LIBERA_RUNTIME_CORE_API)
#define LIBERA_RUNTIME_CORE_API
#endif
#if defined(LIBERAFX_PHASE_TIMERS)
// Out of line (LbSpawnableHostAdvance.cpp), so a host module that links Core as a library reads Core's counters.
LIBERA_RUNTIME_CORE_API auto totals() noexcept -> Totals&;
LIBERA_RUNTIME_CORE_API auto stepTotals() noexcept -> StepTotals&;
#else
inline auto totals() noexcept -> Totals&
{
    static auto value = Totals{};
    return value;
}
inline auto stepTotals() noexcept -> StepTotals&
{
    static auto value = StepTotals{};
    return value;
}
#endif

inline auto phaseName(std::size_t phase) noexcept -> const char*
{
    constexpr const char* names[kLbPhaseCount] = {
        "host_advance", "world_advance", "system_tick", "inputs", "update", "emission", "spawn", "finish",
        "batch_values", "batch_commands", "instance_setup", "instance_cpu_step", "instance_idle", "instance_evaluate",
        "instance_pump", "cpu_group", "frame_evaluate", "frame_dispatch", "frame_pump", "frame_end",
        "instance_captures", "spawn_captures", "evaluate_vm", "evaluate_logical", "evaluate_signals",
        "evaluate_nodes", "field_capture", "field_linger_step", "field_linger_deposit", "field_bind",
        "field_bind_linger", "field_bind_points", "field_simulation", "field_unbind"};
    return phase < kLbPhaseCount ? names[phase] : "?";
}

#if defined(LIBERAFX_PHASE_TIMERS)
class Scope final
{
public:
    explicit Scope(Phase phase) noexcept : phase_(phase), start_(std::chrono::steady_clock::now()) {}
    ~Scope() { stop(); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    // Ends the phase early (a phase that ends before the enclosing block does).
    void stop() noexcept
    {
        if (stopped_) return;
        stopped_ = true;
        const auto elapsed = std::chrono::steady_clock::now() - start_;
        auto& all = totals();
        all.nanoseconds[static_cast<std::size_t>(phase_)] +=
            static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
        ++all.calls[static_cast<std::size_t>(phase_)];
    }

private:
    Phase phase_;
    std::chrono::steady_clock::time_point start_;
    bool stopped_ = false;
};
#else
class Scope final
{
public:
    explicit Scope(Phase) noexcept {}
    void stop() noexcept {}
};
#endif
} // namespace liberafx::phase_timers
