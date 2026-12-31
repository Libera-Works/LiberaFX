#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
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
#include "Transport/LiberaSceneDepthForCpu.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

// #175 CPU scene-depth collision: the sparks of CollideFixtures.SceneDepth burst from 1.2 m in a shared game world whose scene
// depth the test sets (the floor y = 0 seen from 10 m above, as the .NET test). They stay on the floor; the shared
// world asks for the depth while they play. GPU particles: Tests/Engines/scene_depth.py. Fixture: `--scene-depth-fixtures` (cpu-scene-depth.lfxp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuSceneDepthTest, "Libera.Runtime.CpuSceneDepth",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuSceneDepthTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSceneDepthFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSceneDepthFixtures"));
    }
    TArray<uint8> bytes;
    FString nodeText;
    FGuid system;
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("cpu-scene-depth.lfxp")))) ||
        !TestTrue(TEXT("Read node id"), FFileHelper::LoadFileToString(nodeText, *FPaths::Combine(directory, TEXT("cpu-scene-depth.node.txt"))) &&
                                            FGuid::Parse(nodeText.TrimStartAndEnd(), system)))
        return false;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre: effect space is world space (the floor is the plane Y = 0).
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    // Camera at (0, 10, 0) looking down -Y (Right +X, Up +Z), 90 degrees; every texel is the floor 10 units away.
    FLiberaSceneDepthImage image;
    image.Width = image.Height = 64;
    image.Depth.Init(10.0f, 64 * 64);
    image.CameraToWorld = FMatrix(FPlane(1, 0, 0, 0), FPlane(0, 0, -1, 10), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
    image.P00 = image.P11 = 1;
    LiberaSceneDepthForCpu::SetImageForTest(world, image);
    ON_SCOPE_EXIT
    {
        LiberaSceneDepthForCpu::SetImageForTest(world, FLiberaSceneDepthImage{});
    };
    if (!TestEqual(TEXT("Play"), effect->Play(), ELiberaRuntimeResult::Ok))
    {
        AddInfo(effect->LastError);
        return false;
    }
    auto lowest = 1e9f;
    auto seen = 0;
    liberafx::CpuParticleSnapshot snapshots[256];
    for (auto step = 0; step < 150; ++step)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        SIZE_T count = 0;
        if (effect->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count) != ELiberaRuntimeResult::Ok)
            continue;
        for (SIZE_T i = 0; i < count; ++i) lowest = FMath::Min(lowest, float(snapshots[i].position[1]));
        seen = FMath::Max(seen, static_cast<int32>(count));
    }
    TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    AddInfo(FString::Printf(TEXT("%d sparks, lowest y %f"), seen, lowest));
    TestEqual(TEXT("The burst played"), seen, 160);
    TestTrue(TEXT("No spark fell through the floor the scene depth shows"), lowest > 0.018f);
    effect->Stop();
    return !HasAnyErrors();
}
#endif
