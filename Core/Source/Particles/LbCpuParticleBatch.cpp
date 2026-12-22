// CPU particle batch plan (#144 stage 4): decoding a stage program into column steps, and the Update/Spawn drivers.
// The kernels are in LbCpuParticleBatchKernels.cpp. Design: docs/design/vm-typed-values.md, "Batch (SoA)".
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "../Vm/LbVfxRuntimeValueInternal.h"
#include "LbCpuParticleBatchDecode.h"
#include "../Vm/LbLogicalNodes.h"
#include "liberafx/engine/Host/LbBuiltinSignals.h"

#include <algorithm>
#include <cstdlib>
#include <deque>

namespace liberafx::cpu_particle_batch_detail {
using namespace vfx_runtime_detail;
using cpu_particle_detail::Callback;
using cpu_particle_detail::System;

constexpr auto kLbRouteRecordSize = std::size_t{12};
// ColumnMap::constants keys of an Enum Select's own numbers: no constant pool key has this bit.
constexpr auto kLbSelectConstant = std::uint64_t{1} << 62;

// Particle parameter operations whose result depends only on the particle, the system's start-of-step snapshots
// and their inputs, so a block may evaluate them in any order: custom channel and location reads, random
// emitter shapes, the emitter delta rows, Read Particle By ID, Particle Path Position and Point Set reads; #151 part 2:
// Spawn Index (0x29: the particle's ID against this step's first spawned ID), World Field reads (0x70, 0x72, 0x75:
// the step's bound Field view at the particle's start-of-stage position), Collide Scene Depth (0x76: the frame's depth
// image) and Nearby Particles (0x67-0x69: the start-of-step snapshot).
inline auto pureParticleOperation(std::uint32_t operation) noexcept -> bool
{
    return operation == 0x19 || (operation >= 0x1A && operation <= 0x1D) || (operation >= 0x42 && operation <= 0x44) ||
           (operation >= 0x5c && operation <= 0x60) || operation == 0x6A || operation == 0x6B || operation == 0x6C ||
           operation == 0x90 || (operation >= 0x92 && operation <= 0x97) || operation == 0x99 || operation == 0x9a ||
           operation == 0x29 || operation == 0x70 || operation == 0x72 || operation == 0x75 || operation == 0x76 ||
           (operation >= 0x67 && operation <= 0x69);
}

// Pure operations that still touch shared state: the Nearby Particles index builds its grid lazily and caches the
// last query, so its blocks run on one thread (the results do not depend on the order).
inline auto singleThreadOperation(std::uint32_t operation) noexcept -> bool
{
    return operation >= 0x67 && operation <= 0x69;
}

// Particle Signal operations the batch runs as commands: the attribute setters, Particle Move, Set Custom, Emit Event,
// the Location write and the Constraint Solver's settings. The entry (operation 5) only starts the chain.
inline auto commandOperation(std::uint32_t operation) noexcept -> bool
{
    return (operation >= 0x20 && operation <= 0x28) || operation == 0x98 || operation == 0xC1;
}

auto particleCallback(const CustomNodeDescriptor* descriptor, const System& system) noexcept -> const Callback*
{
    if (descriptor == nullptr || descriptor->function != System::invoke || descriptor->context == nullptr) return nullptr;
    const auto* callback = static_cast<const Callback*>(descriptor->context);
    return callback->system == &system ? callback : nullptr;
}


// Core's node that only hands a Signal on: what a Sequence compiles to.
auto signalRelay(const CustomNodeDescriptor* descriptor) noexcept -> bool
{
    return descriptor != nullptr && std::memcmp(descriptor->typeId, kLbSignalPassthroughTypeId.data(), 16) == 0 &&
           descriptor->execution == CustomExecution::Signal && descriptor->context == nullptr && descriptor->stateBytes == 0 &&
           descriptor->inputCount == 0 && descriptor->branchCount == 1;
}

// A Core builtin arithmetic node (`74305ac1-91b2-4c33-8d44-0000000000<id>`), not a host override of its UUID.
auto builtinMath(const CustomNodeDescriptor* descriptor, std::uint8_t id) noexcept -> bool
{
    constexpr std::uint8_t prefix[15] = {0x74, 0x30, 0x5a, 0xc1, 0x91, 0xb2, 0x4c, 0x33, 0x8d, 0x44, 0, 0, 0, 0, 0};
    return descriptor != nullptr && std::memcmp(descriptor->typeId, prefix, sizeof(prefix)) == 0 &&
           descriptor->typeId[15] == id && isLatePureBuiltin(descriptor);
}

// Lifetime colour: Age / Lifetime -> Clamp(0, 1) -> 1 - x -> Compose(r, g, b, x) becomes one step, as the compiler's
// distribution peephole (VfxProgram.OptimizeCpuKernel) does for the interpreter. The step computes the same float
// operations (particle operation 0x49), so the result is bit-identical; every removed value must have one consumer.
// Returns the number of chains fused.
auto fuseLifetimeColor(cpu_particle_detail::ParticleBatchPlan& plan, const std::vector<std::uint32_t>& constantColumns)
    -> std::uint32_t
{
    using cpu_particle_detail::BatchStepKind;
    auto uses = std::vector<std::uint32_t>(plan.columns, 0);
    for (const auto column : plan.inputs) ++uses[column];
    auto producer = std::vector<std::uint32_t>(plan.columns, kLbNoColumn);
    for (auto index = 0u; index < plan.values.size(); ++index) producer[plan.values[index].output] = index;
    const auto constant = [&](std::uint32_t column, float value) {
        return std::find(constantColumns.begin(), constantColumns.end(), column) != constantColumns.end() &&
               plan.column(column)[0] == value;
    };
    // The step that produces `column` alone, if its result has exactly one consumer.
    const auto single = [&](std::uint32_t column) -> cpu_particle_detail::BatchStep* {
        if (column >= plan.columns || uses[column] != 1 || producer[column] == kLbNoColumn) return nullptr;
        return &plan.values[producer[column]];
    };
    const auto input = [&](const cpu_particle_detail::BatchStep& step, unsigned index) { return plan.inputs[step.firstInput + index]; };
    const auto call = [&](const cpu_particle_detail::BatchStep* step, std::uint8_t id, unsigned inputs) {
        return step && (step->kind == BatchStepKind::Call || step->kind == BatchStepKind::CallBatch) &&
               step->inputCount == inputs && builtinMath(plan.bindings[step->node].descriptor, id);
    };
    std::vector<bool> removed(plan.values.size(), false);
    auto fused = std::uint32_t{};
    for (auto& compose : plan.values)
    {
        if (!call(&compose, 47, 4)) continue;
        auto* subtract = single(input(compose, 3));
        if (!subtract || subtract->kind != BatchStepKind::Table || subtract->op != static_cast<std::uint16_t>(vm::LbVmOp::SubtractF1) ||
            !constant(input(*subtract, 0), 1.0f))
            continue;
        auto* clamp = single(input(*subtract, 1));
        if (!call(clamp, 20, 3) || !constant(input(*clamp, 1), 0.0f) || !constant(input(*clamp, 2), 1.0f)) continue;
        auto* divide = single(input(*clamp, 0));
        if (!divide || divide->kind != BatchStepKind::Table || divide->op != static_cast<std::uint16_t>(vm::LbVmOp::DivideF1)) continue;
        auto* age = single(input(*divide, 0));
        auto* life = single(input(*divide, 1));
        if (!age || !life || age->kind != BatchStepKind::Attribute || age->op != 0x15 || life->kind != BatchStepKind::Attribute ||
            life->op != 0x14)
            continue;
        for (const auto* step : {subtract, clamp, divide, age, life}) removed[static_cast<std::size_t>(step - plan.values.data())] = true;
        compose.kind = BatchStepKind::LifetimeColor;
        compose.changes = cpu_particle_detail::ValueChange::Particle;
        compose.op = 0x49;
        compose.inputCount = 3;
        ++fused;
    }
    auto kept = std::size_t{};
    for (auto index = 0u; index < plan.values.size(); ++index)
        if (!removed[index]) plan.values[kept++] = plan.values[index];
    plan.values.resize(kept);
    return fused;
}

// #270: puts the steps every particle shares first (constants, then this step's bound inputs) and lists the columns of
// theirs that the remaining steps and the commands read. A step's class is at least that of its inputs and every result
// has columns of its own, so the order within a class is enough.
void gatherSharedSteps(cpu_particle_detail::ParticleBatchPlan& plan)
{
    using cpu_particle_detail::ValueChange;
    const auto rank = [](const cpu_particle_detail::BatchStep& step) {
        return step.changes == ValueChange::Constant ? 0 : step.changes == ValueChange::Particle ? 2 : 1;
    };
    std::stable_sort(plan.values.begin(), plan.values.end(),
        [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    for (const auto& step : plan.values)
    {
        if (rank(step) == 0) ++plan.constantSteps;
        else if (rank(step) == 1) ++plan.frameSteps;
    }
    const auto shared = plan.constantSteps + plan.frameSteps;
    if (shared == 0) return;
    std::vector<bool> read(plan.columns, false);
    const auto reads = [&](std::uint32_t first, std::uint32_t count) {
        for (auto input = first; input < first + count; ++input)
            for (auto word = 0u; word < vmTypeWords(plan.inputTypes[input]); ++word) read[plan.inputs[input] + word] = true;
    };
    for (auto index = shared; index < plan.values.size(); ++index) reads(plan.values[index].firstInput, plan.values[index].inputCount);
    for (const auto& command : plan.commands) reads(command.firstInput, command.inputCount);
    for (auto index = std::size_t{}; index < shared; ++index)
    {
        const auto& step = plan.values[index];
        for (auto word = 0u; word < step.outputWords; ++word)
            if (read[step.output + word]) plan.sharedColumns.push_back(step.output + word);
        if (index + 1 == plan.constantSteps) plan.constantColumns = plan.sharedColumns.size();
    }
}

// #270: how often a Core built-in's result can change beside its inputs. The host time nodes read the particle's age or the
// time of the Spawn call; Scalability and Quality Tier read the host's quality, one for the whole step.
auto builtinChanges(const CustomNodeDescriptor& descriptor) noexcept -> cpu_particle_detail::ValueChange
{
    using cpu_particle_detail::ValueChange;
    if (!isLatePureBuiltin(&descriptor)) return ValueChange::Particle;
    const auto id = descriptor.typeId[15];
    if (descriptor.typeId[0] == 0x4a && (id == 0x50 || id == 0x51)) return ValueChange::Frame;
    return descriptor.typeId[0] == 0x74 ? ValueChange::Constant : ValueChange::Particle;
}

// #151: the Enum values of a stage program. An Enum comes from a literal (a group's Enum input included), so which branch
// of an Enum Select runs is known when the plan is built: the nodes of the others are left out, as the interpreter skips
// them. Current Phase is the one other source: it can change every step, so an Enum Select it drives keeps the stage on the
// interpreter.
struct EnumBranches final {
    struct Known final {
        std::uint32_t word = 0, column = 0; // the program value word and the plan column it had then
        std::int32_t value = 0;
    };
    const ProgramView& view;
    const ColumnMap& map;
    std::vector<Known> known;

    // The literal in program value word `word`, unless another node took the word since.
    auto literal(std::uint32_t word, std::int32_t& out) const noexcept -> bool
    {
        for (const auto& item : known)
            if (item.word == word && map.words[word] == item.column)
            {
                out = item.value;
                return true;
            }
        return false;
    }
    // False when the value of node `source` is not a literal.
    auto selected(std::uint32_t source, std::int32_t& out) const noexcept -> bool
    {
        return source < view.nodeCount && literal(view.value(view.node(source).firstValue).offset, out);
    }
    auto contains(std::uint16_t count, std::uint32_t offset, std::int32_t value) const noexcept -> bool
    {
        for (auto index = 0u; index < count; ++index)
            if (readI32(view.bytes + view.enumMetadata + offset + std::size_t{index} * 4) == value) return true;
        return false;
    }
    // Instance::isBranchActive for literal selectors. False when one is not.
    auto active(std::uint32_t guard, bool& out) const noexcept -> bool
    {
        out = true;
        for (auto depth = 0u; guard != kLbNoInput; ++depth)
        {
            auto value = std::int32_t{};
            if (depth == 64 || guard >= view.branchGuardCount) return false;
            const auto* record = view.bytes + view.branchGuards + std::size_t{guard} * kLbEnumGuardRecordSize;
            if (!selected(read32(record), value)) return false;
            auto matched = contains(read16(record + 28), read32(record + 32), value);
            if ((read32(record + 24) & 1u) != 0) matched = matched || !contains(read16(record + 30), read32(record + 36), value);
            out = out && matched;
            guard = read32(record + 20);
        }
        return true;
    }
    // What Instance::evaluateEnumSelect copies: a node's value (`source`), else the record's own numbers.
    auto choose(std::uint32_t node, std::uint32_t& source, const std::uint8_t*& numbers) const noexcept -> bool
    {
        for (auto select = 0u; select < view.enumSelectCount; ++select)
        {
            const auto* record = view.bytes + view.enumSelects + std::size_t{select} * kLbEnumSelectRecordSize;
            if (read32(record) != node) continue;
            auto value = std::int32_t{};
            if (!selected(read32(record + 4), value)) return false;
            const auto fallback = read32(record + 8);
            source = fallback;
            numbers = record + 36;
            for (auto item = 0u; item < record[29]; ++item)
            {
                const auto* entry = view.bytes + view.enumMetadata + read32(record + 32) + std::size_t{item} * kLbEnumCaseRecordSize;
                if (readI32(entry) != value) continue;
                if (read32(entry + 4) != kLbNoInput) source = read32(entry + 4);
                numbers = entry + 8;
                break;
            }
            return true;
        }
        return false;
    }
};

// Where the Signal of `branch` goes: a node and its Signal input.
struct SignalTarget final {
    std::uint32_t node = 0;
    std::uint8_t slot = 0;
};
auto routeTargets(const ProgramView& view, std::uint32_t source, std::uint8_t branch, std::vector<SignalTarget>& out) -> void
{
    for (auto index = 0u; index < view.routeCount; ++index)
    {
        const auto* record = view.bytes + view.routes + std::size_t{index} * kLbRouteRecordSize;
        if (read32(record) == source && record[4] == branch) out.push_back({read32(record + 8), record[5]});
    }
}

// #151: the columns a value has after the Signals so far. A Signal that reaches a gate changes the gate's number, and the
// interpreter then computes everything that depends on it again; so does the plan, in new columns.
struct LateValues final {
    cpu_particle_detail::ParticleBatchPlan& plan;
    std::size_t steps = 0; // the plan's steps before any Signal
    std::vector<std::uint32_t> columns;

    auto now(std::uint32_t column) const noexcept -> std::uint32_t { return column < columns.size() ? columns[column] : column; }
    // The first of the `words` columns that now hold the value at `column`; false when they are no longer one value.
    auto now(std::uint32_t column, std::uint32_t words, std::uint32_t& out) const noexcept -> bool
    {
        out = now(column);
        for (auto word = 1u; word < words; ++word)
            if (now(column + word) != out + word) return false;
        return true;
    }
    // The gate's number at column `number` is now in `changed`. False when the interpreter would refuse a step that depends
    // on it, or when no columns are left.
    auto change(std::uint32_t number, std::uint32_t changed) -> bool
    {
        using cpu_particle_detail::BatchStepKind;
        for (auto column = static_cast<std::uint32_t>(columns.size()); column < plan.columns; ++column) columns.push_back(column);
        auto dirty = std::vector<bool>(plan.columns, false);
        columns[number] = changed;
        dirty[number] = true;
        for (auto index = std::size_t{}; index < steps; ++index)
        {
            auto step = plan.values[index];
            auto depends = false;
            for (auto input = step.firstInput; input < step.firstInput + step.inputCount; ++input)
                for (auto word = 0u; word < vmTypeWords(plan.inputTypes[input]); ++word)
                    depends = depends || dirty[plan.inputs[input] + word];
            if (!depends) continue;
            if (step.kind != BatchStepKind::Table && step.kind != BatchStepKind::Curve &&
                !isLatePureBuiltin(plan.bindings[step.node].descriptor)) return false;
            const auto output = step.output, firstInput = step.firstInput;
            step.firstInput = static_cast<std::uint32_t>(plan.inputs.size());
            for (auto input = firstInput; input < firstInput + step.inputCount; ++input)
            {
                const auto type = plan.inputTypes[input];
                auto column = std::uint32_t{};
                if (!now(plan.inputs[input], vmTypeWords(type), column)) return false;
                plan.inputs.push_back(column);
                plan.inputTypes.push_back(type);
            }
            if (!plan.allocate(step.outputWords, step.output)) return false;
            for (auto word = 0u; word < step.outputWords; ++word)
            {
                columns[output + word] = step.output + word;
                dirty[output + word] = true;
            }
            plan.values.push_back(step);
        }
        return true;
    }
};
} // namespace liberafx::cpu_particle_batch_detail

namespace liberafx::cpu_particle_detail {
using namespace vfx_runtime_detail;
using namespace cpu_particle_batch_detail;

void System::buildBatches()
{
    buildBatch(1);
    // Births can be reordered only when both stages have no external effects.
    if (updateBatch.enabled) buildBatch(0);
    else if (nonzero(stages[0].entry)) stages[0].planFallback = CpuBatchFallback::SpawnNeedsUpdate;
}

auto System::decodeBatch(std::uint32_t stageIndex, ParticleBatchPlan& plan, std::uint32_t& failNode) -> CpuBatchFallback
{
    using F = CpuBatchFallback;
    const auto& stage = stages[stageIndex];
    failNode = UINT32_MAX;
    if (!nonzero(stage.entry)) return F::NotRun;
    const auto view = ProgramAccess::view(stage.program);
    if (view.bindings == nullptr) return F::CustomNodeState;
    const auto fail = [&](CpuBatchFallback reason, std::uint32_t node) {
        failNode = node;
        return reason;
    };
    plan.bindings = view.bindings;
    plan.curves = view.bytes + view.curves;
    plan.curveLuts = view.bytes + view.curveLuts;
    auto map = ColumnMap{view, plan, std::vector<std::uint32_t>(view.valueWords, kLbNoColumn), {}, {}};
    // Bound inputs (io kind 0 with a root source: the Emitter Matrix rows, named Particle Inputs) are sampled once per
    // step and are the same for every particle, so their parameter words become per-step constant columns. Outputs
    // and Signal ports publish per particle and keep the interpreter.
    std::vector<std::uint32_t> boundNodes;
    for (const auto& io : stage.io)
    {
        if (io.kind != 0) return F::GameIo;
        if (!nonzero(io.root)) continue;
        auto index = 0u;
        while (index < view.nodeCount && std::memcmp(view.nodeId(index), io.node.data(), 16) != 0) ++index;
        auto parameter = ParameterRecord{};
        if (index == view.nodeCount || !view.findParameter(index, 0, parameter)) return F::GameIo;
        const auto words = vmTypeWords(parameter.type);
        if (io.width > words || parameter.offset > view.constantWords || words > view.constantWords - parameter.offset)
            return fail(F::GameIo, index);
        map.uniformWords.emplace_back(parameter.offset, parameter.offset + words);
        boundNodes.push_back(index);
    }
    // #151: Compare nodes whose Signal goes somewhere, and the column that tells which particles send it.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> senders;
    std::vector<std::uint32_t> signalNodes;
    std::vector<SignalTarget> targets;
    auto ageCurves = false; // a Curve over the stage's own time
    auto branches = EnumBranches{view, map, {}};
    auto entry = kLbNoInput;
    std::uint32_t operandWords[3 + kLbCustomMaxInputs];
    // #270: each column's change class (columns no step defined read as per particle).
    auto columnChanges = std::vector<ValueChange>{};
    const auto changesOf = [&](std::uint32_t column) {
        for (const auto& cached : map.constants)
            if (cached.second == column)
                return std::any_of(plan.uniforms.begin(), plan.uniforms.end(),
                    [&](const BatchUniform& entry) { return entry.column == column; }) ? ValueChange::Frame : ValueChange::Constant;
        return column < columnChanges.size() ? columnChanges[column] : ValueChange::Particle;
    };
    // #270: columns whose every word is finite whenever a later step reads them. Steps check their Float results
    // (table kernels, curves, attributes, calls), constants are known; Int32 results, the Time step and the bound
    // inputs (rewritten every step) are not counted.
    auto columnFinite = std::vector<std::uint8_t>{};
    const auto finiteColumn = [&](std::uint32_t column) {
        for (const auto& cached : map.constants)
            if (cached.second == column)
            {
                if (std::any_of(plan.uniforms.begin(), plan.uniforms.end(),
                        [&](const BatchUniform& entry) { return entry.column == column; }))
                    return false;
                return std::isfinite(plan.column(column)[0]);
            }
        return column < columnFinite.size() && columnFinite[column] != 0;
    };
    for (auto index = 0u; index < view.nodeCount; ++index)
    {
        auto outputCount = std::uint32_t{1}; // #270: the step's result words
        auto pure = true;                    // #270: the result depends on the inputs only,
        auto least = ValueChange::Constant;  // or also on something that changes this often
        const auto node = view.node(index);
        if (auto active = true; node.guard != kLbNoInput)
        {
            if (!branches.active(node.guard, active)) return fail(F::BranchGuard, index);
            if (!active) continue; // its values stay undefined: a step that read them would end the plan
        }
        if (node.kind == NodeKind::Alias) continue;
        auto count = std::uint8_t{};
        const auto op = operands(view, node, operandWords, count);
        auto step = BatchStep{};
        step.node = index;
        step.firstInput = static_cast<std::uint32_t>(plan.inputs.size());
        const auto addInput = [&](std::uint32_t operand, std::uint8_t type) {
            auto column = std::uint32_t{};
            if (vmTypeWords(type) == 0 || !map.source(operand, vmTypeWords(type), column)) return false;
            plan.inputs.push_back(column);
            plan.inputTypes.push_back(type);
            ++step.inputCount;
            return true;
        };
        // A column map refusal: the column budget when it is nearly used up, else a value the plan cannot place.
        const auto columns = [&] { return fail(plan.columns + 16 > kLbBatchMaxColumns ? F::Columns : F::Operation, index); };
        switch (node.kind)
        {
        case NodeKind::Operation:
        case NodeKind::EnumValue:
        {
            if (op == 0 || op >= vm::kLbVmOpCount) return fail(F::Operation, index);
            const auto& info = vm::kLbVmOperations[op];
            if (!info.batch || count != 1u + info.inputCount) return fail(F::Operation, index);
            for (auto input = 0u; input < info.inputCount; ++input)
                if (!addInput(operandWords[1 + input], static_cast<std::uint8_t>(info.inputs[input]))) return columns();
            step.kind = BatchStepKind::Table;
            step.op = op;
            outputCount = info.resultWords;
            auto number = std::int32_t{};
            auto literal = false;
            if (node.kind == NodeKind::EnumValue && op == static_cast<std::uint16_t>(vm::LbVmOp::MoveI32))
            {
                const auto word = operandWords[1];
                literal = branches.literal(word, number);
                if (const auto offset = word & ~kLbConstantBit; (word & kLbConstantBit) != 0 && !map.uniform(offset, 1))
                {
                    literal = true;
                    number = wordToInt(view.constantWord(offset));
                }
            }
            if (!map.define(operandWords[0], info.resultWords, step.output)) return columns();
            if (literal) branches.known.push_back({operandWords[0], step.output, number});
            break;
        }
        case NodeKind::Time:
            pure = false;
            step.kind = BatchStepKind::Time;
            if (count < 1 || !map.define(operandWords[0], 1, step.output)) return columns();
            break;
        case NodeKind::CurrentPhase:
        case NodeKind::PhaseTime:
            step.kind = BatchStepKind::OwnerPhase;
            step.op = node.kind == NodeKind::PhaseTime ? 1 : 0;
            least = ValueChange::Frame;
            if (count < 1 || !map.define(operandWords[0], 1, step.output)) return columns();
            break;
        case NodeKind::Curve:
            if (count != 6) return fail(F::Operation, index);
            step.kind = BatchStepKind::Curve;
            ageCurves = ageCurves || operandWords[1] == kLbNoInput;
            pure = operandWords[1] != kLbNoInput; // without an input it samples the particle's age
            if (operandWords[1] != kLbNoInput && !addInput(operandWords[1], kLbTypeFloat)) return columns();
            step.aux = operandWords[3];
            step.auxCount = operandWords[4];
            step.table = operandWords[5];
            if (!map.define(operandWords[0], 1, step.output)) return columns();
            break;
        case NodeKind::CustomParameter:
        {
            const auto* descriptor = view.bindings[index].descriptor;
            // A call packs its input defaults when the plan is built; a bound input on it would change per step.
            if (std::find(boundNodes.begin(), boundNodes.end(), index) != boundNodes.end()) return fail(F::BoundCustomInput, index);
            if (descriptor == nullptr || descriptor->execution != CustomExecution::Parameter || descriptor->stateBytes != 0 ||
                descriptor->initialize != nullptr || descriptor->cleanup != nullptr || count < 3 ||
                count != 3u + descriptor->inputCount)
                return fail(F::CustomNodeState, index);
            const auto* callback = particleCallback(descriptor, *this);
            if (descriptor->function == System::invoke && callback == nullptr) return fail(F::CustomNodeState, index);
            least = callback == nullptr ? builtinChanges(*descriptor) : ValueChange::Particle;
            pure = least != ValueChange::Particle;
            outputCount = outputWords(*descriptor);
            if (callback != nullptr)
            {
                const auto operation = callback->operation;
                if (operation >= 0x10 && operation <= 0x18) step.kind = BatchStepKind::Attribute;
                else if (operation == 0x49) step.kind = BatchStepKind::LifetimeColor;
                else if (pureParticleOperation(operation))
                {
                    step.kind = BatchStepKind::Call;
                    if (singleThreadOperation(operation)) plan.threadSafe = false;
                }
                else return fail(F::ParticleRead, index);
                step.op = static_cast<std::uint16_t>(operation);
            }
            else
            {
                step.kind = descriptor->functionBatch != nullptr ? BatchStepKind::CallBatch : BatchStepKind::Call;
                if (!isLatePureBuiltin(descriptor)) plan.threadSafe = false;
            }
            for (auto input = 0u; input < descriptor->inputCount; ++input)
                if (!addInput(operandWords[3 + input], descriptor->inputTypes[input])) return columns();
            step.aux = static_cast<std::uint32_t>(plan.callConstants.size());
            callConstants(view, index, *descriptor, operandWords + 3, plan.callConstants);
            if (!map.define(operandWords[2], outputWords(*descriptor), step.output)) return columns();
            break;
        }
        case NodeKind::CustomSignal:
        {
            if (signalRelay(view.bindings[index].descriptor))
            {
                signalNodes.push_back(index);
                continue;
            }
            const auto* callback = particleCallback(view.bindings[index].descriptor, *this);
            if (callback == nullptr) return fail(F::SignalFlow, index);
            if (callback->operation == 5)
            {
                if (std::memcmp(view.nodeId(index), stage.entry.data(), 16) != 0 || entry != kLbNoInput) return fail(F::SignalFlow, index);
                entry = index;
            }
            else if (!commandOperation(callback->operation) || view.bindings[index].descriptor->branchCount != 1)
                return fail(F::SignalFlow, index);
            signalNodes.push_back(index);
            continue;
        }
        case NodeKind::Logical:
        {
            // Compare changes with the values. The gates also change while Signals run (`arrive` below); the other Logical
            // nodes keep more than a number.
            const auto* record = static_cast<const std::uint8_t*>(nullptr);
            for (auto logical = 0u; logical < view.logicalInstructionCount && record == nullptr; ++logical)
            {
                const auto* candidate = view.bytes + view.logicalInstructions + std::size_t{logical} * kLbLogicalInstructionRecordSize;
                if (read32(candidate) == index) record = candidate;
            }
            auto gate = BatchGate{};
            if (record != nullptr && count == 3 &&
                gateSettings(view.bindings[index].logicalDescriptor, read32(record + 24), gate.settings))
            {
                pure = false;
                gate.node = index;
                if (stageIndex == 1 && gate.settings.keepsState())
                    gate.state = static_cast<std::uint32_t>(std::count_if(plan.gates.begin(), plan.gates.end(),
                        [](const BatchGate& other) { return other.state != kLbNoMask; }));
                step.kind = BatchStepKind::Gate;
                step.aux = static_cast<std::uint32_t>(plan.gates.size());
                if (!map.define(operandWords[2], 1, step.output) || !plan.allocate(2, gate.working)) return columns();
                gate.number = step.output;
                plan.gates.push_back(gate);
                break;
            }
            auto settings = CompareSettings{};
            if (record == nullptr || count != 5 ||
                !compareSettings(view.bindings[index].logicalDescriptor, read32(record + 24), settings))
                return fail(F::Logical, index);
            if (!addInput(operandWords[3], kLbTypeFloat) || !addInput(operandWords[4], kLbTypeFloat)) return columns();
            step.kind = BatchStepKind::Compare;
            step.op = settings.operation;
            step.aux = kLbNoMask;
            if (!map.define(operandWords[2], 1, step.output)) return columns();
            targets.clear();
            routeTargets(view, index, 0, targets);
            if (targets.empty()) break; // only its number is read: nothing can see which condition it had before
            pure = false;
            if (!plan.allocate(1, step.aux)) return columns();
            senders.emplace_back(index, step.aux);
            plan.masks.push_back(step.aux);
            if (!settings.risingEdge) break;
            plan.conditionNodes.push_back(index);
            if (stageIndex == 0) break;
            plan.conditionColumns.push_back(step.output);
            step.auxCount = static_cast<std::uint32_t>(plan.conditionColumns.size());
            break;
        }
        case NodeKind::EnumSelect:
        {
            // No step: the Select's words are the chosen value's columns.
            auto source = kLbNoInput;
            const auto* numbers = static_cast<const std::uint8_t*>(nullptr);
            if (!branches.choose(index, source, numbers)) return fail(F::EnumSelect, index);
            const auto value = view.value(node.firstValue);
            const auto words = vmTypeWords(value.type);
            auto column = std::uint32_t{};
            if (words == 0 || words > 4 || operandWords[0] > map.words.size() || words > map.words.size() - operandWords[0])
                return fail(F::EnumSelect, index);
            if (source != kLbNoInput)
            {
                if (source >= view.nodeCount || !map.source(view.value(view.node(source).firstValue).offset, words, column)) return columns();
            }
            else
            {
                float numberWords[4]{};
                for (auto word = 0u; word < words; ++word)
                {
                    const auto number = readDouble(numbers + std::size_t{word} * 8);
                    numberWords[word] = value.type == kLbTypeInt32 ? intToWord(static_cast<std::int32_t>(number)) : static_cast<float>(number);
                }
                if (!plan.constant(numberWords, words, column)) return columns();
                map.constants.emplace_back(kLbSelectConstant | column, column);
            }
            for (auto word = 0u; word < words; ++word) map.words[operandWords[0] + word] = column + word;
            continue;
        }
        default:
            // Branch Time keeps per-instance state.
            return fail(F::StatefulNode, index);
        }
        if (pure)
        {
            step.changes = least;
            for (auto input = 0u; input < step.inputCount; ++input)
                step.changes = std::max(step.changes, changesOf(plan.inputs[step.firstInput + input]));
        }
        step.inputsFinite = true;
        for (auto input = 0u; input < step.inputCount; ++input)
        {
            const auto first = plan.inputs[step.firstInput + input];
            for (auto word = 0u; word < vmTypeWords(plan.inputTypes[step.firstInput + input]); ++word)
                step.inputsFinite = step.inputsFinite && finiteColumn(first + word);
        }
        if (columnFinite.size() < plan.columns) columnFinite.resize(plan.columns, 0);
        const auto markFinite = [&](std::uint32_t offset, std::uint32_t words) {
            for (auto word = 0u; word < words && step.output + offset + word < columnFinite.size(); ++word)
                columnFinite[step.output + offset + word] = 1;
        };
        switch (step.kind)
        {
        case BatchStepKind::Table:
        {
            const auto& info = vm::kLbVmOperations[step.op];
            for (auto output = 0u; output < info.outputCount; ++output)
                if (info.outputs[output] != vm::LbVmType::Int32)
                    markFinite(info.outputOffsets[output], vm::kLbVmTypeWords[static_cast<std::uint8_t>(info.outputs[output])]);
            break;
        }
        case BatchStepKind::Curve:
        case BatchStepKind::Attribute:
        case BatchStepKind::LifetimeColor:
        case BatchStepKind::Compare:
        case BatchStepKind::Gate: markFinite(0, outputCount); break;
        case BatchStepKind::Call:
        case BatchStepKind::CallBatch:
        {
            const auto& descriptor = *view.bindings[index].descriptor;
            auto offset = std::uint32_t{};
            for (auto output = 0u; output < descriptor.outputCount; ++output)
            {
                const auto words = vmTypeWords(descriptor.outputTypes[output]);
                if (descriptor.outputTypes[output] != kLbTypeInt32) markFinite(offset, words);
                offset += packedWords(words);
            }
            break;
        }
        default: break;
        }
        if (columnChanges.size() < plan.columns) columnChanges.resize(plan.columns, ValueChange::Particle);
        for (auto word = 0u; word < outputCount && step.output + word < columnChanges.size(); ++word)
            columnChanges[step.output + word] = step.changes;
        step.outputWords = outputCount;
        plan.values.push_back(step);
    }
    if (entry == kLbNoInput) return F::SignalFlow;
    // The Signals of one particle, in the dispatcher's FIFO order: what the Compare nodes send (in the order of their LFLE
    // records), then the stage entry. Commands read the values as the evaluation left them. A node a Signal reaches more
    // than once runs once per arrival. Leaving out the Compare nodes a particle did not send from keeps the order of the
    // rest, so one list with a mask per command serves every particle; the queue is checked for the fullest case.
    std::vector<bool> visited(view.nodeCount, false);
    struct Arrival final {
        SignalTarget target{};
        std::uint32_t mask = kLbNoMask;
    };
    std::deque<Arrival> queue;
    const auto send = [&](std::uint32_t source, std::uint8_t branch, std::uint32_t mask) {
        targets.clear();
        routeTargets(view, source, branch, targets);
        for (const auto& target : targets) queue.push_back({target, mask});
    };
    auto late = LateValues{plan, plan.values.size(), {}};
    // A Signal at a gate is a value step too: what it does follows from the block's values and the stored state alone, never
    // from a command.
    const auto arrive = [&](std::size_t gateIndex, std::uint8_t slot, std::uint32_t sent) -> CpuBatchFallback {
        const auto gate = plan.gates[gateIndex];
        if (slot >= gate.settings.signalInputs || plan.gateSignals.size() >= kLbBatchMaxCommands) return fail(F::SignalFlow, gate.node);
        auto signal = BatchGateSignal{static_cast<std::uint32_t>(gateIndex), slot, sent, late.now(gate.number), 0};
        auto step = BatchStep{};
        step.kind = BatchStepKind::GateSignal;
        step.node = gate.node;
        step.outputWords = 1;
        step.aux = static_cast<std::uint32_t>(plan.gateSignals.size());
        if (!plan.allocate(1, step.output) || (gate.settings.branches != 0 && !plan.allocate(gate.settings.branches, signal.masks)))
            return fail(F::Columns, gate.node);
        plan.gateSignals.push_back(signal);
        plan.values.push_back(step);
        if (!late.change(gate.number, step.output)) return fail(F::Logical, gate.node);
        for (auto branch = std::uint8_t{}; branch < gate.settings.branches; ++branch) send(gate.node, branch, signal.masks + branch);
        return F::None;
    };
    const auto walk = [&]() -> CpuBatchFallback {
        while (!queue.empty())
        {
            if (queue.size() > view.signalQueueCapacity) return F::SignalFlow;
            const auto [target, mask] = queue.front();
            const auto index = target.node;
            queue.pop_front();
            // A node in a branch that does not run drops the Signal.
            if (auto active = true; view.node(index).guard != kLbNoInput)
            {
                if (!branches.active(view.node(index).guard, active)) return fail(F::BranchGuard, index);
                if (!active) continue;
            }
            if (view.node(index).kind == NodeKind::Logical)
            {
                auto gate = std::size_t{};
                while (gate < plan.gates.size() && plan.gates[gate].node != index) ++gate;
                if (gate == plan.gates.size()) return fail(F::Logical, index);
                if (const auto reason = arrive(gate, target.slot, mask); reason != F::None) return reason;
                continue;
            }
            if (std::find(signalNodes.begin(), signalNodes.end(), index) == signalNodes.end()) return fail(F::SignalFlow, index);
            if (index == entry)
            {
                if (visited[index]) return fail(F::SignalFlow, index);
            }
            else if (!signalRelay(view.bindings[index].descriptor))
            {
                if (plan.commands.size() >= kLbBatchMaxCommands) return fail(F::SignalFlow, index);
                const auto* descriptor = view.bindings[index].descriptor;
                const auto* callback = particleCallback(descriptor, *this);
                auto count = std::uint8_t{};
                operands(view, view.node(index), operandWords, count);
                if (callback == nullptr || count != 2u + descriptor->inputCount) return fail(F::SignalFlow, index);
                auto command = BatchCommand{static_cast<std::uint8_t>(callback->operation), index,
                    static_cast<std::uint32_t>(plan.inputs.size()), 0, mask};
                for (auto input = 0u; input < descriptor->inputCount; ++input)
                {
                    auto column = std::uint32_t{};
                    const auto type = descriptor->inputTypes[input];
                    if (vmTypeWords(type) == 0 || !map.source(operandWords[2 + input], vmTypeWords(type), column) ||
                        !late.now(column, vmTypeWords(type), column)) return fail(F::Columns, index);
                    plan.inputs.push_back(column);
                    plan.inputTypes.push_back(type);
                    ++command.inputCount;
                }
                if (command.operation == 0x28) ++plan.emits;
                plan.commands.push_back(command);
            }
            visited[index] = true;
            send(index, 0, mask);
        }
        return F::None;
    };
    for (auto logical = 0u; logical < view.logicalInstructionCount; ++logical)
    {
        const auto source = read32(view.bytes + view.logicalInstructions + std::size_t{logical} * kLbLogicalInstructionRecordSize);
        const auto sender = std::find_if(senders.begin(), senders.end(), [&](const auto& item) { return item.first == source; });
        if (sender == senders.end()) continue;
        send(source, 0, sender->second);
    }
    visited[entry] = true; // a Compare may not start the stage
    if (const auto reason = walk(); reason != F::None) return reason;
    visited[entry] = false;
    plan.generated = plan.commands.size();
    const auto generatedSignals = plan.gateSignals.size();
    queue.push_back({{entry, 0}, kLbNoMask});
    if (const auto reason = walk(); reason != F::None) return reason;
    plan.generatedFirst = true;
    for (auto index = std::size_t{}; index < plan.commands.size(); ++index)
    {
        const auto& command = plan.commands[index];
        const auto simple = command.operation >= 0x20 && command.operation <= 0x28 && command.operation != 0x25 && command.operation != 0x27;
        plan.generatedFirst = plan.generatedFirst && (index >= plan.generated ? command.operation != 0x28 : simple);
        plan.entryMasked = plan.entryMasked || (index >= plan.generated && command.mask != kLbNoMask);
        // A Signal at a gate in the entry's flow makes a program with shared value words compute its Curves again, then at
        // the age a Compare node's Signal may have set.
        if (index < plan.generated && command.operation == 0x26 && ageCurves && (view.flags & 1u) != 0 &&
            plan.gateSignals.size() != generatedSignals)
            return fail(F::Logical, command.node);
    }
    // A Signal node the entry does not reach could be dispatched some other way.
    if (std::any_of(signalNodes.begin(), signalNodes.end(), [&](std::uint32_t index) { return !visited[index]; })) return F::SignalFlow;
    auto constantColumns = std::vector<std::uint32_t>{};
    for (const auto& cached : map.constants)
    {
        const auto uniform = std::any_of(plan.uniforms.begin(), plan.uniforms.end(),
            [&](const BatchUniform& entry) { return entry.column == cached.second; });
        if (!uniform) constantColumns.push_back(cached.second);
    }
    plan.fusedLifetimeColors = fuseLifetimeColor(plan, constantColumns);
    gatherSharedSteps(plan);
    return F::None;
}

void System::buildBatch(std::uint32_t stageIndex)
{
    auto plan = ParticleBatchPlan{};
    auto& stage = stages[stageIndex];
    const auto noteFallback = [&](CpuBatchFallback reason, std::uint32_t node) {
        stage.planFallback = reason;
        stage.planNode = {};
        const auto view = ProgramAccess::view(stage.program);
        if (node < view.nodeCount) std::memcpy(stage.planNode.data(), view.nodeId(node), 16);
    };
    try
    {
        auto node = UINT32_MAX;
        const auto reason = decodeBatch(stageIndex, plan, node);
        if (reason != CpuBatchFallback::None) return noteFallback(reason, node);
        // #270 D: Update may run chunks wider than 32 when its blocks are independent (the condition for lanes,
        // too): up to the widest power of two whose columns fit in kLbBatchChunkBytes, no wider than the system's
        // capacity, up to kLbBatchMaxWidth. The plan starts 32 wide (a prepared host holds no more) and widens
        // with the live particles (updateBatches).
        if (stageIndex == 1 && plan.threadSafe)
        {
            auto lanes = static_cast<std::uint32_t>(kLbBatchLanes);
            while (lanes * 2 <= kLbBatchMaxWidth && lanes * 2 <= capacity &&
                   std::size_t{plan.columns} * lanes * 2 * sizeof(float) <= kLbBatchChunkBytes)
                lanes *= 2;
#if defined(LIBERAFX_PHASE_TIMERS) || defined(LIBERAFX_BATCH_WIDTH_KNOB)
            // #270 measure (timer builds, or a plain build defining LIBERAFX_BATCH_WIDTH_KNOB): LIBERAFX_BATCH_MAX_WIDTH
            // caps the chunk, for the width sweep. Read once per plan, never in the step.
            if (const auto* cap = std::getenv("LIBERAFX_BATCH_MAX_WIDTH"))
                while (lanes > kLbBatchLanes && lanes > static_cast<std::uint32_t>(std::strtoul(cap, nullptr, 10))) lanes /= 2;
#endif
            plan.maxWidth = lanes;
        }
    }
    catch (const std::bad_alloc&)
    {
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    }
    // Eligible stages have no persistent state; their only mutable inputs are the per-step bound inputs. A single VM
    // serves unbatched births and the ordered replay after a value error; with bound inputs it owns the defaults
    // they are written into, so refreshBatchInputs reads back exactly what the interpreter evaluates with.
    auto& work = stageIndex == 1 ? sharedUpdateWork : sharedSpawnWork;
    auto& defaults = stageIndex == 1 ? sharedUpdateDefaults : sharedSpawnDefaults;
    auto& handle = stageIndex == 1 ? sharedUpdateEntry : sharedSpawnEntry;
    try
    {
        work.allocate(stage.workStride, stage.program.workAlignment());
        defaults.allocate(stage.defaultStride * sizeof(double), stage.program.defaultsAlignment());
        if (stageIndex == 1)
            particleData.conditions.assign(plan.conditionNodes.size(), std::vector<std::uint8_t>(particleData.slots));
        if (stageIndex == 1)
            particleData.logical.assign(static_cast<std::size_t>(std::count_if(plan.gates.begin(), plan.gates.end(),
                [](const BatchGate& gate) { return gate.state != kLbNoMask; })), std::vector<double>(particleData.slots));
        if (plan.emits != 0)
            spawnEvents.points.reserve(std::min<std::size_t>(kLbMaxEventPoints, spawnEvents.points.capacity() + kLbBatchLanes * plan.emits));
    }
    catch (const std::bad_alloc&)
    {
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    }
    auto reference = std::make_unique<Instance>();
    if (reference->initialize(stage.program, static_cast<double*>(work.data), stage.workStride / sizeof(double),
            static_cast<double*>(defaults.data), stage.defaultStride) != Result::Ok ||
        reference->bindSignal(stage.entry.data(), handle) != Result::Ok)
        return noteFallback(CpuBatchFallback::OutOfMemory, UINT32_MAX);
    (stageIndex == 1 ? sharedUpdate : sharedSpawn) = std::move(reference);
    stages[stageIndex].work.reset();
    stages[stageIndex].defaults.reset();
    stage.planFallback = CpuBatchFallback::None;
    plan.enabled = true;
    (stageIndex == 1 ? updateBatch : spawnBatch) = std::move(plan);
}

void System::refreshBatchInputs() noexcept
{
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        auto& plan = stageIndex == 1 ? updateBatch : spawnBatch;
        auto* reference = stageIndex == 1 ? sharedUpdate.get() : sharedSpawn.get();
        plan.frameFilled = 0; // also without bound inputs: the host's quality may have changed
        if (!plan.enabled || plan.uniforms.empty() || reference == nullptr) continue;
        // The same calls run() makes before every interpreted particle, once for the step.
        plan.uniformStatus = Result::Ok;
        for (const auto& io : stages[stageIndex].io)
        {
            if (io.kind != 0 || !nonzero(io.root)) continue;
            for (auto lane = 0u; lane < io.width && plan.uniformStatus == Result::Ok; ++lane)
                plan.uniformStatus = reference->setUnconnectedParameter(io.node.data(), 0, static_cast<std::uint8_t>(lane), io.sampled[lane]);
        }
        if (plan.uniformStatus != Result::Ok) continue;
        const auto* words = static_cast<const float*>((stageIndex == 1 ? sharedUpdateDefaults : sharedSpawnDefaults).data);
        for (const auto& uniform : plan.uniforms) std::fill_n(plan.column(uniform.column), plan.width, words[uniform.word]);
    }
}

auto System::spawnBatches(std::uint32_t count, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    constexpr auto lanes = ParticleBatchPlan::batchSize;
    std::array<std::uint32_t, lanes> particles{}, updating{};
    const auto slots = static_cast<std::uint32_t>(particleData.slots);
    auto cursor = std::uint32_t{};
    auto spawned = std::size_t{}, updated = std::size_t{}, spawnEnd = std::size_t{}; // recorded events of the block
    const auto commit = [&](std::uint32_t slot) noexcept {
        // The particle's events, its Spawn's before its first Update's, before its birth and death.
        const auto& points = spawnEvents.points;
        for (; spawned < spawnEnd && points[spawned].slot == slot; ++spawned) recordBatchEvent(points[spawned].event);
        for (; updated < points.size() && points[updated].slot == slot; ++updated) recordBatchEvent(points[updated].event);
        lifecycleJournal.record(CpuParticleLifecycleKind::Birth, particleData, slot);
        if (pathIndex) pathIndex->noteBirth(slot, particleData.id[slot]);
        if (particleData.life[slot] <= 0)
        {
            lifecycleJournal.record(CpuParticleLifecycleKind::Death, particleData, slot);
            recordEventPoint(kLbEventDeath, slot);
        }
        particleData.active[slot] = particleData.life[slot] > 0;
        live += particleData.active[slot] ? 1 : 0;
    };
    while (count != 0)
    {
        auto size = std::size_t{};
        const auto firstId = nextId;
        while (cursor < slots && size < lanes && size < count)
        {
            const auto slot = cursor++;
            if (particleData.active[slot]) continue;
            particleData.reset(slot, nextId++, realTime);
            particles[size++] = slot;
        }
        if (size == 0) return Result::InsufficientWork;
        spawnEvents.clear();
        auto status = evaluateBatch(spawnBatch, particles.data(), size, time, quality, nullptr, nullptr, nullptr, &spawnEvents);
        spawned = 0;
        spawnEnd = updated = spawnEvents.points.size();
        if (status == Result::Ok)
        {
            auto updateCount = std::size_t{};
            for (auto p = 0u; p < size; ++p)
                if (particleData.life[particles[p]] > 0) updating[updateCount++] = particles[p];
            if (updateCount != 0) status = evaluateBatch(updateBatch, updating.data(), updateCount, time, quality,
                nullptr, nullptr, nullptr, &spawnEvents);
            if (status == Result::Ok)
            {
                stages[0].path.batchedRuns += size;
                stages[1].path.batchedRuns += updateCount;
            }
        }
        if (status != Result::Ok)
        {
            // Restore the speculative block, then replay Spawn -> Update per particle so an earlier Update failure
            // precedes a later Spawn one.
            for (auto p = 0u; p < size; ++p) particleData.reset(particles[p], 0, realTime);
            spawnEvents.clear();
            spawned = updated = spawnEnd = 0;
            nextId = firstId;
            spawnBatch.enabled = false;
            for (auto p = 0u; p < size; ++p)
            {
                const auto slot = particles[p];
                particleData.reset(slot, nextId++, realTime);
                status = run(slot, 0, time, quality);
                if (status == Result::Ok && particleData.life[slot] > 0) status = run(slot, 1, time, quality);
                if (status != Result::Ok) return status;
                commit(slot);
            }
        }
        else
        {
            for (auto p = 0u; p < size; ++p) commit(particles[p]);
            droppedEvents += spawnEvents.extra;
            if (spawnEvents.constraintSlot != UINT32_MAX) constraints.apply(spawnEvents.constraint);
        }
        count -= static_cast<std::uint32_t>(size);
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
