// CPU particle batch plan (#144 stage 4): decoding a stage program into column steps, and the Update/Spawn drivers.
// The kernels are in LbCpuParticleBatchKernels.cpp. Design: docs/design/vm-typed-values.md, "Batch (SoA)".
#include "LbCpuParticlesInternal.h"
#include "../LbVfxProgramAccess.h"
#include "../LbVfxRuntimeValueInternal.h"

#include <algorithm>
#include <deque>

namespace liberafx::cpu_particle_batch_detail {
using namespace vfx_runtime_detail;
using cpu_particle_detail::Callback;
using cpu_particle_detail::System;

constexpr auto kLbNoColumn = std::uint32_t{0xffffffffu};
constexpr auto kLbRouteRecordSize = std::size_t{12};

// Particle parameter operations whose result depends only on the particle, the system's start-of-step snapshots
// and their inputs, so a block may evaluate them in any order: custom channel and location reads, random
// emitter shapes, the emitter delta rows, Read Particle By ID, Particle Path Position and Point Set reads.
inline auto pureParticleOperation(std::uint32_t operation) noexcept -> bool
{
    return operation == 0x19 || (operation >= 0x1A && operation <= 0x1D) || (operation >= 0x42 && operation <= 0x44) ||
           (operation >= 0x5c && operation <= 0x60) || operation == 0x6A || operation == 0x6B || operation == 0x6C ||
           operation == 0x90 || (operation >= 0x92 && operation <= 0x97) || operation == 0x99 || operation == 0x9a;
}

// Particle Signal operations the batch runs as commands: the attribute setters, Particle Move, Set Custom and the
// Location write. The entry (operation 5) only starts the chain.
inline auto commandOperation(std::uint32_t operation) noexcept -> bool
{
    return (operation >= 0x20 && operation <= 0x27) || operation == 0x98;
}

auto particleCallback(const CustomNodeDescriptor* descriptor, const System& system) noexcept -> const Callback*
{
    if (descriptor == nullptr || descriptor->function != System::invoke || descriptor->context == nullptr) return nullptr;
    const auto* callback = static_cast<const Callback*>(descriptor->context);
    return callback->system == &system ? callback : nullptr;
}

// Maps program value words to plan columns in program order (distribution builds reuse words: liveness).
struct ColumnMap final {
    const ProgramView& view;
    cpu_particle_detail::ParticleBatchPlan& plan;
    std::vector<std::uint32_t> words;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> constants;
    // Constant words [first, end) that bound stage inputs overwrite every step (System::refreshBatchInputs).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> uniformWords;

    auto uniform(std::uint32_t offset, std::uint32_t count) const noexcept -> bool
    {
        for (const auto& range : uniformWords)
            if (offset < range.second && range.first < offset + count) return true;
        return false;
    }

