#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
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
#include "liberafx/LbCpuParticles.h"

// Engine Mesh Point Sets (#103) in Unreal: the CpuMeshSurface sample and the GPU Point Set fixture with
// their sphere replaced by the Engine Mesh /Engine/BasicShapes/Cube.Cube (100 cm). The component reads
// the Static Mesh (MeshDescription in the editor), bakes it, and Core converts it with the Unreal basis
// (cm, Z up) to a 1 m cube in effect space, so every particle starts on a face (|coordinate| max 0.5).
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetEngineMeshTest, "Libera.Runtime.PointSetEngineMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
ULiberaSpawnableComponent *SpawnEngineMeshEffect(FAutomationTestBase &test, UWorld &world, const FString &path, bool gpu)
{
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *path))) return nullptr;
    if (gpu) bytes[28] = 0; // root GPU particles need a manually ended root
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return nullptr;
    auto *actor = world.SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectAxes = FIntVector(2, 3, 1);
    effect->HostUnitsPerMetre = 100;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(-1000, 0, 100));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->PrewarmEffect();
    const auto played = effect->Play();
    test.AddInfo(FString::Printf(TEXT("%s: prepare=%d play=%d %s"), *FPaths::GetCleanFilename(path), static_cast<int32>(prepared),
                                 static_cast<int32>(played), *effect->LastError));
    if (!test.TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !test.TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        return nullptr;
    return effect;
}

void Step(UWorld &world, ULiberaSpawnableComponent &effect, int32 steps)
{
    for (auto step = 0; step < steps; ++step)
    {
        effect.TickComponent(1.0f / 60, LEVELTICK_All, &effect.PrimaryComponentTick);
        effect.UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(&world, LEVELTICK_All, 1.0f / 60);
    }
    FlushRenderingCommands();
}
}

bool FLiberaPointSetEngineMeshTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        AddWarning(TEXT("Point Set fixtures not supplied; pass -LiberaPointSetFixtures=<dir> to execute this test."));
        return true;
    }
    FString systemText;
    if (!TestTrue(TEXT("Read system id"), FFileHelper::LoadFileToString(systemText, *FPaths::Combine(directory, TEXT("engine-mesh.system.txt")))))
        return false;
    FGuid system;
    if (!TestTrue(TEXT("Parse system id"), FGuid::Parse(systemText.TrimStartAndEnd(), system))) return false;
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

    // CPU: the 256-particle burst starts on the cube's faces and moves outward at 3 m/s.
    auto *cpu = SpawnEngineMeshEffect(*this, *world, FPaths::Combine(directory, TEXT("engine-mesh.lfxp")), false);
    if (!cpu) return false;
    TestEqual(TEXT("The component baked the cube"), cpu->PointSetMeshBakes.Num(), 1);
    Step(*world, *cpu, 1);
    TestTrue(FString::Printf(TEXT("CPU no error (%s)"), *cpu->LastError), cpu->LastError.IsEmpty());
    liberafx::CpuParticleSnapshot snapshots[512];
    SIZE_T count = 0;
    TestEqual(TEXT("Read CPU particles"), cpu->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
              ELiberaRuntimeResult::Ok);
    auto onFace = 0, positive = 0, negative = 0;
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto *p = snapshots[i].position;
        const auto extent = FMath::Max3(FMath::Abs(p[0]), FMath::Abs(p[1]), FMath::Abs(p[2]));
        onFace += extent > 0.49 && extent < 0.6 ? 1 : 0;
        positive += p[1] > 0.4 ? 1 : 0;
        negative += p[1] < -0.4 ? 1 : 0;
        if (i < 2) AddInfo(FString::Printf(TEXT("CPU particle %d: %f %f %f"), static_cast<int32>(i), p[0], p[1], p[2]));
    }
    AddInfo(FString::Printf(TEXT("CPU: %d particles, %d on a face, %d top, %d bottom"), static_cast<int32>(count), onFace, positive, negative));
    TestEqual(TEXT("The burst is alive"), static_cast<int32>(count), 256);
    TestEqual(TEXT("Every CPU particle starts on a face of the 1 m cube"), onFace, static_cast<int32>(count));
    TestTrue(TEXT("CPU particles cover the top and the bottom"), positive > 0 && negative > 0);
    cpu->Stop();

    if (GUsingNullRHI)
    {
        AddWarning(TEXT("GPU particles need a real RHI."));
        return !HasAnyErrors();
    }
    // GPU: 64 particles, Position on the cube, Color = (Normal, triangle count).
    auto *gpu = SpawnEngineMeshEffect(*this, *world, FPaths::Combine(directory, TEXT("gpu-engine-mesh.lfxp")), true);
    if (!gpu) return false;
    Step(*world, *gpu, 10);
    TestTrue(FString::Printf(TEXT("GPU no error (%s)"), *gpu->LastError), gpu->LastError.IsEmpty());
    ULiberaGpuEffectRuntime *runtime = nullptr;
    TArray<UObject *> objects;
    GetObjectsWithOuter(gpu->GetOwner(), objects, EGetObjectsFlags::None);
    for (auto *object : objects)
        if (auto *candidate = Cast<ULiberaGpuEffectRuntime>(object); candidate && candidate->HasRuntimeState()) runtime = candidate;
    TArray<uint8> particles;
    FString report;
    if (!TestNotNull(TEXT("GPU runtime"), runtime) || !TestTrue(TEXT("GPU particle readback"), runtime->ReadParticlesForTest(64, particles, report)))
    {
        AddInfo(report);
        return false;
    }
    // Point Set Info's triangle count is the baked mesh's (index count / 3).
    const auto bakedTriangles = gpu->PointSetMeshBakes.Num() == 1 ? gpu->PointSetMeshBakes[0].Indices.Num() / 3 : -1;
    auto alive = 0, gpuOnFace = 0, axisNormal = 0, twelve = 0;
    for (auto index = 0; index < 64; ++index)
    {
        const auto *particle = reinterpret_cast<const float *>(particles.GetData() + index * 80);
        uint32 flag = 0;
        FMemory::Memcpy(&flag, particles.GetData() + index * 80 + 68, sizeof(flag));
        if (flag == 0) continue;
        ++alive;
        const auto extent = FMath::Max3(FMath::Abs(particle[0]), FMath::Abs(particle[1]), FMath::Abs(particle[2]));
        gpuOnFace += extent > 0.499f && extent < 0.501f ? 1 : 0;
        const auto normal = FVector3f(particle[8], particle[9], particle[10]);
        axisNormal += FMath::Abs(normal.GetAbsMax() - 1) < 1e-3f && FMath::Abs(normal.Size() - 1) < 1e-3f ? 1 : 0;
        twelve += particle[11] == bakedTriangles ? 1 : 0;
        if (index == 0) AddInfo(FString::Printf(TEXT("GPU triangles %f, baked %d"), particle[11], bakedTriangles));
    }
    AddInfo(FString::Printf(TEXT("GPU: alive %d, on a face %d, axis normals %d, baked triangle count %d"), alive, gpuOnFace, axisNormal, twelve));
    TestEqual(TEXT("Every GPU particle is alive"), alive, 64);
    TestEqual(TEXT("Every GPU particle lies on a face of the 1 m cube"), gpuOnFace, 64);
    TestEqual(TEXT("GPU normals are the cube's face normals"), axisNormal, 64);
    TestEqual(TEXT("Point Set Info counts the baked cube's triangles"), twelve, 64);
    gpu->Stop();
    return !HasAnyErrors();
}
#endif
