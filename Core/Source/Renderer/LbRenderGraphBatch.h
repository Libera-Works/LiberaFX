#pragma once
// Batched Render Graph evaluation (#151 fix 2a, docs/design/cpu-particle-speed.md). A Render Graph without
// per-instance state is decoded once into the CPU particle batch plan's column steps (#144 stage 4) and runs over
// blocks of 32 particles with the same kernels, so a block gives the bits the interpreter gives one particle at a
// time. The evaluator (LbRenderGraphEvaluator.cpp) fills the input columns and reads the output columns.
#include "LbRenderGraphInternal.h"
#include "../Particles/LbCpuParticleBatchPlan.h"

#include <vector>

namespace liberafx::render_graph_batch_detail {
// One word of a per-particle input (a Particle or Particle Custom source) that a column holds.
struct LaneInput final {
    std::uint32_t column = 0;
    std::uint32_t input = 0;     // index into RenderGraphProgram::Impl::inputs
    std::uint8_t component = 0;
};

// A Particle or Particle Custom input and its words' columns: lanes[firstLane, endLane). An input no node reads has
// none, but its values are still checked as Instance::setParameter checks them.
struct ParticleInput final {
    std::uint32_t input = 0;
    std::uint32_t firstLane = 0, endLane = 0;
};

struct OutputColumns final {
    std::uint32_t column = 0;    // first column of the output's words
    std::uint32_t offset = 0;    // RenderGraphOutput::offset
    std::uint8_t width = 0;
    std::uint8_t type = 0;       // LbVmType of the output value
};

// #487: the steps by how often their result changes in one evaluate call, each list in program order (docs/design/cpu-particle-speed.md).
// `once`: from nothing of a particle. `shared`: from the values that all particles of a group have in common (RenderParticleGroups).
// `each`: from anything else. `most`: shared and each together, for a call without groups.
struct StepSplit final {
    std::vector<cpu_particle_detail::BatchStep> once, shared, each, most;
    std::vector<std::uint32_t> carried;            // columns with a group's values that `each` or an output reads
    std::vector<ParticleInput> sharedInputs, eachInputs; // particleInputs, by the same rule
};

struct RenderGraphBatch final {
    cpu_particle_detail::ParticleBatchPlan plan;   // plan.uniforms: every constant column word, refilled per call
    cpu_particle_detail::BatchWork work;           // its columns; made by the first block
    std::vector<LaneInput> lanes;                  // sorted by input
    std::vector<ParticleInput> particleInputs;     // in input order
    std::vector<OutputColumns> outputs;            // in RenderGraphProgram::Impl::outputs order
    StepSplit split;
};

// Decodes the program; out is usable only when the result is None.
auto decode(const RenderGraphProgram::Impl& source, RenderGraphBatch& out) -> RenderGraphBatchFallback;

// Runs `steps` of the plan's values over the first `size` lanes; the input columns are filled. Any error: the caller replays the
// block one particle at a time, which reports the interpreter's first error.
// time: what Time nodes give.
auto run(RenderGraphBatch& batch, const std::vector<cpu_particle_detail::BatchStep>& steps, const Instance& instance, float time,
    std::size_t size) noexcept -> Result;
} // namespace liberafx::render_graph_batch_detail
