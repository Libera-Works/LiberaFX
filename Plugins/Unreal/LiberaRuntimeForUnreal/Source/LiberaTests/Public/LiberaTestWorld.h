#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

namespace LiberaTestWorld
{
    // Ends a test's world in the order of a game (#619): the actors that play hear EndPlay, then the world goes. DestroyWorld
    // alone tells them nothing. An actor of an engine plugin may then outlive what it uses: Unreal 5.8 crashed in the
    // destructor of Water's buoyancy manager, in a garbage collection several tests later. UWorld::EndPlay does not do it, as
    // it ignores a world without a game mode. The world's context, if it has one, stays with the caller.
    inline void Destroy(UWorld* world)
    {
        if (!world) return;
        auto playing = TArray<AActor*>{};
        for (auto actor = TActorIterator<AActor>(world); actor; ++actor)
            if (actor->HasActorBegunPlay()) playing.Add(*actor);
        for (auto* actor : playing)
            if (IsValid(actor)) actor->RouteEndPlay(EEndPlayReason::Quit);
        world->DestroyWorld(false);
    }
}
#endif
