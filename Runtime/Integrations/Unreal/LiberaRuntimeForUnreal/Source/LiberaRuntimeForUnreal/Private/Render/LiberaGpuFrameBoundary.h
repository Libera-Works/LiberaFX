#pragma once

#include "LiberaScopedGpuKey.h"

namespace LiberaGpuFrameBoundary
{
inline bool CanStage(double time, double previous, bool boundaryOnly)
{
    return FMath::IsFinite(time) && FMath::IsFinite(previous) &&
        time >= previous && time - previous <= MAX_flt &&
        (!boundaryOnly || time == previous);
}

inline bool CanIssue(const FLiberaScopedGpuDispatch& dispatch, bool boundaryOnly)
{
    return !boundaryOnly || (dispatch.Delta == 0 && dispatch.EmissionDelta == 0 &&
        dispatch.Burst == 0 && !dispatch.bClearBursts);
}

inline bool NeedsSimulation(const FLiberaScopedGpuDispatch& dispatch)
{
    return dispatch.Delta > 0 || dispatch.Burst > 0;
}

struct FBurstPlan
{
    double Counter = 0;
    uint32 Burst = 0;
    bool bConsumeCounter = false;
};

inline bool BuildBurst(double count, double perTriggerValue, double previous,
    bool boundaryOnly, FBurstPlan& output)
{
    if (!FMath::IsFinite(count) || !FMath::IsFinite(perTriggerValue) || !FMath::IsFinite(previous))
    {
        return false;
    }
    auto plan = FBurstPlan{previous, 0, false};
    if (!boundaryOnly)
    {
        const auto total = FMath::FloorToDouble(count);
        const auto triggers = FMath::Max(0.0, total - previous);
        const auto perTrigger = perTriggerValue > 0 ? FMath::FloorToDouble(perTriggerValue) : 0.0;
        const auto amount = triggers * perTrigger;
        if (!FMath::IsFinite(amount))
        {
            return false;
        }
        plan = FBurstPlan{total, static_cast<uint32>(FMath::Min(double(MAX_uint32), amount)), true};
    }
    output = plan;
    return true;
}
}
