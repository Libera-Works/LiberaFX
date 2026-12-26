// Batched Render Graph evaluation (#151 fix 2a): decoding a Render Graph into the CPU particle batch plan's column
// steps and running them over a block of particles. Every step does what the interpreter does for one particle
// (LbVfxInstanceEvaluation.cpp, CustomNodeCalls.inl) with the same float operations in the same order.
#include "LbRenderGraphBatch.h"
#include "../Particles/LbCpuParticleBatchDecode.h"
#include "../Particles/LbCpuParticleBatchKernels.h"
#include "../Math/LbCurveLut.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace liberafx::render_graph_batch_detail {
using namespace vfx_runtime_detail;
using cpu_particle_batch_detail::ColumnMap;
using cpu_particle_batch_detail::kLbNoColumn;
using cpu_particle_detail::BatchStep;
using cpu_particle_detail::BatchStepKind;
using cpu_particle_detail::BatchWork;
using cpu_particle_detail::ParticleBatchPlan;
using Fallback = RenderGraphBatchFallback;
using render_graph_detail::sharedByGroup;

auto findNode(const ProgramView& view, const std::uint8_t* id, std::uint32_t& index) noexcept -> bool
{
    for (index = 0; index < view.nodeCount; ++index)
        if (std::memcmp(view.nodeId(index), id, 16) == 0) return true;
    return false;
}

// The steps of every node in program order, as System::decodeBatch builds them for a particle stage without Signal
// commands: a Render Graph only computes values.
auto decodeNodes(const ProgramView& view, ColumnMap& map, ParticleBatchPlan& plan, const std::vector<std::uint32_t>& inputNodes)
    -> Fallback
{
    std::uint32_t operandWords[3 + kLbCustomMaxInputs];
    for (auto index = 0u; index < view.nodeCount; ++index)
    {
        const auto node = view.node(index);
        if (node.guard != kLbNoInput) return Fallback::StatefulGraph;
        if (node.kind == NodeKind::Alias) continue;
        auto count = std::uint8_t{};
        const auto op = cpu_particle_batch_detail::operands(view, node, operandWords, count);
        auto step = BatchStep{};
        step.node = index;
        step.forSelect = cpu_particle_batch_detail::readForSelect(view, node);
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
            if (op == 0 || op >= vm::kLbVmOpCount) return Fallback::Operation;
            const auto& info = vm::kLbVmOperations[op];
            if (!info.batch || count != 1u + info.inputCount) return Fallback::Operation;
            for (auto input = 0u; input < info.inputCount; ++input)
                if (!addInput(operandWords[1 + input], static_cast<std::uint8_t>(info.inputs[input]))) return Fallback::Columns;
            step.kind = BatchStepKind::Table;
            step.op = op;
            if (!map.define(operandWords[0], info.resultWords, step.output)) return Fallback::Columns;
            break;
        }
        case NodeKind::Time:
            // One value for every particle: the evaluator's time (RenderGraphEvaluator::setTime).
            step.kind = BatchStepKind::Time;
            if (count < 1 || !map.define(operandWords[0], 1, step.output)) return Fallback::Columns;
            break;
        case NodeKind::Curve:
            if (count != 6) return Fallback::NodeKind;
            step.kind = BatchStepKind::Curve;
            if (operandWords[1] != kLbNoInput && !addInput(operandWords[1], kLbTypeFloat)) return Fallback::Columns;
            step.aux = operandWords[3];
            step.auxCount = operandWords[4];
            step.table = operandWords[5];
            if (!map.define(operandWords[0], 1, step.output)) return Fallback::Columns;
            break;
        case NodeKind::CustomParameter:
        {
            const auto* descriptor = view.bindings[index].descriptor;
            if (std::find(inputNodes.begin(), inputNodes.end(), index) != inputNodes.end()) return Fallback::InputNode;
            if (descriptor == nullptr || descriptor->execution != CustomExecution::Parameter || descriptor->stateBytes != 0 ||
                descriptor->initialize != nullptr || descriptor->cleanup != nullptr || count < 3 ||
                count != 3u + descriptor->inputCount)
                return Fallback::CustomNode;
            step.kind = descriptor->functionBatch != nullptr ? BatchStepKind::CallBatch : BatchStepKind::Call;
            for (auto input = 0u; input < descriptor->inputCount; ++input)
                if (!addInput(operandWords[3 + input], descriptor->inputTypes[input])) return Fallback::Columns;
            step.aux = static_cast<std::uint32_t>(plan.callConstants.size());
            cpu_particle_batch_detail::callConstants(view, index, *descriptor, operandWords + 3, plan.callConstants);
            if (!map.define(operandWords[2], cpu_particle_batch_detail::outputWords(*descriptor), step.output))
                return Fallback::Columns;
            break;
        }
        case NodeKind::CustomSignal:
        case NodeKind::PhaseTime:
        case NodeKind::CurrentPhase:
        case NodeKind::BranchTime:
            return Fallback::NodeKind;
        default:
            return Fallback::StatefulGraph;
        }
        plan.values.push_back(step);
    }
    return Fallback::None;
}