    // The first column of a source of `count` words; false when it is not one contiguous defined value.
    auto source(std::uint32_t operand, std::uint32_t count, std::uint32_t& column) -> bool
    {
        if ((operand & kLbConstantBit) != 0)
        {
            const auto offset = operand & ~kLbConstantBit;
            if (offset > view.constantWords || count > view.constantWords - offset) return false;
            const auto key = (std::uint64_t{offset} << 8) | count;
            for (const auto& entry : constants)
            {
                if (entry.first == key)
                {
                    column = entry.second;
                    return true;
                }
            }
            float buffer[16]{};
            if (count > 16) return false;
            for (auto word = 0u; word < count; ++word) buffer[word] = view.constantWord(offset + word);
            if (!plan.constant(buffer, count, column)) return false;
            constants.emplace_back(key, column);
            // The whole column is refreshed: words outside the bound range keep their program value.
            if (uniform(offset, count))
                for (auto word = 0u; word < count; ++word) plan.uniforms.push_back({column + word, offset + word});
            return true;
        }
        if (operand > words.size() || count > words.size() - operand) return false;
        column = words[operand];
        if (column == kLbNoColumn) return false;
        for (auto word = 1u; word < count; ++word)
        {
            if (words[operand + word] != column + word) return false;
        }
        return true;
    }
    // Fresh columns for a result of `count` words written at program word `target`.
    auto define(std::uint32_t target, std::uint32_t count, std::uint32_t& column) -> bool
    {
        if (target > words.size() || count > words.size() - target || !plan.allocate(count, column)) return false;
        for (auto word = 0u; word < count; ++word) words[target + word] = column + word;
        return true;
    }
};

auto operands(const ProgramView& view, const NodeRecord& node, std::uint32_t* out, std::uint8_t& count) noexcept -> std::uint16_t
{
    const auto* instruction = view.bytes + view.code + node.code;
    const auto header = readInstruction(instruction);
    count = header.operandCount;
    std::memcpy(out, instruction + 4, std::size_t{count} * 4);
    return header.op;
}

// The packed defaults of a custom call, as Instance::gatherInputs builds them.
void callConstants(const ProgramView& view, std::uint32_t node, const CustomNodeDescriptor& descriptor,
    const std::uint32_t* sources, std::vector<float>& out)
{
    auto offset = std::uint32_t{0};
    auto packed = std::vector<float>(std::size_t{descriptor.inputCount} * 16, 0.0f);
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        const auto words = vmTypeWords(descriptor.inputTypes[input]);
        auto parameter = ParameterRecord{};
        if (view.findParameter(node, static_cast<std::uint8_t>(input), parameter))
        {
            const auto count = std::min(words, vmTypeWords(parameter.type));
            for (auto word = 0u; word < count; ++word) packed[offset + word] = view.constantWord(parameter.offset + word);
        }
        else if ((sources[input] & kLbConstantBit) != 0)
        {
            for (auto word = 0u; word < words; ++word) packed[offset + word] = view.constantWord((sources[input] & ~kLbConstantBit) + word);
        }
        offset += packedWords(words);
    }
    packed.resize(std::max<std::size_t>(offset, 1));
    out.insert(out.end(), packed.begin(), packed.end());
}

auto outputWords(const CustomNodeDescriptor& descriptor) noexcept -> std::uint32_t
{
    auto words = std::uint32_t{0};
    for (auto output = 0u; output < descriptor.outputCount; ++output) words += packedWords(vmTypeWords(descriptor.outputTypes[output]));
    return words;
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

auto routeTargets(const ProgramView& view, std::uint32_t source, std::vector<std::uint32_t>& out) -> void
{
    for (auto index = 0u; index < view.routeCount; ++index)
    {
        const auto* record = view.bytes + view.routes + std::size_t{index} * kLbRouteRecordSize;
        if (read32(record) == source && record[4] == 0) out.push_back(read32(record + 8));
    }
}
} // namespace liberafx::cpu_particle_batch_detail

