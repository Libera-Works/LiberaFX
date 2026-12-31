#pragma once

#include "LiberaScopedGpuKey.h"

namespace LiberaGpuFrameBoundary
{
inline bool CanStage(double time, double previous)
{
    return FMath::IsFinite(time) && FMath::IsFinite(previous) && time >= previous && time - previous <= MAX_flt;
}

struct FBurstPlan
{
    double Counter = 0;
    uint32 Burst = 0;
};

// The births since the counter stood at `previous`. False leaves output as it was.
inline bool BuildBurst(double count, double perTriggerValue, double previous, FBurstPlan& output)
{
    if (!FMath::IsFinite(count) || !FMath::IsFinite(perTriggerValue) || !FMath::IsFinite(previous)) return false;
    const auto total = FMath::FloorToDouble(count);
    const auto triggers = FMath::Max(0.0, total - previous);
    const auto perTrigger = perTriggerValue > 0 ? FMath::FloorToDouble(perTriggerValue) : 0.0;
    const auto amount = triggers * perTrigger;
    if (!FMath::IsFinite(amount)) return false;
    output = FBurstPlan{total, static_cast<uint32>(FMath::Min(double(MAX_uint32), amount))};
    return true;
}
}