// The words a step writes and those its input reads.
auto stepOutputWords(const ParticleBatchPlan& plan, const BatchStep& step) noexcept -> std::uint32_t
{
    switch (step.kind)
    {
    case BatchStepKind::Table: return vm::kLbVmOperations[step.op].resultWords;
    case BatchStepKind::Call:
    case BatchStepKind::CallBatch: return cpu_particle_batch_detail::outputWords(*plan.bindings[step.node].descriptor);
    default: return 1;
    }
}

// #487: a step's class is the most frequent of its inputs. A call of a node that is not one of Core's own may give another value
// each time, so it stays with the particles.
void splitSteps(const RenderGraphProgram::Impl& source, RenderGraphBatch& batch)
{
    enum : std::uint8_t { kLbOnce, kLbShared, kLbEach };
    const auto& plan = batch.plan;
    auto& split = batch.split;
    auto classes = std::vector<std::uint8_t>(plan.columns, kLbOnce);
    for (const auto& input : batch.particleInputs)
    {
        const auto& binding = source.inputs[input.input];
        const auto shared = binding.source == RenderGraphInputSource::Particle &&
            sharedByGroup(static_cast<RenderParticleAttribute>(binding.index));
        (shared ? split.sharedInputs : split.eachInputs).push_back(input);
        for (auto lane = input.firstLane; lane < input.endLane; ++lane)
            classes[batch.lanes[lane].column] = shared ? kLbShared : kLbEach;
    }
    auto carried = std::vector<bool>(plan.columns, false);
    const auto carry = [&](std::uint32_t column, std::uint32_t words) {
        for (auto word = 0u; word < words; ++word)
        {
            if (classes[column + word] != kLbShared || carried[column + word]) continue;
            carried[column + word] = true;
            split.carried.push_back(column + word);
        }
    };
    for (const auto& step : plan.values)
    {
        auto level = std::uint8_t{kLbOnce};
        if ((step.kind == BatchStepKind::Call || step.kind == BatchStepKind::CallBatch) &&
            !isPureCustomNode(plan.bindings[step.node].descriptor))
            level = kLbEach;
        for (auto input = 0u; input < step.inputCount; ++input)
            for (auto word = 0u; word < vmTypeWords(plan.inputTypes[step.firstInput + input]); ++word)
                level = std::max(level, classes[plan.inputs[step.firstInput + input] + word]);
        for (auto word = 0u; word < stepOutputWords(plan, step); ++word) classes[step.output + word] = level;
        if (level == kLbEach)
            for (auto input = 0u; input < step.inputCount; ++input)
                carry(plan.inputs[step.firstInput + input], vmTypeWords(plan.inputTypes[step.firstInput + input]));
        (level == kLbOnce ? split.once : level == kLbShared ? split.shared : split.each).push_back(step);
        if (level != kLbOnce) split.most.push_back(step);
    }
    for (const auto& output : batch.outputs) carry(output.column, output.width);
}

