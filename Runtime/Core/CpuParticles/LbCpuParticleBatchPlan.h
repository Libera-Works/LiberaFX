#pragma once
// CPU particle batch plan (#144 stage 4, docs/design/vm-typed-values.md "Batch (SoA)"). A stage whose program has
// no per-particle state is decoded once into steps over SoA columns: `scratch[column * kLbBatchLanes + particle]`.
// Every step computes the same float operations in the same order as the interpreter, so a block of particles gives
// the interpreter's bits. Values run instruction by instruction for the block, then the Signal commands run per
// particle in dispatch order. Any value error replays the block in the interpreter, which decides the first error.
#include "liberafx/LbVfxRuntime.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace liberafx::cpu_particle_detail {
inline constexpr std::size_t kLbBatchLanes = 32;
// Upper bound of the plan's columns (values, constants and call buffers): 4096 × 32 lanes × 4 bytes = 512 KiB.
inline constexpr std::uint32_t kLbBatchMaxColumns = 4096;

enum class BatchStepKind : std::uint8_t {
    Table,         // a VM table operation (op = LbVmOp)
    Time,          // the stage's evaluation time: the particle's age as float
    Curve,         // F-Curve sample (aux = first key, auxCount = key count; one input or none for the age)
    Attribute,     // particle reads (op = particle operation 0x10..0x18)
    LifetimeColor, // fused lifetime colour (particle operation 0x49)
    Call,          // a stateless custom parameter node called per particle (also particle operations with `current`)
    CallBatch      // a custom node's functionBatch entry over the block
};

// #270 (docs/design/vm-speed.md B): how often a step's result can change, from its inputs: a value made only from
// constants never changes; from the step's bound inputs (Emitter Matrix rows, named Particle Inputs) once per step;
// anything that reads the particle (or an impure call), per particle. A step's class is the most frequent of its inputs.
enum class ValueChange : std::uint8_t { Constant, Instance, Frame, Particle, Count };

struct BatchStep final {
    BatchStepKind kind = BatchStepKind::Table;
    ValueChange changes = ValueChange::Particle;
    std::uint16_t op = 0;
    std::uint32_t node = 0;        // program node index
    std::uint32_t output = 0;      // first output column
    std::uint32_t firstInput = 0;  // into ParticleBatchPlan::inputs / inputTypes
    std::uint8_t inputCount = 0;
    std::uint32_t aux = 0, auxCount = 0;
};

// Signal commands of the stage entry, in dispatch order. Operations are the particle Signal operations
// (0x20 position .. 0x27 custom, 0x98 location write).
struct BatchCommand final {
    std::uint8_t operation = 0;
    std::uint32_t node = 0;
    std::uint32_t firstInput = 0;
    std::uint8_t inputCount = 0;
};

// A constant column word the stage's bound inputs (package io kind 0: the Emitter Matrix rows, named Particle
// Inputs) overwrite once per step. `word` indexes the program's constant pool, where the interpreter's
// setUnconnectedParameter writes the same value into its defaults.
struct BatchUniform final {
    std::uint32_t column = 0;
    std::uint32_t word = 0;
};

struct ParticleBatchPlan final {
    static constexpr std::size_t batchSize = kLbBatchLanes;
    bool enabled = false;
    // Refilled by System::refreshBatchInputs at the start of every step, before any block runs.
    std::vector<BatchUniform> uniforms;
    // The step's injection failed: every block fails with it, so the interpreter replays and reports it in order.
    Result uniformStatus = Result::Ok;
    std::vector<BatchStep> values;
    std::vector<BatchCommand> commands;
    std::vector<std::uint32_t> inputs;     // first column of each input
    std::vector<std::uint8_t> inputTypes;  // LbVmType of each input
    std::vector<float> callConstants;      // per Call step: the packed input defaults (aux = offset)
    std::uint32_t columns = 0;
    std::vector<float> scratch;            // columns × batchSize; constant columns are filled when built
    const CustomNodeBinding* bindings = nullptr;
    const std::uint8_t* curves = nullptr;  // the program's CURV keys
    // Statistics for tests: lifetime-colour chains folded into one step.
    std::uint32_t fusedLifetimeColors = 0;
    // #151: every call is a particle callback or a Core built-in, so blocks may run on several threads at once (a
    // host's own custom node may not be thread-safe).
    bool threadSafe = true;

    auto column(std::uint32_t index) noexcept -> float* { return scratch.data() + std::size_t{index} * batchSize; }
    auto column(std::uint32_t index) const noexcept -> const float* { return scratch.data() + std::size_t{index} * batchSize; }
    // Allocates count columns; false past kLbBatchMaxColumns. May throw std::bad_alloc.
    auto allocate(std::uint32_t count, std::uint32_t& first) -> bool
    {
        if (count > kLbBatchMaxColumns - columns) return false;
        first = columns;
        columns += count;
        scratch.resize(std::size_t{columns} * batchSize);
        return true;
    }
    // Columns that hold a constant in every lane. May throw std::bad_alloc.
    auto constant(const float* words, std::uint32_t count, std::uint32_t& first) -> bool
    {
        if (!allocate(count, first)) return false;
        for (auto word = 0u; word < count; ++word)
            for (auto lane = std::size_t{}; lane < batchSize; ++lane) column(first + word)[lane] = words[word];
        return true;
    }
    void addCommand(std::uint8_t operation, std::uint32_t node, std::uint32_t inputColumn, std::uint8_t type)
    {
        commands.push_back({operation, node, static_cast<std::uint32_t>(inputs.size()), 1});
        inputs.push_back(inputColumn);
        inputTypes.push_back(type);
    }
};
} // namespace liberafx::cpu_particle_detail
