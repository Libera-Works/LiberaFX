#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

// #257 (docs/site/emit-without-new-effects.md): launchers that wait for signals cost close to nothing. 100 and 1000
// components of ElementHits.lfxp (batch fixtures, -LiberaThreadFixture=<dir>; End automatically when idle off) wait with
// nothing alive; the tick time of all of them (component ticks + the shared world's post-actor-tick advance) is logged in
// ms per frame, steady state. Checks: every launcher still plays after the measured frames and one takes a hit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEmitIdleTest, "Libera.Runtime.EmitIdle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEmitIdleTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read ElementHits.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("ElementHits.lfxp")))))
        return false;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).RequiresHitProxies(false)
                    .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };

    TArray<ULiberaSpawnableComponent *> effects;
    const auto launch = [&](int32 index) {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(FVector(index % 40 * 100, index / 40 * 100, 0));
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
        if (played != ELiberaRuntimeResult::Ok)
        {
            AddError(FString::Printf(TEXT("Launcher %d: %s"), index, *effect->LastError));
            return false;
        }
        effects.Add(effect);
        return true;
    };
    const auto tick = [&](int32 frames) {
        auto seconds = 0.0;
        for (auto frame = 0; frame < frames; ++frame)
        {
            world->TimeSeconds += 1.0 / 60;
            const auto start = FPlatformTime::Seconds();
            for (auto *effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            for (auto *effect : effects) effect->UpdateOwnerPresentation();
            seconds += FPlatformTime::Seconds() - start;
        }
        return seconds * 1000.0 / frames;
    };

    for (const auto count : {100, 1000})
    {
        while (effects.Num() < count)
            if (!launch(effects.Num())) return false;
        tick(30);
        const auto ms = tick(120);
        AddInfo(FString::Printf(TEXT("%d waiting launchers, nothing alive: %.3f ms per frame (%.2f us per launcher)"), count, ms,
            ms * 1000.0 / count));
    }
    auto playing = 0;
    for (const auto *effect : effects)
    {
        const auto *host = effect->GetNativeHostForFields();
        if (host && !host->rootFinished()) ++playing;
    }
    TestEqual(TEXT("Every launcher still waits"), playing, effects.Num());
    TestEqual(TEXT("A waiting launcher takes a hit"), effects[0]->SendSignalLocation(TEXT("HitFire"), FVector(100, 0, 0)),
        ELiberaRuntimeResult::Ok);
    tick(3);
    return true;
}
#endif
