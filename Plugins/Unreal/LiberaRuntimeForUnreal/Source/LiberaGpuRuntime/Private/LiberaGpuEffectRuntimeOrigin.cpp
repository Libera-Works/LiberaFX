// #144 stage 5 (docs/design/vm-typed-values.md, "The float/double boundary"): the instance origin O. GPU particles
// simulate and draw relative to O; the passes that reach the world add it in double (LiberaGpuState::HostOrigin).
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"
#include "RenderingThread.h"

bool ULiberaGpuEffectRuntime::SetEffectOrigin(const FVector& hostOrigin, const FVector& effectOrigin)
{
    check(IsInGameThread());
    if (hostOrigin.ContainsNaN() || effectOrigin.ContainsNaN())
    {
        LastError = TEXT("The effect origin is not finite.");
        return false;
    }
    if (hostOrigin == HostOrigin && effectOrigin == EffectOrigin) return true;
    HostOrigin = hostOrigin;
    EffectOrigin = effectOrigin;
    if (State)
    {
        auto state = State;
        ENQUEUE_RENDER_COMMAND(LiberaGpuSetEffectOrigin)([state, hostOrigin, effectOrigin](FRHICommandListImmediate&)
        {
            state->HostOrigin = hostOrigin;
            state->EffectOrigin = effectOrigin;
        });
    }
    return true;
}
