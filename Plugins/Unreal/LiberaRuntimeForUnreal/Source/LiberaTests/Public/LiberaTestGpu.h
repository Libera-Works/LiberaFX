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
    inline TArray<ULiberaGpuEffectRuntime*> Runtimes(const AActor* actor)
    {
        auto runtimes = TArray<ULiberaGpuEffectRuntime*>{};
        auto effects = TInlineComponentArray<ULiberaEffectComponent*>(actor);
        for (const auto* effect : effects)
            if (const auto* play = effect->FindPlay()) play->GetGpuRuntimes(runtimes);
        runtimes.RemoveAll([](const auto* runtime) { return !runtime->HasRuntimeState(); });
        // Until the runtimes are no objects any more: the same as the search among the objects of the actor.
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        auto searched = 0;
        for (auto* object : objects)
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
            {
                ++searched;
                ensureAlwaysMsgf(runtimes.Contains(runtime), TEXT("%s is not among the runtimes of its effect"), *runtime->GetName());
            }
        ensureAlwaysMsgf(searched == runtimes.Num(), TEXT("%d runtimes of effects, %d objects"), runtimes.Num(), searched);
        return runtimes;
    }
}
#endif
