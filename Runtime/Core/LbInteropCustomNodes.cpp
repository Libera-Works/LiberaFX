// #139 runtime custom nodes and full host options through the C ABI (liberafx/LbInteropCustomNodes.h).
#include "LbInteropInternal.h"
#include "liberafx/LbInteropCustomNodes.h"
#include "liberafx/host/LbProjectNodes.h"

#include <deque>

namespace liberafx::interop_detail {
namespace interop_custom_nodes_detail {

struct Record final {
    LiberaCustomNodeDescriptor c{};
};

// Registration snapshots are immutable and never freed: hosts copy descriptors, but host pools may keep the array.
struct Snapshot final {
    std::vector<CustomNodeDescriptor> descriptors;
    std::vector<CustomNodePolicy> policies;
};

std::mutex registrationMutex;
std::deque<Record> records;
std::vector<std::unique_ptr<Snapshot>> snapshots;
const Snapshot* current = nullptr;

auto fromCallback(std::int32_t value) noexcept -> Result
{
    if (value == LIBERA_ARITHMETIC_OVERFLOW) return Result::ArithmeticOverflow;
    if (value == LIBERA_COUNTER_OVERFLOW) return Result::CounterOverflow;
    if (value >= 0 && value <= static_cast<std::int32_t>(Result::InstructionBudgetExceeded))
        return static_cast<Result>(value);
    return Result::InvalidArgument;
}

auto invoke(CustomNodeInvocation& in) noexcept -> Result
{
    const auto& record = *static_cast<const Record*>(in.context);
    auto call = LiberaCustomNodeInvocation{};
    call.structSize = sizeof(call);
    static_assert(sizeof(LiberaValueSlot) == sizeof(CustomValueSlot), "LiberaValueSlot mirrors CustomValueSlot.");
    call.inputCount = in.inputCount;
    call.outputCount = in.outputCount;
    call.inputSlots = reinterpret_cast<const LiberaValueSlot*>(in.inputSlots);
    call.outputSlots = reinterpret_cast<const LiberaValueSlot*>(in.outputSlots);
    call.inputs = in.inputs;
    call.outputs = in.outputs;
    call.constantCount = static_cast<std::uint32_t>(in.constantCount);
    call.constants = in.constants;
    call.state = in.state;
    call.stateBytes = in.stateBytes;
    call.context = record.c.context;
    call.time = in.time;
    call.effectTime = in.effectTime;
    call.frameDelta = in.frameDelta;
    call.realEffectTime = in.realEffectTime;
    call.realInstanceAge = in.realInstanceAge;
    call.realFrameDelta = in.realFrameDelta;
    call.hasTimeContext = in.hasTimeContext ? 1u : 0u;
    call.qualityTier = in.quality ? static_cast<std::uint32_t>(in.quality->tier) : 0u;
    call.pointSetCounts = in.pointSetCounts;
    call.pointSetCountSize = in.pointSetCountSize;
    call.selectedBranch = in.selectedBranch;
    call.deferSignal = in.deferSignal ? 1u : 0u;
    call.delaySeconds = in.delaySeconds;
    call.forceScope = in.forceScope;
    call.enterPhase = in.enterPhase;
    const auto result = fromCallback(record.c.function(&call));
    in.selectedBranch = static_cast<std::uint8_t>(call.selectedBranch > 0xff ? 0xff : call.selectedBranch);
    in.deferSignal = call.deferSignal != 0;
    in.delaySeconds = call.delaySeconds;
    in.forceScope = static_cast<std::uint8_t>(call.forceScope);
    in.enterPhase = static_cast<std::uint8_t>(call.enterPhase);
    return result;
}

auto invokeBatch(CustomNodeInvocation& in, std::size_t count, const float* const* inputColumns,
                 float* const* outputColumns) noexcept -> Result
{
    const auto& record = *static_cast<const Record*>(in.context);
    auto call = LiberaCustomNodeInvocation{};
    call.structSize = sizeof(call);
    call.inputCount = in.inputCount;
    call.outputCount = in.outputCount;
    call.inputSlots = reinterpret_cast<const LiberaValueSlot*>(in.inputSlots);
    call.outputSlots = reinterpret_cast<const LiberaValueSlot*>(in.outputSlots);
    call.constantCount = static_cast<std::uint32_t>(in.constantCount);
    call.constants = in.constants;
    call.state = in.state;
    call.stateBytes = in.stateBytes;
    call.context = record.c.context;
    call.time = in.time;
    call.effectTime = in.effectTime;
    call.frameDelta = in.frameDelta;
    call.hasTimeContext = in.hasTimeContext ? 1u : 0u;
    call.qualityTier = in.quality ? static_cast<std::uint32_t>(in.quality->tier) : 0u;
    return fromCallback(record.c.functionBatch(&call, count, inputColumns, outputColumns));
}

auto initialize(void* state, std::size_t bytes, void* context) noexcept -> Result
{
    const auto& record = *static_cast<const Record*>(context);
    return fromCallback(record.c.initialize(state, bytes, record.c.context));
}

void cleanup(void* state, std::size_t bytes, void* context) noexcept
{
    const auto& record = *static_cast<const Record*>(context);
    record.c.cleanup(state, bytes, record.c.context);
}

auto valid(const LiberaCustomNodeDescriptor& c) -> bool
{
    if (c.structSize < sizeof(c) || !c.function || c.reserved) return false;
    if (c.execution != LIBERA_CUSTOM_EXECUTION_PARAMETER && c.execution != LIBERA_CUSTOM_EXECUTION_SIGNAL) return false;
    if (c.reserved0 || c.inputCount > LIBERA_CUSTOM_MAX_INPUTS || c.outputCount > LIBERA_CUSTOM_MAX_OUTPUTS ||
        c.branchCount > LIBERA_CUSTOM_MAX_BRANCHES)
        return false;
    if (c.execution == LIBERA_CUSTOM_EXECUTION_PARAMETER ? (c.outputCount == 0 || c.branchCount != 0)
                                                         : c.outputCount != 0)
        return false;
    for (auto index = 0u; index < c.inputCount; ++index)
        if (c.inputTypes[index] < LIBERA_VM_FLOAT || c.inputTypes[index] > LIBERA_VM_MATRIX4X4 || c.inputIsColor[index] > 1 ||
            (c.inputIsColor[index] && c.inputTypes[index] != LIBERA_VM_FLOAT4))
            return false;
    for (auto index = 0u; index < c.outputCount; ++index)
        if (c.outputTypes[index] < LIBERA_VM_FLOAT || c.outputTypes[index] > LIBERA_VM_MATRIX4X4 ||
            c.outputIsColor[index] > 1 || (c.outputIsColor[index] && c.outputTypes[index] != LIBERA_VM_FLOAT4))
            return false;
    const auto alignment = c.stateAlignment ? c.stateAlignment : 16u;
    if (alignment < 16 || alignment > 64 || (alignment & (alignment - 1))) return false;
    return true;
}

auto toCore(const Record& record) -> CustomNodeDescriptor
{
    const auto& c = record.c;
    auto descriptor = CustomNodeDescriptor{};
    std::memcpy(descriptor.typeId, c.typeId, 16);
    descriptor.abiVersion = c.abiVersion;
    descriptor.execution = static_cast<CustomExecution>(c.execution);
    descriptor.inputCount = static_cast<std::uint8_t>(c.inputCount);
    std::memcpy(descriptor.inputTypes, c.inputTypes, sizeof(descriptor.inputTypes));
    std::memcpy(descriptor.inputIsColor, c.inputIsColor, sizeof(descriptor.inputIsColor));
    descriptor.outputCount = static_cast<std::uint8_t>(c.outputCount);
    std::memcpy(descriptor.outputTypes, c.outputTypes, sizeof(descriptor.outputTypes));
    std::memcpy(descriptor.outputIsColor, c.outputIsColor, sizeof(descriptor.outputIsColor));
    descriptor.branchCount = static_cast<std::uint8_t>(c.branchCount);
    descriptor.stateBytes = static_cast<std::size_t>(c.stateBytes);
    descriptor.stateAlignment = c.stateAlignment ? c.stateAlignment : 16u;
    descriptor.function = invoke;
    descriptor.functionBatch = c.functionBatch ? invokeBatch : nullptr;
    descriptor.initialize = c.initialize ? initialize : nullptr;
    descriptor.cleanup = c.cleanup ? cleanup : nullptr;
    descriptor.context = const_cast<Record*>(&record);
    return descriptor;
}

} // namespace interop_custom_nodes_detail
using namespace interop_custom_nodes_detail;

auto customNodeRegistry() -> host::ProjectNodeRegistry
{
    auto lock = std::lock_guard<std::mutex>(registrationMutex);
    if (!current) return host::projectNodes();
    return {current->descriptors.data(), current->descriptors.size(), current->policies.data(),
        current->policies.size()};
}

} // namespace liberafx::interop_detail

