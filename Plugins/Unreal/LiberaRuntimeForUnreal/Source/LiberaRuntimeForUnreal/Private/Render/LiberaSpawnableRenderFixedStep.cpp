// #147 (docs/design/time-determinism.md, "Fixed step"): a fixed-step effect's GPU programs are dispatched once per step
// of the host advance. Each step reads the inputs Core recorded after that step (SpawnableHost::fixedStepValue): the
// burst counter (every GPU spawn, rate and bursts, goes through it) and the dynamic spawn rate, with the emission
// window of that step, so a burst is born in the step that holds its trigger at any frame rate.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

ELiberaRuntimeResult FLiberaSpawnableRenderState::FImpl::ReadScopeValue(FGuid container, int64 instance, FGuid node,
    int32 fixedStep, FVector4& value, int32& width) const
{
    if (fixedStep >= 0)
        return Owner.ReadFixedStepValue(container, container.IsValid() ? instance : 0, node, fixedStep, value, width);
    return container.IsValid() ? Owner.ReadChildValue(container, instance, node, value, width)
                               : Owner.ReadRootValue(node, value, width);
}

bool FLiberaSpawnableRenderState::FImpl::StageFixedSteps(FInstance& instance, int32 gpuIndex, int32 steps, const double fieldDraw[16],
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
    dispatch.bSteps = true;
    const uint32* stepWords = nullptr;
    auto stepFields = TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe>{};
    auto counter = instance.GpuBurstCounters.FindRef(system);
    for (auto index = 0; index < steps; ++index)
    {
        auto ran = liberafx::GpuStep{};
        if (Owner.ReadGpuStep(instance.Container, instance.Id, index, ran) != ELiberaRuntimeResult::Ok)
            return Fail(TEXT("Could not read a step of the advance."));
        if (!ran.runs || ran.time <= instance.StepsUntil || (instance.GpuRuntimeIsFluid[gpuIndex] && !ran.fluids)) continue;
        const auto open = ran.emissionOpen;
        const uint32* words = nullptr;
        auto wordCount = int32{};
        if (Owner.ReadWorldFieldGpuData(instance.Container, instance.Container.IsValid() ? instance.Id : 0, index, words, wordCount) !=
            ELiberaRuntimeResult::Ok)
            return Fail(TEXT("Cannot read the World Fields of GPU particles."));
        if (wordCount == 0) stepFields.Reset();
        else if (!stepFields || words != stepWords) // steps with the same Fields share them
        {
            auto consumer = MakeShared<TArray<uint32>, ESPMode::ThreadSafe>(words, wordCount);
            if (!liberafx::world_field_pack::setConsumerMatrix(consumer->GetData(), consumer->Num(), fieldDraw))
                return Fail(TEXT("GPU Draw Matrix cannot map World Fields (singular or not finite)."));
            stepFields = consumer;
        }
        stepWords = words;
        auto next = FLiberaScopedGpuDispatch::FStep{};
        next.WorldFields = stepFields;
        next.Delta = static_cast<float>(ran.delta);
        next.EmissionDelta = static_cast<float>(ran.emissionSeconds);
        auto connected = false;
        if (!ReadGpuDrawTransform(*instance.Definition, system, instance.Container, instance.Id, next.Emitter, connected, true,
                false, index) ||
            !ReadGpuEffectValues(*instance.Definition, system, instance.Container, instance.Id, next.Effect, index))
            return false;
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
