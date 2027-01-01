#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LiberaEffectPlay.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "Render/LiberaSpawnableRenderState.h"

namespace LiberaTestGpu
{
    // The GPU systems and fluids that the effects of an actor play now, each effect's as they began.
    inline TArray<FLiberaGpuEffectRuntime*> Runtimes(const AActor* actor)
    {
        auto runtimes = TArray<FLiberaGpuEffectRuntime*>{};
        auto effects = TInlineComponentArray<ULiberaEffectComponent*>(actor);
        for (const auto* effect : effects)
            if (const auto* play = effect->FindPlay()) play->GetGpuRuntimes(runtimes);
        runtimes.RemoveAll([](const auto* runtime) { return !runtime->HasRuntimeState(); });
        return runtimes;
    }
}
#endif