using namespace liberafx::interop_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_custom_nodes_register(const LiberaCustomNodeDescriptor* descriptors,
    uint32_t count)
{
    if (!descriptors || !count) return LIBERA_INVALID_ARGUMENT;
    try {
        auto lock = std::lock_guard<std::mutex>(registrationMutex);
        const auto project = liberafx::host::projectNodes();
        if (project.policyCount && !project.policies) return LIBERA_INVALID_ARGUMENT;
        auto next = std::make_unique<Snapshot>();
        if (current) {
            *next = *current;
        } else {
            next->descriptors.assign(project.descriptors, project.descriptors + project.count);
            next->policies.assign(project.policies, project.policies + project.policyCount);
        }
        const auto taken = [&](const std::uint8_t id[16]) {
            for (const auto& existing : next->descriptors)
                if (std::memcmp(existing.typeId, id, 16) == 0) return true;
            return false;
        };
        for (auto index = 0u; index < count; ++index) {
            if (!valid(descriptors[index])) return LIBERA_INVALID_ARGUMENT;
            if (taken(descriptors[index].typeId)) return LIBERA_BUSY;
            for (auto other = 0u; other < index; ++other)
                if (std::memcmp(descriptors[other].typeId, descriptors[index].typeId, 16) == 0) return LIBERA_BUSY;
        }
        const auto first = records.size();
        try {
            for (auto index = 0u; index < count; ++index) {
                records.push_back({descriptors[index]});
                const auto& record = records.back();
                const auto descriptor = toCore(record);
                next->descriptors.push_back(descriptor);
                auto policy = liberafx::CustomNodePolicy{};
                policy.descriptor = descriptor;
                policy.reusable = record.c.reusable != 0;
                policy.workerSafe = record.c.workerSafe != 0;
                policy.parallelPreparation = record.c.parallelPreparation != 0;
                next->policies.push_back(policy);
            }
            snapshots.push_back(std::move(next));
        } catch (...) {
            records.resize(first);
            throw;
        }
        current = snapshots.back().get();
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_custom_nodes_count(uint32_t* outCount)
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = static_cast<uint32_t>(customNodeRegistry().count);
    return LIBERA_OK;
}

} // extern "C"
