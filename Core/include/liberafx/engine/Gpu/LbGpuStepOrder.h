#pragma once

// #574 (docs/design/gpu-children.md §8.2): which GPU systems of a frame step together, and in what order. An engine reports what its systems
// do, in the order it happens: a step, or something that reads or writes the particles between steps (the copy before a step, the mix after
// it). This class answers with runs: one entry alone, or the steps of several systems as one batch (gpu_work::addParticleBatch).
//
// Report only what can be put off until the plan runs. A system whose step is needed at once (its fallback is its topology, constraints,
// events or fields; or its Render Graph follows the step directly) is not reported at all: the engine steps it whenever it likes, because
// systems do not wait for each other.

#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuPool.h"

#include <array>
#include <cstdint>
#include <vector>

namespace liberafx::gpu_batch {

struct StepEntry {
    std::uint64_t system = 0; // any number that only this system has
    bool step = true;         // false: something else that touches its particles
    // Of a step. A system with a fallback, or without a slot in a pool, steps alone.
    Fallback fallback = Fallback::None;
    gpu_pool::Place place;
    std::array<std::uint64_t, 4> textures{}; // numbers of what its four texture slots show now; a batch binds one set of them
};

struct StepRun {
    std::uint32_t first = 0, count = 0; // of StepOrder::entries()
    bool batch = false;                 // else count is 1
};

// The rules:
// - What one system does stays in its order. Systems do not wait for each other: the k-th steps of all systems are one round, each with what
//   its system reported before that step. So a system with a copy and a mix still shares its steps with one that only steps.
// - In a round, steps in one chunk of a pool with the same textures are one batch, by slot. A batch has two systems or more.
// - The entries that are alone come first, then the batches, both in the order in which they were reported.
class StepOrder final {
public:
    // Returns the number of the entry: 0 for the first one since clear.
    LIBERA_RUNTIME_CORE_API auto add(const StepEntry& entry) -> std::uint32_t;
    // Whether something of this system has been reported and not cleared. An engine that has to touch the particles and cannot report it runs
    // everything that waits first; so does one that gives the slot of the system back.
    LIBERA_RUNTIME_CORE_API auto waits(std::uint64_t system) const noexcept -> bool;
    auto empty() const noexcept -> bool { return reported_.empty(); }
    // Everything that was reported, in the order to run it. Valid until the next add, plan or clear.
    LIBERA_RUNTIME_CORE_API auto plan() -> const std::vector<StepRun>&;
    auto entries() const noexcept -> const std::vector<std::uint32_t>& { return entries_; }
    void clear() noexcept { reported_.clear(); }

private:
    struct Reported {
        StepEntry entry;
        std::uint32_t round = 0;
        bool alone = false;
    };
    // They keep their memory: a frame like the last one allocates nothing.
    std::vector<Reported> reported_;
    std::vector<std::uint32_t> order_, entries_;
    std::vector<StepRun> runs_;
};

} // namespace liberafx::gpu_batch
