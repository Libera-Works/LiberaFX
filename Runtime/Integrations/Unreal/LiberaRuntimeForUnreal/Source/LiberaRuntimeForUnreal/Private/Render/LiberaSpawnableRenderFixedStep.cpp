// #147 (docs/design/time-determinism.md, "Fixed step"): a fixed-step effect's GPU programs are dispatched once per step
// of the host advance. Each step reads the inputs Core recorded after that step (SpawnableHost::fixedStepValue): the
// burst counter (every GPU spawn, rate and bursts, goes through it) and the dynamic spawn rate, with the emission
// window of that step, so a burst is born in the step that holds its trigger at any frame rate.
#include "LiberaSpawnableRenderStateImpl.h"

static_assert(FLiberaGpuEffectValues::RowCount == sizeof(FLiberaScopedGpuDispatch::FStep::EffectRows) / sizeof(FVector4f));

ELiberaRuntimeResult FLiberaSpawnableRenderState::FImpl::ReadScopeValue(FGuid container, int64 instance, FGuid node,
    int32 fixedStep, FVector4& value, int32& width) const
{
    if (fixedStep >= 0)
        return Owner.ReadFixedStepValue(container, container.IsValid() ? instance : 0, node, fixedStep, value, width);
    return container.IsValid() ? Owner.ReadChildValue(container, instance, node, value, width)
                               : Owner.ReadRootValue(node, value, width);
}

// Every scope's GPU inputs (the root's and every Spawnable Group template's, whether an instance runs yet or not) are
// watched from the start step on, so Core records them from the first step of every instance.
bool FLiberaSpawnableRenderState::FImpl::WatchFixedStepInputs()
{
    auto ok = true;
    for (const auto& definition : Definitions)
    {
        for (const auto& burst : definition.Value->GpuBurstTriggers)
            ok = ok && Owner.WatchFixedStepValue(burst.Value.Key) == ELiberaRuntimeResult::Ok &&
                Owner.WatchFixedStepValue(burst.Value.Value) == ELiberaRuntimeResult::Ok;
        for (const auto& rate : definition.Value->GpuSpawnRates)
            ok = ok && Owner.WatchFixedStepValue(rate.Value.Key) == ELiberaRuntimeResult::Ok;
        for (const auto& rows : definition.Value->GpuEmitterTransforms)
            for (const auto& row : rows.Value) ok = ok && Owner.WatchFixedStepValue(row) == ELiberaRuntimeResult::Ok;
        for (const auto& rows : definition.Value->GpuDiscontinuity)
            for (const auto& row : rows.Value) ok = ok && Owner.WatchFixedStepValue(row) == ELiberaRuntimeResult::Ok;
    }
    return ok || Fail(TEXT("Could not watch the fixed-step GPU inputs."));
}

bool FLiberaSpawnableRenderState::FImpl::StageFixedSteps(FInstance& instance, int32 gpuIndex, int32 steps,
    FLiberaScopedGpuDispatch& dispatch)
{
    const auto& system = instance.GpuRuntimeNodeIds[gpuIndex];
    const auto* burstPair = instance.Definition->GpuBurstTriggers.Find(system);
    const auto* rate = instance.Definition->GpuSpawnRates.Find(system);
    const auto read = [&](const FGuid& node, int32 index, FVector4& value, int32& width)
    {
        return ReadScopeValue(instance.Container, instance.Id, node, index, value, width);
    };
    dispatch.Burst = 0;
    dispatch.Steps.Reset();
    auto counter = instance.GpuBurstCounters.FindRef(system);
    // The first step starts where the instance's last frame ended (or where it began this frame).
    auto previousEnd = instance.Previous;
    for (auto index = 0; index < steps; ++index)
    {
        auto end = 0.0;
        if (Owner.ReadFixedStepTime(index, end) != ELiberaRuntimeResult::Ok)
            return Fail(TEXT("Could not read the fixed step time."));
        const auto start = FMath::Max(previousEnd, instance.Previous);
        previousEnd = end;
        if (end <= instance.Previous) continue; // the instance began after this step
        auto open = false;
        auto seconds = 0.0;
        if (Owner.ReadScopeEmissionWindow(instance.Container, instance.Id, start, instance.Started, end, open, seconds) !=
            ELiberaRuntimeResult::Ok)
            return Fail(TEXT("GPU scope emission end could not be read."));
        auto next = FLiberaScopedGpuDispatch::FStep{static_cast<float>(end - start), static_cast<float>(FMath::Min(end - start, seconds))};
        auto connected = false;
        auto effect = FLiberaGpuEffectValues{};
        if (!ReadGpuDrawTransform(*instance.Definition, system, instance.Container, instance.Id, next.Emitter, connected, true,
                false, index) ||
            !ReadGpuEffectValues(*instance.Definition, system, instance.Container, instance.Id, effect, index))
            return false;
        for (auto row = 0; row < FLiberaGpuEffectValues::RowCount; ++row) next.EffectRows[row] = effect.Rows[row];
        if (open && burstPair)
        {
            auto count = FVector4{}, value = FVector4{};
            auto countWidth = int32{}, valueWidth = int32{};
            if (read(burstPair->Key, index, count, countWidth) != ELiberaRuntimeResult::Ok ||
                read(burstPair->Value, index, value, valueWidth) != ELiberaRuntimeResult::Ok ||
                countWidth < 1 || valueWidth < 1 || !FMath::IsFinite(count.X) || !FMath::IsFinite(value.X))
                return Fail(TEXT("GPU burst source is unreadable or non-finite in its own system scope."));
            auto plan = LiberaGpuFrameBoundary::FBurstPlan{};
            if (!LiberaGpuFrameBoundary::BuildBurst(count.X, value.X, counter, false, plan))
                return Fail(TEXT("GPU burst source exceeds finite scheduling range."));
            counter = plan.Counter;
            next.Burst = plan.Burst;
        }
        if (open && rate)
        {
            auto value = FVector4{};
            auto width = int32{};
            if (read(rate->Key, index, value, width) != ELiberaRuntimeResult::Ok || rate->Value >= width)
                return Fail(TEXT("GPU spawn rate source is invalid or could not be read."));
            next.SpawnRate = value[rate->Value];
            if (!FMath::IsFinite(next.SpawnRate) || next.SpawnRate < 0 || next.SpawnRate > 1000000)
                return Fail(TEXT("GPU spawn rate is not finite or outside 0..1000000."), ELiberaRuntimeResult::InvalidArgument);
        }
        dispatch.Steps.Add(next);
    }
    if (burstPair) instance.GpuBurstCounters.Add(system, counter);
    return true;
}