namespace liberafx::cpu_particle_detail {
using namespace vfx_runtime_detail;
using namespace cpu_particle_batch_detail;

void System::buildBatches()
{
    buildBatch(1);
    // Births can be reordered only when both stages have no external effects.
    if (updateBatch.enabled) buildBatch(0);
}

auto System::decodeBatch(std::uint32_t stageIndex, ParticleBatchPlan& plan) -> bool
{
    const auto& stage = stages[stageIndex];
    if (!nonzero(stage.entry)) return false;
    const auto view = ProgramAccess::view(stage.program);
    if (view.bindings == nullptr || view.enumSelectCount != 0 || view.logicalInstructionCount != 0) return false;
    plan.bindings = view.bindings;
    plan.curves = view.bytes + view.curves;
    auto map = ColumnMap{view, plan, std::vector<std::uint32_t>(view.valueWords, kLbNoColumn), {}, {}};
    // Bound inputs (io kind 0 with a root source: the Emitter Matrix rows, named Particle Inputs) are sampled once per
    // step and are the same for every particle, so their parameter words become per-step constant columns. Outputs
    // and Signal ports publish per particle and keep the interpreter.
    std::vector<std::uint32_t> boundNodes;
    for (const auto& io : stage.io)
    {
        if (io.kind != 0) return false;
        if (!nonzero(io.root)) continue;
        auto index = 0u;
        while (index < view.nodeCount && std::memcmp(view.nodeId(index), io.node.data(), 16) != 0) ++index;
        auto parameter = ParameterRecord{};
        if (index == view.nodeCount || !view.findParameter(index, 0, parameter)) return false;
        const auto words = vmTypeWords(parameter.type);
        if (io.width > words || parameter.offset > view.constantWords || words > view.constantWords - parameter.offset) return false;
        map.uniformWords.emplace_back(parameter.offset, parameter.offset + words);
        boundNodes.push_back(index);
    }
    std::vector<std::uint32_t> signalNodes;
    auto entry = kLbNoInput;
    std::uint32_t operandWords[3 + kLbCustomMaxInputs];
    for (auto index = 0u; index < view.nodeCount; ++index)
    {
        const auto node = view.node(index);
        if (node.guard != kLbNoInput) return false;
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
        switch (node.kind)
        {
        case NodeKind::Operation:
        case NodeKind::EnumValue:
        {
            if (op == 0 || op >= vm::kLbVmOpCount) return false;
            const auto& info = vm::kLbVmOperations[op];
            if (!info.batch || count != 1u + info.inputCount) return false;
            for (auto input = 0u; input < info.inputCount; ++input)
                if (!addInput(operandWords[1 + input], static_cast<std::uint8_t>(info.inputs[input]))) return false;
            step.kind = BatchStepKind::Table;
            step.op = op;
            if (!map.define(operandWords[0], info.resultWords, step.output)) return false;
            break;
        }
        case NodeKind::Time:
            step.kind = BatchStepKind::Time;
            if (count < 1 || !map.define(operandWords[0], 1, step.output)) return false;
            break;
        case NodeKind::Curve:
            if (count != 5) return false;
            step.kind = BatchStepKind::Curve;
            if (operandWords[1] != kLbNoInput && !addInput(operandWords[1], kLbTypeFloat)) return false;
            step.aux = operandWords[3];
            step.auxCount = operandWords[4];
            if (!map.define(operandWords[0], 1, step.output)) return false;
            break;
        case NodeKind::CustomParameter:
        {
            const auto* descriptor = view.bindings[index].descriptor;
            // A call packs its input defaults when the plan is built; a bound input on it would change per step.
            if (std::find(boundNodes.begin(), boundNodes.end(), index) != boundNodes.end()) return false;
            if (descriptor == nullptr || descriptor->execution != CustomExecution::Parameter || descriptor->stateBytes != 0 ||
                descriptor->initialize != nullptr || descriptor->cleanup != nullptr || count < 3 ||
                count != 3u + descriptor->inputCount)
                return false;
            const auto* callback = particleCallback(descriptor, *this);
            if (descriptor->function == System::invoke && callback == nullptr) return false;
            if (callback != nullptr)
            {
                const auto operation = callback->operation;
                if (operation >= 0x10 && operation <= 0x18) step.kind = BatchStepKind::Attribute;
                else if (operation == 0x49) step.kind = BatchStepKind::LifetimeColor;
                else if (pureParticleOperation(operation)) step.kind = BatchStepKind::Call;
                else return false;
                step.op = static_cast<std::uint16_t>(operation);
            }
            else step.kind = descriptor->functionBatch != nullptr ? BatchStepKind::CallBatch : BatchStepKind::Call;
            for (auto input = 0u; input < descriptor->inputCount; ++input)
                if (!addInput(operandWords[3 + input], descriptor->inputTypes[input])) return false;
            step.aux = static_cast<std::uint32_t>(plan.callConstants.size());
            callConstants(view, index, *descriptor, operandWords + 3, plan.callConstants);
            if (!map.define(operandWords[2], outputWords(*descriptor), step.output)) return false;
            break;
        }
        case NodeKind::CustomSignal:
        {
            const auto* callback = particleCallback(view.bindings[index].descriptor, *this);
            if (callback == nullptr) return false;
            if (callback->operation == 5)
            {
                if (std::memcmp(view.nodeId(index), stage.entry.data(), 16) != 0 || entry != kLbNoInput) return false;
                entry = index;
            }
            else if (!commandOperation(callback->operation) || view.bindings[index].descriptor->branchCount != 1) return false;
            signalNodes.push_back(index);
            continue;
        }
        default:
            // Logical nodes, Enum Select, Phase Time, Current Phase and Branch Time keep per-instance state.
            return false;
        }
        plan.values.push_back(step);
    }
    if (entry == kLbNoInput) return false;
    // The Signal chain, in the dispatcher's FIFO order. Commands read the values as the evaluation left them.
    std::vector<std::uint32_t> visited;
    std::deque<std::uint32_t> queue{entry};
    std::vector<std::uint32_t> targets;
    while (!queue.empty())
    {
        const auto index = queue.front();
        queue.pop_front();
        if (std::find(visited.begin(), visited.end(), index) != visited.end()) return false;
        if (std::find(signalNodes.begin(), signalNodes.end(), index) == signalNodes.end()) return false;
        visited.push_back(index);
        if (index != entry)
        {
            const auto* descriptor = view.bindings[index].descriptor;
            const auto* callback = particleCallback(descriptor, *this);
            auto count = std::uint8_t{};
            operands(view, view.node(index), operandWords, count);
            if (callback == nullptr || count != 2u + descriptor->inputCount) return false;
            auto command = BatchCommand{static_cast<std::uint8_t>(callback->operation), index,
                static_cast<std::uint32_t>(plan.inputs.size()), 0};
            for (auto input = 0u; input < descriptor->inputCount; ++input)
            {
                auto column = std::uint32_t{};
                const auto type = descriptor->inputTypes[input];
                if (vmTypeWords(type) == 0 || !map.source(operandWords[2 + input], vmTypeWords(type), column)) return false;
                plan.inputs.push_back(column);
                plan.inputTypes.push_back(type);
                ++command.inputCount;
            }
            plan.commands.push_back(command);
        }
        targets.clear();
        routeTargets(view, index, targets);
        queue.insert(queue.end(), targets.begin(), targets.end());
        if (visited.size() > view.nodeCount) return false;
    }
    // A Signal node the entry does not reach could be dispatched some other way.
    if (visited.size() != signalNodes.size()) return false;
    auto constantColumns = std::vector<std::uint32_t>{};
    for (const auto& cached : map.constants)
    {
        const auto uniform = std::any_of(plan.uniforms.begin(), plan.uniforms.end(),
            [&](const BatchUniform& entry) { return entry.column == cached.second; });
        if (!uniform) constantColumns.push_back(cached.second);
    }
    plan.fusedLifetimeColors = fuseLifetimeColor(plan, constantColumns);
    return true;
}

void System::buildBatch(std::uint32_t stageIndex)
{
    auto plan = ParticleBatchPlan{};
    try
    {
        if (!decodeBatch(stageIndex, plan)) return;
    }
    catch (const std::bad_alloc&)
    {
        return;
    }
    const auto& stage = stages[stageIndex];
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
    }
    catch (const std::bad_alloc&)
    {
        return;
    }
    auto reference = std::make_unique<Instance>();
    if (reference->initialize(stage.program, static_cast<double*>(work.data), stage.workStride / sizeof(double),
            static_cast<double*>(defaults.data), stage.defaultStride) != Result::Ok ||
        reference->bindSignal(stage.entry.data(), handle) != Result::Ok)
        return;
    (stageIndex == 1 ? sharedUpdate : sharedSpawn) = std::move(reference);
    stages[stageIndex].work.reset();
    stages[stageIndex].defaults.reset();
    plan.enabled = true;
    (stageIndex == 1 ? updateBatch : spawnBatch) = std::move(plan);
}

