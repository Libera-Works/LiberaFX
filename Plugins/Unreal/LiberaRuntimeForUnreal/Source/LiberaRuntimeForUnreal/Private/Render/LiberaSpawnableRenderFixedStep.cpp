// #147 (docs/design/time-determinism.md, "Fixed step"): a fixed-step effect's GPU programs are dispatched once per step
// of the host advance. Each step reads the inputs Core recorded after that step (SpawnableHost::fixedStepValue): the
// burst counter (every GPU spawn, rate and bursts, goes through it) and the dynamic spawn rate, with the emission
// window of that step, so a burst is born in the step that holds its trigger at any frame rate.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

bool FLiberaSpawnableRenderState::FImpl::StageFixedSteps(FInstance& instance, int32 gpuIndex, int32 steps, const double fieldDraw[16],
    FLiberaScopedGpuDispatch& dispatch)
{
    const auto& system = instance.GpuRuntimeNodeIds[gpuIndex];
    const auto* burstPair = instance.Definition->GpuBurstTriggers.Find(system);
    const auto* rate = instance.Definition->GpuSpawnRates.Find(system);
    const auto host = Host(instance);
    if (!host) return Fail(TEXT("Could not read the steps of the advance."), host.Result);
    dispatch.Burst = 0;
    dispatch.Steps.Reset();
    dispatch.bSteps = true;
    const uint32* stepWords = nullptr;
    auto stepFields = TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe>{};
    auto counter = instance.GpuBurstCounters.FindRef(system);
    for (auto index = 0; index < steps; ++index)
    {
        auto ran = liberafx::GpuStep{};
        if (host->gpuStep(host.Scope, static_cast<uint32>(index), ran) != liberafx::Result::Ok)
            return Fail(TEXT("Could not read a step of the advance."));
        if (!ran.runs || ran.time <= instance.StepsUntil || (instance.GpuRuntimeIsFluid[gpuIndex] && !ran.fluids)) continue;
        const auto open = ran.emissionOpen;
        auto words = TConstArrayView<uint32>{};
        if (!ReadWorldFields(instance, index, words)) return Fail(TEXT("Cannot read the World Fields of GPU particles."));
        if (words.IsEmpty()) stepFields.Reset();
        else if (!stepFields || words.GetData() != stepWords) // steps with the same Fields share them
        {
            auto consumer = MakeShared<TArray<uint32>, ESPMode::ThreadSafe>(words);
            if (!liberafx::world_field_pack::setConsumerMatrix(consumer->GetData(), consumer->Num(), fieldDraw))
                return Fail(TEXT("GPU Draw Matrix cannot map World Fields (singular or not finite)."));
            stepFields = consumer;
        }
        stepWords = words.GetData();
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
            if (host.ReadValue(burstPair->Key, count, countWidth, index) != ELiberaRuntimeResult::Ok ||
                host.ReadValue(burstPair->Value, value, valueWidth, index) != ELiberaRuntimeResult::Ok ||
                countWidth < 1 || valueWidth < 1 || !FMath::IsFinite(count.X) || !FMath::IsFinite(value.X))
                return Fail(TEXT("GPU burst source is unreadable or non-finite in its own system scope."));
            auto plan = LiberaGpuFrameBoundary::FBurstPlan{};
            if (!LiberaGpuFrameBoundary::BuildBurst(count.X, TakenGpuBirths(true, instance, burstPair->Value, value.X), counter, plan))
                return Fail(TEXT("GPU burst source exceeds finite scheduling range."));
            counter = plan.Counter;
            next.Burst = plan.Burst;
        }
        if (open && rate)
        {
            auto value = FVector4{};
            auto width = int32{};
            if (host.ReadValue(rate->Key, value, width, index) != ELiberaRuntimeResult::Ok || rate->Value >= width)
                return Fail(TEXT("GPU spawn rate source is invalid or could not be read."));
            next.SpawnRate = TakenGpuBirths(false, instance, rate->Key, value[rate->Value]);
        }
        dispatch.Steps.Add(next);
    }
    if (burstPair) instance.GpuBurstCounters.Add(system, counter);
    return true;
}