auto decode(const RenderGraphProgram::Impl& source, RenderGraphBatch& out) -> RenderGraphBatchFallback
{
    const auto view = ProgramAccess::view(source.program);
    if (view.bindings == nullptr && view.nodeCount != 0) return Fallback::CustomNode;
    if (view.enumSelectCount != 0 || view.logicalInstructionCount != 0) return Fallback::StatefulGraph;
    auto batch = RenderGraphBatch{};
    auto& plan = batch.plan;
    plan.bindings = view.bindings;
    plan.curves = view.bytes + view.curves;
    plan.curveLuts = view.bytes + view.curveLuts;
    auto map = ColumnMap{view, plan, std::vector<std::uint32_t>(view.valueWords, kLbNoColumn), {}, {}};
    // Every constant column is refilled from the instance's defaults once per evaluate call (they hold the view,
    // draw and projection rows setView / setContext wrote), and the particle input words once per block.
    map.uniformWords.emplace_back(0u, view.constantWords);
    struct Range final { std::uint32_t first, end, input; };
    std::vector<Range> particleWords;
    std::vector<std::uint32_t> inputNodes;
    for (auto input = 0u; input < source.inputs.size(); ++input)
    {
        const auto& binding = source.inputs[input];
        auto index = 0u;
        auto parameter = ParameterRecord{};
        if (!findNode(view, binding.node.data(), index) || !view.findParameter(index, 0, parameter)) return Fallback::InputNode;
        // Instance::setParameter writes these as float words; Int32 and Channel parameters convert or check otherwise.
        if (parameter.type == kLbTypeInt32 || (parameter.flags & kLbParameterFlagChannel) != 0 ||
            binding.width > vmTypeWords(parameter.type) || isCustomNode(view.node(index).kind))
            return Fallback::InputNode;
        inputNodes.push_back(index);
        if (binding.source == RenderGraphInputSource::Particle || binding.source == RenderGraphInputSource::ParticleCustom)
            particleWords.push_back({parameter.offset, parameter.offset + binding.width, input});
    }
    const auto status = decodeNodes(view, map, plan, inputNodes);
    if (status != Fallback::None) return status;
    for (const auto& output : source.outputs)
    {
        auto index = 0u;
        if (!findNode(view, output.node.data(), index)) return Fallback::Output;
        const auto node = view.node(index);
        if (node.kind == NodeKind::CustomSignal || node.valueCount == 0) return Fallback::Output;
        const auto record = view.value(node.firstValue);
        const auto words = vmTypeWords(record.type);
        auto column = std::uint32_t{};
        if (words != output.output.width || words == 0 || !map.source(record.offset, words, column)) return Fallback::Output;
        batch.outputs.push_back({column, output.output.offset, static_cast<std::uint8_t>(words), record.type});
    }
    for (const auto& uniform : plan.uniforms)
        for (const auto& range : particleWords)
            if (uniform.word >= range.first && uniform.word < range.end)
                batch.lanes.push_back({uniform.column, range.input, static_cast<std::uint8_t>(uniform.word - range.first)});
    std::stable_sort(batch.lanes.begin(), batch.lanes.end(),
        [](const LaneInput& a, const LaneInput& b) { return a.input < b.input; });
    for (const auto& range : particleWords)
    {
        auto entry = ParticleInput{range.input, 0, 0};
        while (entry.firstLane < batch.lanes.size() && batch.lanes[entry.firstLane].input < range.input) ++entry.firstLane;
        entry.endLane = entry.firstLane;
        while (entry.endLane < batch.lanes.size() && batch.lanes[entry.endLane].input == range.input) ++entry.endLane;
        batch.particleInputs.push_back(entry);
    }
    splitSteps(source, batch);
    out = std::move(batch);
    return Fallback::None;
}

