#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Transport/LiberaSharedEffectWorld.h"

// #394: the effects of a game world are calculated on other threads while the actors' tick still goes on: the advance has
// started when the last tick group runs. An effect that ticks later than that start is not left out: then the advance starts
// after the actors' tick, once a frame.
// Fixture: finish-cpu-rockets.lfxp (`LiberaFx.Tests --finish-fixtures <dir>`), an effect with CPU particles.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEarlyAdvanceTest, "Libera.Runtime.EarlyAdvance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaEarlyAdvance
{
struct FLastTick : FTickFunction
{
    uint64 Started = 0; // advances that had started when the last group of this frame ran
    virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override
    {
        Started = LiberaSharedEffects::AdvanceCounts().Started;
    }
    virtual FString DiagnosticMessage() override { return TEXT("LiberaEarlyAdvance::FLastTick"); }
};
}

bool FLiberaEarlyAdvanceTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFinishFixtures="), directory)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFinishFixtures"));
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read finish-cpu-rockets.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("finish-cpu-rockets.lfxp"))))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    for (const auto late : {false, true})
    {
        const auto name = [&](const TCHAR* what) { return FString::Printf(TEXT("%s: %s"), late ? TEXT("An effect that ticks last") : TEXT("An effect"), what); };
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        world->InitializeActorsForPlay(FURL());
        world->GetWorldSettings()->NotifyBeginPlay();
        LiberaEarlyAdvance::FLastTick last;
        last.TickGroup = last.EndTickGroup = TG_LastDemotable;
        last.bCanEverTick = last.bStartWithTickEnabled = true;
        last.RegisterTickFunction(world->PersistentLevel);

        auto* actor = world->SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->SetAutoActivate(false);
        effect->Package = package;
        if (late) effect->PrimaryComponentTick.TickGroup = effect->PrimaryComponentTick.EndTickGroup = TG_LastDemotable;
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
        if (TestEqual(name(TEXT("play")), effect->Restart(), ELiberaRuntimeResult::Ok))
        {
            constexpr auto kLbFrames = 20;
            auto early = 0, once = 0, moved = 0;
            for (auto frame = 0; frame < 10 + kLbFrames; ++frame)
            {
                const auto before = LiberaSharedEffects::AdvanceCounts().Started;
                const auto time = effect->GetEffectTime();
                ++GFrameCounter;
                world->Tick(LEVELTICK_All, 1.0f / 60);
                world->SendAllEndOfFrameUpdates();
                if (frame < 10) continue; // the early start waits until every effect has queued in time for a few frames
                early += last.Started > before;
                once += LiberaSharedEffects::AdvanceCounts().Started - before == 1;
                moved += effect->GetEffectTime() > time;
            }
            AddInfo(name(*FString::Printf(TEXT("%d of %d advances had started when the last tick group ran"), early, kLbFrames)));
            TestEqual(name(TEXT("the advances that start before the last tick group")), early, late ? 0 : kLbFrames);
            TestEqual(name(TEXT("the frames with one advance")), once, kLbFrames);
            TestEqual(name(TEXT("the frames that arrive in the same frame")), moved, kLbFrames);
        }
        last.UnRegisterTickFunction();
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
        FlushRenderingCommands();
    }
    return !HasAnyErrors();
}
#endif
