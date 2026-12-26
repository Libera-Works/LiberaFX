#pragma once
// CPU particle batch plan (#144 stage 4, docs/design/vm-typed-values.md "Batch (SoA)"). A stage whose program has
// no per-particle state is decoded once into steps over SoA columns: `scratch[column * width + particle]`.
// Every step computes the same float operations in the same order as the interpreter, so a block of particles gives
// the interpreter's bits. Values run instruction by instruction for the block, then the Signal commands run per
// particle in dispatch order. The kernels put a wrong value right where they find it (#581,
// Vm/LbValueRules.h); a block with one that they cannot is run by the interpreter, and the next one goes on here.
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "../Vm/LbLogicalNodes.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace liberafx::cpu_particle_detail {
inline constexpr std::size_t kLbBatchLanes = 32;
// #270 D: the widest chunk a plan runs at once. Commands and error replay still go by 32-particle blocks.
inline constexpr std::uint32_t kLbBatchMaxWidth = 1024;
// The chunk is the widest power of two whose columns fit in this many bytes (a share of L2).
inline constexpr std::size_t kLbBatchChunkBytes = 256 * 1024;
// Upper bound of the plan's columns (values, constants and call buffers): 4096 × 32 lanes × 4 bytes = 512 KiB.
inline constexpr std::uint32_t kLbBatchMaxColumns = 4096;

// #151: no mask column (a command every particle runs; a Compare whose Signal goes nowhere).
inline constexpr std::uint32_t kLbNoMask = 0xffffffffu;
// #500: the number of an own attribute (ParticleStorage::custom) is not a constant of the program that a particle has.
inline constexpr std::uint32_t kLbNoOwnAttribute = 0xffffffffu;
// Commands a plan may hold; a Signal flow that needs more stays on the interpreter.
inline constexpr std::size_t kLbBatchMaxCommands = 256;

enum class BatchStepKind : std::uint8_t {
    Table,         // a VM table operation (op = LbVmOp)
    Time,          // #389 the time of the system's owner, one value for the step
    Curve,         // F-Curve sample (aux = first key, auxCount = key count; one input, or none for the owner's time)
    Attribute,     // particle reads (op = particle operation 0x10..0x18; 0x19, an own attribute's number: aux = which)
    Call,          // a stateless custom parameter node called per particle (also particle operations with `current`)
    CallBatch,     // a custom node's functionBatch entry over the block
    OwnerPhase,    // #316 the phase of the system's owner (op 0: Current Phase, 1: Phase Time)
    Compare,       // #151 a Compare node (op = its operation, aux = mask column or kLbNoMask, auxCount = condition + 1)
    Gate,          // #151 a gate's number and working columns from its stored state (aux = gate)
    GateSignal,    // #151 a Signal that reaches a gate (aux = gateSignals): the new number, the masks of what it sends
    BranchClock,   // #151 Branch Time (aux = clock)
    Temporal       // #151 a node of Previous Value (aux = temporals)
};

// #270 (docs/design/vm-speed.md B): how often a step's result can change, from its inputs: a value made only from
// constants never changes; from the step's bound inputs (Emitter Matrix rows, named Particle Inputs) or its owner's phase once
// per step;
// anything that reads the particle (or an impure call), per particle. A step's class is the most frequent of its inputs.
enum class ValueChange : std::uint8_t { Constant, Instance, Frame, Particle, Count };

struct BatchStep final {
    BatchStepKind kind = BatchStepKind::Table;
    ValueChange changes = ValueChange::Particle;
    std::uint16_t op = 0;
    std::uint32_t node = 0;        // program node index
    std::uint32_t output = 0;      // first output column
    std::uint32_t outputWords = 0; // output columns
    std::uint32_t firstInput = 0;  // into ParticleBatchPlan::inputs / inputTypes
    std::uint8_t inputCount = 0;
    bool inputsFinite = false;     // #270: every input word is finite whenever the step runs (see decodeBatch)
    bool forSelect = false;        // #359: kLbInstructionForSelect, a wrong value is told only when a Select chose it
    std::uint32_t aux = 0, auxCount = 0;
    std::uint32_t table = 0xffffffffu; // #270: a Curve's CLUT table, or none (its keys)
};

// Signal commands, in dispatch order: first those Compare nodes send, then the stage entry's. #151: one with a `mask`
// column runs for the particles whose mask is not 0. Operations are the particle Signal operations (0x20 position .. 0x27
// own attribute, 0x28 Emit Event, 0x98 location write).
struct BatchCommand final {
    std::uint8_t operation = 0;
    std::uint32_t node = 0;
    std::uint32_t firstInput = 0;
    std::uint8_t inputCount = 0;
    std::uint32_t mask = kLbNoMask;
    std::uint32_t attribute = kLbNoOwnAttribute; // #500: Set Custom, which of the particle's own numbers it writes
};

// #151: a command that publishes an output Signal of the stage (Game I/O); firstInput indexes BatchExtras::signalOutputs.
inline constexpr std::uint8_t kLbPublishSignal = 0xFE;