void System::refreshBatchInputs() noexcept
{
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        auto& plan = stageIndex == 1 ? updateBatch : spawnBatch;
        auto* reference = stageIndex == 1 ? sharedUpdate.get() : sharedSpawn.get();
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
        for (const auto& uniform : plan.uniforms) std::fill_n(plan.column(uniform.column), ParticleBatchPlan::batchSize, words[uniform.word]);
    }
}

auto System::updateBatches(double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    constexpr auto lanes = ParticleBatchPlan::batchSize;
    std::array<std::uint32_t, lanes> particles{};
    const auto slots = static_cast<std::uint32_t>(particleData.slots);
    auto cursor = std::uint32_t{};
    const auto retire = [&](std::uint32_t slot) noexcept {
        lifecycleJournal.record(CpuParticleLifecycleKind::Death, particleData, slot);
        recordEventPoint(kLbEventDeath, slot);
        particleData.active[slot] = false;
        --live;
    };
    while (cursor < slots)
    {
        auto size = std::size_t{};
        while (cursor < slots && size < lanes)
        {
            const auto slot = cursor++;
            if (!particleData.active[slot]) continue;
            if (!customUpdateAge) particleData.age[slot] += stepDelta;
            if (particleData.age[slot] >= particleData.life[slot]) retire(slot);
            else particles[size++] = slot;
        }
        if (size == 0) continue;
        auto commandsStarted = false;
        const auto status = evaluateBatch(updateBatch, particles.data(), size, time, quality, &commandsStarted);
        if (status == Result::Ok) continue;
        // Commands already execute in particle order. Only pure-value failures need replay to determine the first
        // observable failure: the block is untouched, so the interpreter replays it, then the rest of the step.
        if (commandsStarted) return status;
        updateBatch.enabled = false;
        for (auto p = 0u; p < size; ++p)
        {
            const auto replayed = run(particles[p], 1, time, quality);
            if (replayed != Result::Ok) return replayed;
            if (particleData.age[particles[p]] >= particleData.life[particles[p]]) retire(particles[p]);
        }
        for (; cursor < slots; ++cursor)
        {
            const auto slot = cursor;
            if (!particleData.active[slot]) continue;
            if (!customUpdateAge) particleData.age[slot] += stepDelta;
            if (particleData.age[slot] >= particleData.life[slot])
            {
                retire(slot);
                continue;
            }
            const auto replayed = run(slot, 1, time, quality);
            if (replayed != Result::Ok) return replayed;
            if (particleData.age[slot] >= particleData.life[slot]) retire(slot);
        }
        return Result::Ok;
    }
    return Result::Ok;
}

auto System::spawnBatches(std::uint32_t count, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    constexpr auto lanes = ParticleBatchPlan::batchSize;
    std::array<std::uint32_t, lanes> particles{}, updating{};
    const auto slots = static_cast<std::uint32_t>(particleData.slots);
    auto cursor = std::uint32_t{};
    const auto commit = [&](std::uint32_t slot) noexcept {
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
        auto status = evaluateBatch(spawnBatch, particles.data(), size, time, quality);
        if (status == Result::Ok)
        {
            auto updateCount = std::size_t{};
            for (auto p = 0u; p < size; ++p)
                if (particleData.life[particles[p]] > 0) updating[updateCount++] = particles[p];
            if (updateCount != 0) status = evaluateBatch(updateBatch, updating.data(), updateCount, time, quality);
        }
        if (status != Result::Ok)
        {
            // Restore the speculative block, then replay Spawn -> Update per particle so an earlier Update failure
            // precedes a later Spawn one.
            for (auto p = 0u; p < size; ++p) particleData.reset(particles[p], 0, realTime);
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
        }
        count -= static_cast<std::uint32_t>(size);
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