// Instance::callCustom for a block: per particle through `function`, or once through `functionBatch`.
auto call(BatchWork& work, const BatchStep& step, const Instance& instance, std::size_t size) noexcept -> Result
{
    using cpu_particle_batch_kernels_detail::kLbLanes;
    const auto& plan = *work.plan;
    const auto* descriptor = plan.bindings[step.node].descriptor;
    if (descriptor == nullptr) return Result::UnknownCustomNode;
    CustomValueSlot inputSlots[kLbCustomMaxInputs];
    CustomValueSlot outputSlots[kLbCustomMaxOutputs];
    auto inputWords = std::uint32_t{0};
    for (auto input = 0u; input < descriptor->inputCount; ++input)
    {
        const auto words = vmTypeWords(descriptor->inputTypes[input]);
        inputSlots[input] = {descriptor->inputTypes[input], descriptor->inputIsColor[input], static_cast<std::uint16_t>(words), inputWords};
        inputWords += packedWords(words);
    }
    auto outputWords = std::uint32_t{0};
    for (auto output = 0u; output < descriptor->outputCount; ++output)
    {
        const auto words = vmTypeWords(descriptor->outputTypes[output]);
        outputSlots[output] = {descriptor->outputTypes[output], descriptor->outputIsColor[output], static_cast<std::uint16_t>(words), outputWords};
        outputWords += packedWords(words);
    }
    alignas(16) float inputs[kLbCustomMaxInputs * 16];
    alignas(16) float outputs[kLbCustomMaxOutputs * 16];
    alignas(64) std::uint8_t state[64]{};
    auto invocation = CustomNodeInvocation{};
    invocation.inputCount = descriptor->inputCount;
    invocation.inputSlots = inputSlots;
    invocation.outputCount = descriptor->outputCount;
    invocation.outputSlots = outputSlots;
    invocation.constants = plan.callConstants.data() + step.aux;
    invocation.constantCount = inputWords;
    invocation.state = state;
    invocation.stateBytes = descriptor->stateBytes;
    invocation.context = descriptor->context;
    InstanceAccess::invocationContext(instance, 0.0, invocation);
    if (step.kind == BatchStepKind::CallBatch)
    {
        const float* inputColumns[kLbCustomMaxInputs * 16];
        float* outputColumns[kLbCustomMaxOutputs * 16];
        auto inputCount = 0u, outputCount = 0u;
        for (auto input = 0u; input < descriptor->inputCount; ++input)
            for (auto word = 0u; word < inputSlots[input].words; ++word)
                inputColumns[inputCount++] = work.column(plan.inputs[step.firstInput + input] + word);
        for (auto output = 0u; output < descriptor->outputCount; ++output)
            for (auto word = 0u; word < outputSlots[output].words; ++word)
                outputColumns[outputCount++] = work.column(step.output + outputSlots[output].offset + word);
        const auto status = descriptor->functionBatch(invocation, size, inputColumns, outputColumns);
        if (status != Result::Ok) return status;
        auto finite = true;
        for (auto output = 0u, column = 0u; output < descriptor->outputCount; ++output)
            for (auto word = 0u; word < outputSlots[output].words; ++word, ++column)
                if (outputSlots[output].type != kLbTypeInt32)
                    finite &= cpu_particle_batch_kernels_detail::finiteWords(outputColumns[column], 1, size);
        return finite ? Result::Ok : Result::NonFinite;
    }
    invocation.inputs = inputs;
    invocation.outputs = outputs;
    for (auto p = std::size_t{}; p < size; ++p)
    {
        for (auto input = 0u; input < descriptor->inputCount; ++input)
        {
            const auto* column = work.column(plan.inputs[step.firstInput + input]);
            for (auto word = 0u; word < inputSlots[input].words; ++word)
                std::memcpy(inputs + inputSlots[input].offset + word, column + std::size_t{word} * kLbLanes + p, sizeof(float));
        }
        const auto status = descriptor->function(invocation);
        if (status != Result::Ok && status != Result::ValueReplaced) return status;
        for (auto output = 0u; output < descriptor->outputCount; ++output)
        {
            if (outputSlots[output].type == kLbTypeInt32) continue;
            for (auto word = 0u; word < outputSlots[output].words; ++word)
                if (!cpu_particle_batch_kernels_detail::finiteWords(outputs + outputSlots[output].offset + word, 1, 1))
                    return Result::NonFinite;
        }
        for (auto word = 0u; word < outputWords; ++word)
            std::memcpy(work.column(step.output + word) + p, outputs + word, sizeof(float));
    }
    return Result::Ok;
}

auto run(RenderGraphBatch& batch, const std::vector<BatchStep>& steps, const Instance& instance, float time, std::size_t size) noexcept -> Result
{
    const auto& plan = batch.plan;
    auto& work = batch.work;
    for (const auto& step : steps)
    {
        auto* out = work.column(step.output);
        auto status = Result::Ok;
        if (step.forSelect && step.kind != BatchStepKind::Table && !cpu_particle_batch_kernels_detail::readsFinite(work, step, size))
            return Result::NonFinite; // #359: the interpreter keeps the NaN of such a node
        switch (step.kind)
        {
        case BatchStepKind::Table: status = cpu_particle_batch_kernels_detail::table(work, step, size); break;
        case BatchStepKind::Time: std::fill_n(out, size, time); break;
        case BatchStepKind::Curve:
        {
            const auto* source = step.inputCount != 0 ? work.column(plan.inputs[step.firstInput]) : nullptr;
            const auto* keys = plan.curves + std::size_t{step.aux} * kLbCurveKeySize;
            const auto lut = step.table != kLbNoCurveLut ? readCurveLut(plan.curveLuts, step.table) : CurveLut{};
            for (auto p = std::size_t{}; p < size; ++p)
            {
                const auto sampleTime = source ? static_cast<double>(source[p]) : static_cast<double>(time);
                if (!std::isfinite(sampleTime)) return Result::NonFinite;
                const auto value = step.table != kLbNoCurveLut ? curveLutLookup(lut, static_cast<float>(sampleTime))
                    : static_cast<float>(evaluateCurve(keys, step.auxCount, sampleTime));
                if (!std::isfinite(value)) return Result::NonFinite;
                out[p] = value;
            }
            break;
        }
        case BatchStepKind::Call:
        case BatchStepKind::CallBatch: status = call(work, step, instance, size); break;
        default: return Result::InvalidArgument;
        }
        if (status != Result::Ok) return status;
    }
    return Result::Ok;
}
} // namespace liberafx::render_graph_batch_detail
