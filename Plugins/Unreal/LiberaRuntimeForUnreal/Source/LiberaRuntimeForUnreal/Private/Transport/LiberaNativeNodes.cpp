#include "LiberaNativeNodes.h"
#include "LiberaNativeNodesInternal.h"
#include "liberafx/engine/Host/LbBuiltinSignals.h"

namespace {
auto CurrentRegistry() -> TSharedRef<const FLiberaNodeRegistrySnapshot, ESPMode::ThreadSafe>&
{
    static auto snapshot = [] {
        auto initial = MakeShared<FLiberaNodeRegistrySnapshot, ESPMode::ThreadSafe>();
        auto descriptor = liberafx::CustomNodeDescriptor{};
        const auto& typeId = liberafx::kLbSignalPassthroughTypeId;
        FMemory::Memcpy(descriptor.typeId, typeId.data(), typeId.size());
        descriptor.abiVersion = 1;
        descriptor.execution = liberafx::CustomExecution::Signal;
        descriptor.branchCount = 1;
        descriptor.function = liberafx::signalPassthrough;
        initial->descriptors.Add(descriptor);
        return TSharedRef<const FLiberaNodeRegistrySnapshot, ESPMode::ThreadSafe>(initial);
    }();
    return snapshot;
}

auto IsValidDescriptor(const liberafx::CustomNodeDescriptor& descriptor) -> bool
{
    // Custom node ABI v2 (#144): port types are LbVmType ids 1-8 (Float..Matrix4x4); a Color port is a Float4.
    constexpr auto Float4 = uint8{4};
    constexpr auto Matrix4x4 = uint8{8};
    auto validPort = [&](uint8 type, uint8 isColor) {
        return type >= 1 && type <= Matrix4x4 && isColor <= 1 && (!isColor || type == Float4);
    };
    auto hasIdentity = false;
    for (auto byte : descriptor.typeId) hasIdentity |= byte != 0;
    if (!hasIdentity || descriptor.abiVersion == 0 || !descriptor.function ||
        descriptor.inputCount > liberafx::kLbCustomMaxInputs ||
        descriptor.stateBytes > static_cast<uint64>(MAX_int64) - 7) return false;
    if (descriptor.execution == liberafx::CustomExecution::Parameter)
    {
        if (descriptor.outputCount < 1 || descriptor.outputCount > liberafx::kLbCustomMaxOutputs ||
            descriptor.branchCount != 0) return false;
    }
    else if (descriptor.execution == liberafx::CustomExecution::Signal)
    {
        if (descriptor.outputCount != 0 || descriptor.branchCount < 1 ||
            descriptor.branchCount > liberafx::kLbCustomMaxBranches) return false;
    }
    else return false;
    for (auto index = 0; index < descriptor.inputCount; ++index)
        if (!validPort(descriptor.inputTypes[index], descriptor.inputIsColor[index])) return false;
    for (auto index = 0; index < descriptor.outputCount; ++index)
        if (!validPort(descriptor.outputTypes[index], descriptor.outputIsColor[index])) return false;
    return true;
}
}

auto LiberaNativeNodeSnapshot() -> TSharedRef<const FLiberaNodeRegistrySnapshot, ESPMode::ThreadSafe>
{
    check(IsInGameThread());
    return CurrentRegistry();
}

auto FLiberaNativeNodes::Register(TConstArrayView<liberafx::CustomNodeDescriptor> descriptors) -> ELiberaRuntimeResult
{
    return Register(descriptors, {});
}
auto FLiberaNativeNodes::Register(TConstArrayView<liberafx::CustomNodeDescriptor> descriptors,
                                 TConstArrayView<liberafx::CustomNodePolicy> policies) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (descriptors.IsEmpty() && policies.IsEmpty())
        return ELiberaRuntimeResult::InvalidArgument;
    auto candidate = MakeShared<FLiberaNodeRegistrySnapshot, ESPMode::ThreadSafe>();
    candidate->descriptors = CurrentRegistry()->descriptors;
    candidate->policies = CurrentRegistry()->policies;
    for (const auto& descriptor : descriptors)
    {
        if (!IsValidDescriptor(descriptor)) return ELiberaRuntimeResult::InvalidArgument;
        for (const auto& previous : candidate->descriptors)
            if (previous.abiVersion == descriptor.abiVersion &&
                FMemory::Memcmp(previous.typeId, descriptor.typeId, sizeof(descriptor.typeId)) == 0)
                return ELiberaRuntimeResult::InvalidArgument;
        candidate->descriptors.Add(descriptor);
    }
    for (const auto &policy : policies)
    {
        const auto found = candidate->descriptors.ContainsByPredicate(
            [&](const auto &descriptor) { return liberafx::sameCustomNodeDescriptor(descriptor, policy.descriptor); });
        const auto duplicate = candidate->policies.ContainsByPredicate(
            [&](const auto &existing)
            { return liberafx::sameCustomNodeDescriptor(existing.descriptor, policy.descriptor); });
        if (!found || duplicate)
            return ELiberaRuntimeResult::InvalidArgument;
        candidate->policies.Add(policy);
    }
    CurrentRegistry() = candidate;
    return ELiberaRuntimeResult::Ok;
}
