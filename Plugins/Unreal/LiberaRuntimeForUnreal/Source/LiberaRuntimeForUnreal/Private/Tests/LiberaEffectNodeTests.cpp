#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

// #180 Effect node (docs/design/effect-node.md) in Unreal. effect-node.lfxp (-LiberaEffectNodeFixtures=<dir>, written
// by --effect-node-fixtures) spawns two Effect nodes of one sample effect at x = -1.5 m and x = +1.5 m from On Start;
// the package stores their template body once (header flag 8). Both must spawn as their own instances and draw (native
// draws for two template instances), then end by themselves: the root finishes and every render object is released.
// Then warmup.lfxp and warmup-none.lfxp (#419): an effect with an Effect Warmup of 210 steps has as many particles as the
// same one without it has 210 steps later.
// Then host-point-sets.lfxp (#534): the births follow places that the Effect Graph reads from Point Sets, step by step as
// host-point-sets.txt says.
// Where each instance draws is checked by the .NET --effect-node test and the Godot and Unity pixel checks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEffectNodeTest, "Libera.Runtime.EffectNode",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEffectNodeTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEffectNodeFixtures"));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read effect-node.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("effect-node.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept effect-node.lfxp (shared template body)"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };

    const auto origin = FVector(200, 100, 50);
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(origin);
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->bSkipUnseenDraws = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT { effect->Stop(); };

    const auto step = [&]
    {
        world->TimeSeconds += 1.0 / 60;
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        FlushRenderingCommands();
    };
    for (auto frame = 0; frame < 6; ++frame) step();

    auto statistics = FLiberaEffectStatistics{};
    TestTrue(TEXT("Effect statistics"), effect->GetStatistics(statistics));
    TestTrue(TEXT("The instances run their particles"), statistics.CpuParticles > 0);
    TArray<FLiberaNativeDrawInfo> draws;
    effect->GetNativeDraws(draws);
    auto instances = TSet<TPair<FGuid, int64>>{};
    for (const auto& draw : draws)
    {
        if (draw.InstanceId == 0) continue;
        instances.Add({draw.ContainerId, draw.InstanceId});
    }
    AddInfo(FString::Printf(TEXT("Playing: %d draws, %d instances drawing, %d render objects, %lld CPU particles"),
        draws.Num(), instances.Num(), effect->GetRenderObjectCount(), statistics.CpuParticles));
    TestEqual(TEXT("Both Effect nodes spawn and draw their own instance"), instances.Num(), 2);
    TestTrue(TEXT("Root and both instances own render objects"), effect->GetRenderObjectCount() >= 3);

    auto frames = 6;
    for (; frames < 600 && !effect->bRootFinished; ++frames) step();
    AddInfo(FString::Printf(TEXT("Ended after %d frames: root finished %d, render objects %d"), frames,
        effect->bRootFinished ? 1 : 0, effect->GetRenderObjectCount()));
    TestTrue(TEXT("Both instances end by themselves and then the effect ends"), effect->bRootFinished);
    TestEqual(TEXT("The ended effect releases every render object"), effect->GetRenderObjectCount(), 0);

    const auto particleCounts = [&](const TCHAR* name, int32 steps)
    {
        auto counts = TArray<int64>{};
        effect->Stop();
        auto* played = NewObject<ULiberaSpawnableAsset>();
        TArray<uint8> file;
        if (!TestTrue(name, FFileHelper::LoadFileToArray(file, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))) &&
                played->SetPackageBytes(file) == ELiberaRuntimeResult::Ok)) return counts;
        effect->Package = played;
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), name, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return counts;
        for (auto frame = 0; frame < steps; ++frame)
        {
            if (frame != 0) step();
            auto now = FLiberaEffectStatistics{};
            effect->GetStatistics(now);
            counts.Add(now.CpuParticles);
        }
        return counts;
    };
    const auto without = particleCounts(TEXT("warmup-none"), 286);
    const auto warmed = particleCounts(TEXT("warmup"), 76);
    auto same = without.Num() == 286 && warmed.Num() == 76 && FMath::Max(without) > 0;
    for (auto frame = 0; same && frame < warmed.Num(); ++frame)
    {
        same = warmed[frame] == without[frame + 210];
        if (!same) AddError(FString::Printf(TEXT("Step %d: %lld particles with a Warmup, %lld without it 210 steps later"), frame, warmed[frame], without[frame + 210]));
    }
    TestTrue(TEXT("A Warmup shows the particles of 210 steps later"), same);

    FString text;
    TArray<FString> expected;
    TestTrue(TEXT("Read host-point-sets.txt"), FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, TEXT("host-point-sets.txt"))));
    text.ParseIntoArray(expected, TEXT(" "));
    const auto born = particleCounts(TEXT("host-point-sets"), 40);
    if (TestEqual(TEXT("Steps with births by the Point Sets of the Effect Graph"), born.Num(), 40) && TestEqual(TEXT("Expected steps"), expected.Num(), 40))
    {
        for (auto frame = 0; frame < born.Num(); ++frame)
        {
            TestEqual(*FString::Printf(TEXT("Births of step %d"), frame), born[frame], FCString::Atoi64(*expected[frame]));
        }
    }
    return true;
}
#endif