// #151: an output Property of the stage (Game I/O), published for every particle after its Signals. `input` indexes
// ParticleBatchPlan::inputs.
struct Io;
struct BatchOutput final {
    const Io* io = nullptr;
    std::uint32_t input = 0;
};

// A constant column word the stage's bound inputs (package io kind 0: the Emitter Matrix rows, named Particle
// Inputs) overwrite once per step. `word` indexes the program's constant pool, where the interpreter's
// setUnconnectedParameter writes the same value into its defaults.
struct BatchUniform final {
    std::uint32_t column = 0;
    std::uint32_t word = 0;
    // #437: the entry of the Emitter Matrix (row * 4 + column) it holds, or kLbNoEmitterEntry.
    static constexpr std::uint32_t kLbNoEmitterEntry = 16;
    std::uint32_t emitterEntry = kLbNoEmitterEntry;
};

// #151: a Logical node whose state changes while Signals run (And, Or, Signal to Number, Quality Branch). The Gate step
// fills its working columns and the GateSignal steps change them in place, in dispatch order. And, Or: the inputs that
// arrived (bits) and whether it has sent in this step; Latch, Quality: the number; Counter: whether a Reset arrived, and the
// Signals since. `state`: ParticleStorage::logical in Update, or none.
struct BatchGate final {
    std::uint32_t node = 0;
    GateSettings settings{};
    std::uint32_t number = 0;   // the column of its number before any Signal
    std::uint32_t working = 0;  // two columns
    std::uint32_t state = kLbNoMask;
};
struct BatchGateSignal final {
    std::uint32_t gate = 0;
    std::uint8_t slot = 0;
    std::uint32_t sent = kLbNoMask; // the mask of the particles it reaches, or all
    std::uint32_t before = 0;       // the number's column before it
    std::uint32_t masks = 0;        // a column per branch: the particles the gate then sends for
};

// #151: the clock a Branch Time node reads: how long the branch `guard` has run for the particle. `runs`: whether it runs
// in this plan. Update keeps it in ParticleStorage::clocks; a Spawn stage runs once, at 0.
struct BatchClock final {
    std::uint32_t guard = 0;
    bool runs = false;
};

// #151: a node of Previous Value. `state`: the first of 1 + width columns of ParticleStorage::logical (whether there was an
// evaluation, then its input), or none in Spawn, which runs once. `input`: the input's first column.
struct BatchTemporal final {
    std::uint32_t node = 0;
    TemporalSettings settings{};
    std::uint32_t input = 0;
    std::uint32_t state = kLbNoMask;
};

// #151: the parts of a plan that most stages do not have. Every prepared host pays for the plan's own size, so these are
// allocated only for a stage that has one.
struct BatchExtras final {
    std::vector<BatchClock> clocks;
    std::vector<BatchTemporal> temporals;
    // What the stage publishes (Game I/O), in the interpreter's order.
    std::vector<BatchOutput> outputs;
    std::vector<const Io*> signalOutputs;
    std::size_t publishes = 0;             // entries a particle can publish
    // Whether the block's values leave something for the next step besides the Compare nodes and gates.
    auto keepsValues() const noexcept -> bool { return !clocks.empty() || !temporals.empty(); }
};
inline const BatchExtras kLbNoBatchExtras{};

struct ParticleBatchPlan final {
    static constexpr std::size_t batchSize = kLbBatchLanes;
    bool enabled = false;
    bool spawnStage = false; // a Spawn stage runs once: it keeps nothing for a next step
    // Refilled by System::refreshBatchInputs at the start of every step, before any block runs.
    std::vector<BatchUniform> uniforms;
    // #270: `values` starts with the steps whose result every particle shares: `constantSteps` read only constants,
    // the next `frameSteps` also this step's bound inputs. They run for one particle and their result fills the columns
    // later steps and commands read (`sharedColumns`: the constants' first), for at least as many particles as the block
    // has (BatchWork::constantsFilled, frameFilled).
    std::size_t constantSteps = 0, frameSteps = 0;
    std::vector<std::uint32_t> sharedColumns;
    std::size_t constantColumns = 0;
    std::vector<BatchStep> values;
    std::vector<BatchCommand> commands;
    // #151: the first `generated` commands are sent by Compare nodes; `masks` are their mask columns. When
    // `generatedFirst` a block may run them for all its particles before the entry's commands: they can fail only on
    // their inputs, which are checked first, and only they emit events.
    std::size_t generated = 0;
    bool generatedFirst = false;
    std::vector<std::uint32_t> masks;
    std::uint32_t emits = 0;               // Emit Event commands
    std::vector<BatchGate> gates;
    std::uint32_t gateStates = 0;          // columns of ParticleStorage::logical, those of branches that do not run too
    std::vector<BatchGateSignal> gateSignals;
    bool entryMasked = false;              // a gate decides about a command of the entry's
    // #151: program nodes of the Compare nodes that remember their last condition. Update keeps it in
    // ParticleStorage::conditions, from the output columns `conditionColumns`; a Spawn stage runs once, from false.
    // A node in a branch that does not run has no column (kLbNoMask): it keeps its condition.
    std::vector<std::uint32_t> conditionNodes, conditionColumns;
    // #151: what few stages have, or null. Only decodeBatch and decodePhases change it.
    std::shared_ptr<BatchExtras> extras;
    auto extra() const noexcept -> const BatchExtras& { return extras ? *extras : kLbNoBatchExtras; }
    auto addExtras() -> BatchExtras&
    {
        if (!extras) extras = std::make_shared<BatchExtras>();
        return *extras;
    }
    std::vector<std::uint32_t> inputs;     // first column of each input
    std::vector<std::uint8_t> inputTypes;  // LbVmType of each input
    std::vector<float> callConstants;      // per Call step: the packed input defaults (aux = offset)
    std::uint32_t columns = 0;
    std::vector<float> initial;            // what each column starts with: the constant columns' numbers, else 0
    const CustomNodeBinding* bindings = nullptr;
    const std::uint8_t* curves = nullptr;  // the program's CURV keys
    const std::uint8_t* curveLuts = nullptr;  // #270: the program's CLUT payload
    // #151: every call is a particle callback or a Core built-in, so blocks may run on several threads at once (a
    // host's own custom node may not be thread-safe).
    bool threadSafe = true;

