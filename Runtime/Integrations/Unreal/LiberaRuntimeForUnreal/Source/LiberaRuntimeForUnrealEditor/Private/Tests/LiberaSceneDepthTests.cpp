#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"
#include "Transport/LiberaSceneDepthForCpu.h"
#include "liberafx/LbCpuParticles.h"

// Scene Depth (docs/design/world-layers.md W7c) on a real RHI: sixteen GPU particles fall from
// z = 2 under gravity and Collide with the scene depth. The test injects the depth of a plane at
// z = 0 seen by a camera 5 units above it looking down; without the collision they would fall
// to z = -2.9 in a second. Fixture: `CommentImageSmokeTests --scene-depth-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSceneDepthTest, "Libera.Runtime.SceneDepth",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSceneDepthTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSceneDepthFixtures="), directory))
    {
        AddWarning(TEXT("Scene Depth fixtures not supplied; pass -LiberaSceneDepthFixtures=<dir> to execute this test."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddWarning(TEXT("Scene Depth needs a real RHI."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-scene-depth.lfxp")))))
    {
        return false;
    }
    // Root GPU particles need a manually ended root, as in the GPU fixture test.
    bytes[28] = 0;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre: effect space is world space.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->PrewarmEffect();
    const auto played = effect->Play();
    if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
    {
        AddInfo(effect->LastError);
        return false;
    }
    auto findGpu = [&]() -> ULiberaGpuEffectRuntime *
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
        {
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
            {
                return runtime;
            }
        }
        return nullptr;
    };
    // The plane z = 0 from (0, 0, 5) looking down: view x = x, y = y, z = 5 - z; 90 degree view.
    constexpr auto size = 64;
    TArray<float> depth;
    depth.Init(5.0f, size * size);
    const FMatrix worldToView(FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, -1, 5), FPlane(0, 0, 0, 1));
    for (auto step = 0; step < 60; ++step)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        if (step == 0)
        {
            auto *gpu = findGpu();
            if (!TestNotNull(TEXT("The effect runs its GPU particles"), gpu) ||
                !TestTrue(TEXT("Inject the scene depth"), gpu->SetSceneDepthForTest(depth, size, size, worldToView, 1, 1)))
            {
                return false;
            }
        }
    }
    FlushRenderingCommands();
    TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    auto *gpu = findGpu();
    TArray<uint8> particles;
    FString report;
    if (!TestNotNull(TEXT("GPU runtime"), gpu) || !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(16, particles, report)))
    {
        AddInfo(report);
        return false;
    }
    auto alive = 0;
    auto lowest = 1e9f, highest = -1e9f;
    auto distances = true;
    for (auto index = 0; index < 16; ++index)
    {
        const auto *particle = reinterpret_cast<const float *>(particles.GetData() + index * 80);
        uint32 flag = 0;
        FMemory::Memcpy(&flag, particles.GetData() + index * 80 + 68, sizeof(flag));
        if (flag == 0)
        {
            continue;
        }
        ++alive;
        lowest = FMath::Min(lowest, particle[2]);
        highest = FMath::Max(highest, particle[2]);
        // Color.x = the Distance output at the written position: its height above the plane.
        distances &= FMath::Abs(particle[8] - particle[2]) < 1e-3f;
        if (index < 2)
        {
            AddInfo(FString::Printf(TEXT("particle %d: z %f, vz %f, distance %f, inside %f, hit %f"), index, particle[2], particle[6],
                                    particle[8], particle[9], particle[10]));
        }
    }
    AddInfo(FString::Printf(TEXT("alive %d, z %f .. %f"), alive, lowest, highest));
    TestEqual(TEXT("Every particle is alive"), alive, 16);
    TestTrue(TEXT("No particle fell through the plane"), lowest > 0.0f);
    TestTrue(TEXT("The particles fell onto the plane"), highest < 1.0f);
    TestTrue(TEXT("Distance is the height above the plane"), distances);
    effect->Stop();
    return !HasAnyErrors();
}

// #175 CPU scene-depth collision: the CpuCollideSceneDepth sparks burst from 1.2 m in a shared game world whose scene
// depth the test sets (the floor y = 0 seen from 10 m above, as the .NET test). They stay on the floor; the shared
// world asks for the depth while they play. Fixture: `--scene-depth-fixtures` (cpu-scene-depth.lfxp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuSceneDepthTest, "Libera.Runtime.CpuSceneDepth",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuSceneDepthTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSceneDepthFixtures="), directory))
    {
        AddWarning(TEXT("Scene Depth fixtures not supplied; pass -LiberaSceneDepthFixtures=<dir> to execute this test."));
        return true;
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
        world->DestroyWorld(false);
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
