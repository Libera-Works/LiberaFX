#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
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
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "RenderingThread.h"

// Scene Depth (docs/design/world-layers.md W7c) on a real RHI: sixteen GPU particles fall from
// z = 2 under gravity and Collide with the scene depth. The test injects the depth of a plane at
// z = 0 seen by a camera 5 units above it looking down; without the collision they would fall
// to z = -2.9 in a second. Fixture: `CommentImageSmokeTests --scene-depth-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSceneDepthTest, "Libera.Runtime.SceneDepth",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #496: gpu-scene-depth-long.lfxp in steps of 150 ms, below.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSceneDepthLongStepsTest, "Libera.Runtime.SceneDepthLongSteps",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaSceneDepthTests
{
// Plays a fixture of 16 GPU particles over the injected plane and reads its particles. False: skipped or failed, as the test says.
bool Play(FAutomationTestBase &test, const TCHAR *file, float stepTime, int32 steps, TArray<uint8> &particles)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSceneDepthFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(test, TEXT("LiberaSceneDepthFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(test, TEXT("rhi:real"), TEXT("Scene Depth needs a real RHI."));
    }
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
    {
        return false;
    }
    // Root GPU particles need a manually ended root, as in the GPU fixture test.
    bytes[28] = 0;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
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
    if (!test.TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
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
    // Effect axes = host axes, 1 host unit per metre: effect space is world space.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = effect->Play();
    if (!test.TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !test.TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
    {
        test.AddInfo(effect->LastError);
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
    for (auto step = 0; step < steps; ++step)
    {
        effect->TickComponent(stepTime, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, stepTime);
        if (step == 0)
        {
            auto *gpu = findGpu();
            if (!test.TestNotNull(TEXT("The effect runs its GPU particles"), gpu) ||
                !test.TestTrue(TEXT("Inject the scene depth"), gpu->SetSceneDepthForTest(depth, size, size, worldToView, 1, 1)))
            {
                return false;
            }
        }
    }
    FlushRenderingCommands();
    test.TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    auto *gpu = findGpu();
    FString report;
    if (!test.TestNotNull(TEXT("GPU runtime"), gpu) || !test.TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(16, particles, report)))
    {
        test.AddInfo(report);
        return false;
    }
    effect->Stop();
    return !test.HasAnyErrors();
}
} // namespace LiberaSceneDepthTests

bool FLiberaSceneDepthTest::RunTest(const FString &)
{
    TArray<uint8> particles;
    if (!LiberaSceneDepthTests::Play(*this, TEXT("gpu-scene-depth.lfxp"), 1.0f / 60, 60, particles))
    {
        return !HasAnyErrors();
    }
    auto alive = 0;
    auto lowest = 1e9f, highest = -1e9f;
    auto distances = true;
    for (auto index = 0; index < 16; ++index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
        if (!particle.alive)
        {
            continue;
        }
        ++alive;
        lowest = FMath::Min(lowest, particle.position[2]);
        highest = FMath::Max(highest, particle.position[2]);
        // Color.x = the Distance output at the written position: its height above the plane.
        distances &= FMath::Abs(particle.color[0] - particle.position[2]) < 1e-3f;
        if (index < 2)
        {
            AddInfo(FString::Printf(TEXT("particle %d: z %f, vz %f, distance %f, inside %f, hit %f"), index, particle.position[2], particle.velocity[2],
                                    particle.color[0], particle.color[1], particle.color[2]));
        }
    }
    AddInfo(FString::Printf(TEXT("alive %d, z %f .. %f"), alive, lowest, highest));
    TestEqual(TEXT("Every particle is alive"), alive, 16);
    TestTrue(TEXT("No particle fell through the plane"), lowest > 0.0f);
    TestTrue(TEXT("The particles fell onto the plane"), highest < 1.0f);
    TestTrue(TEXT("Distance is the height above the plane"), distances);
    return !HasAnyErrors();
}

// Kind (x) 0 falls onto the plane z = 0 and moves about 1 m in the step that meets it, 1 comes from behind the plane towards the
// camera, 2 flies away behind it (LongSpawn in Tests/SceneDepthTests.cs). Color.y = the hits so far.
bool FLiberaSceneDepthLongStepsTest::RunTest(const FString &)
{
    TArray<uint8> particles;
    if (!LiberaSceneDepthTests::Play(*this, TEXT("gpu-scene-depth-long.lfxp"), 0.15f, 10, particles))
    {
        return !HasAnyErrors();
    }
    int32 counts[3] = {};
    float heights[3] = {};
    for (auto index = 0; index < 16; ++index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
        const auto kind = FMath::RoundToInt(particle.position[0]);
        if (!particle.alive || kind < 0 || kind > 2)
        {
            continue;
        }
        ++counts[kind];
        const auto z = heights[kind] = particle.position[2];
        const auto hits = particle.color[1];
        const auto text = FString::Printf(TEXT("kind %d: z %f, hits %f"), kind, z, hits);
        if (kind == 0)
        {
            TestTrue(TEXT("No particle fell through the plane, ") + text, z > 0 && z < 2.4f && hits > 0);
        }
        else
        {
            TestTrue(TEXT("A particle behind the plane is not caught, ") + text, hits == 0);
        }
    }
    AddInfo(FString::Printf(TEXT("particles of each kind %d %d %d, z %f %f %f"), counts[0], counts[1], counts[2], heights[0], heights[1], heights[2]));
    TestEqual(TEXT("Every particle is alive"), counts[0] + counts[1] + counts[2], 16);
    TestTrue(TEXT("There are three kinds"), counts[0] > 0 && counts[1] > 0 && counts[2] > 0);
    TestTrue(TEXT("The particles behind the plane fly on"), heights[1] > 0 && FMath::Abs(heights[1] + 2 * heights[2] + 2.7f) < 1e-3f);
    return !HasAnyErrors();
}

// #175 CPU scene-depth collision: the sparks of CollideFixtures.SceneDepth burst from 1.2 m in a shared game world whose scene
// depth the test sets (the floor y = 0 seen from 10 m above, as the .NET test). They stay on the floor; the shared
// world asks for the depth while they play. Fixture: `--scene-depth-fixtures` (cpu-scene-depth.lfxp).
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