    // The widest chunk a system may run (#270 D); BatchWork's columns are as wide as the system runs now.
    std::uint32_t maxWidth = kLbBatchLanes;

    // Allocates count columns; false past kLbBatchMaxColumns. May throw std::bad_alloc.
    auto allocate(std::uint32_t count, std::uint32_t& first) -> bool
    {
        if (count > kLbBatchMaxColumns - columns) return false;
        first = columns;
        columns += count;
        initial.resize(columns);
        return true;
    }
    // Columns that hold a constant in every lane. May throw std::bad_alloc.
    auto constant(const float* words, std::uint32_t count, std::uint32_t& first) -> bool
    {
        if (!allocate(count, first)) return false;
        std::copy_n(words, count, initial.begin() + first);
        return true;
    }
    void addCommand(std::uint8_t operation, std::uint32_t node, std::uint32_t inputColumn, std::uint8_t type)
    {
        commands.push_back({operation, node, static_cast<std::uint32_t>(inputs.size()), 1, kLbNoMask, kLbNoOwnAttribute});
        inputs.push_back(inputColumn);
        inputTypes.push_back(type);
    }
};

// #384: what a plan needs while it runs, and nothing after it: the columns and the lists of the chunk being formed. One
// thread uses it at a time; the worlds of a group take turns with it (BatchWorks, LbCpuParticleTables.h).
struct BatchWork final {
    const ParticleBatchPlan* plan = nullptr;
    std::vector<float> scratch;            // columns × width
    std::uint32_t columns = 0, width = 0;  // width: lanes per column, the particles evaluated at once
    // How many lanes hold the results every particle shares (ParticleBatchPlan::sharedColumns). The constants' stay,
    // frameFilled is 0 at the start of every step.
    std::size_t constantsFilled = 0, frameFilled = 0;
    // The step's injection failed: every block fails with it, so the interpreter replays and reports it in order.
    Result uniformStatus = Result::Ok;
    // #581 (LbValueRules.h): a column may hold an infinity or NaN, from now on: nothing is known to be finite, and what leaves the
    // block looks at its values.
    bool wrongValues = false;
    bool selectWrong = false, selectLook = false; // System::lookAtSelects
    std::uint32_t selectLooks = 0;
    std::uint32_t failedNode = Instance::kLbNoFailedNode; // #445: the program node of the command that failed last
    std::vector<std::uint32_t> block;      // the chunk being formed (Update only: `chunks` of use)
    std::vector<std::uint32_t> failBlock;  // the failing block's particles and the rest of its chunk

    auto column(std::uint32_t index) noexcept -> float* { return scratch.data() + std::size_t{index} * width; }
    auto column(std::uint32_t index) const noexcept -> const float* { return scratch.data() + std::size_t{index} * width; }
    // Whether the columns fit the plan with `lanes` a column; it is used from now on when they do.
    auto fits(const ParticleBatchPlan& next, std::uint32_t lanes) noexcept -> bool
    {
        plan = &next;
        return columns == next.columns && width == lanes;
    }
    // Uses the plan with `lanes` a column. Lays the columns out only when they do not fit it yet. May throw std::bad_alloc.
    void use(const ParticleBatchPlan& next, std::uint32_t lanes, bool chunks = false)
    {
        if (fits(next, lanes)) return;
        auto wider = std::vector<float>(std::size_t{next.columns} * lanes);
        for (auto index = 0u; index < next.columns; ++index)
            std::fill_n(wider.data() + std::size_t{index} * lanes, lanes, next.initial[index]);
        if (chunks)
        {
            block.resize(lanes);
            failBlock.resize(lanes);
        }
        scratch = std::move(wider);
        columns = next.columns;
        width = lanes;
        constantsFilled = frameFilled = 0;
    }
    auto bytes() const noexcept -> std::uint64_t
    {
        return sizeof(*this) + scratch.capacity() * sizeof(float) + (block.capacity() + failBlock.capacity()) * sizeof(std::uint32_t);
    }
};

} // namespace liberafx::cpu_particle_detail
