#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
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
#include "liberafx/engine/Particles/LbCpuParticles.h"

// Engine Mesh Point Sets (#103) in Unreal: the CpuMeshSurface sample and the GPU Point Set fixture with
// their sphere replaced by the Engine Mesh /Engine/BasicShapes/Cube.Cube (100 cm). The component reads
// the Static Mesh (MeshDescription in the editor), bakes it, and Core converts it with the Unreal basis
// (cm, Z up) to a 1 m cube in effect space, so every particle starts on a face (|coordinate| max 0.5).
// #161: engine-mesh-tip.lfxp emits from the tip of /Engine/BasicShapes/Cone only (Point Set Weight on effect height).
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetEngineMeshTest, "Libera.Runtime.PointSetEngineMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
ULiberaSpawnableComponent *SpawnEngineMeshEffect(FAutomationTestBase &test, UWorld &world, const FString &path, bool gpu,
                                                 ULiberaSpawnableAsset *package = nullptr)
{
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *path))) return nullptr;
    if (gpu) bytes[28] = 0; // root GPU particles need a manually ended root
    const auto loaded = package != nullptr;
    if (!loaded) package = NewObject<ULiberaSpawnableAsset>();
    if (!loaded && !test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return nullptr;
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
    const auto prepared = effect->Prewarm();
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
    LiberaTestFrame::End();
}
}

bool FLiberaPointSetEngineMeshTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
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
        LiberaTestWorld::Destroy(world);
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

    // #161: the CPU particles from the tip of /Engine/BasicShapes/Cone (Z up, cm) only: Point Set Weight keeps the
    // points at effect height >= 0.45 m. Each particle must be a baked vertex at host Z >= 45 cm turned into effect
    // space (cm -> m, host Z -> effect Y), and those vertices lie on the cone's axis (the tip, not the base rim).
    if (!FPaths::FileExists(FPaths::Combine(directory, TEXT("engine-mesh-tip.lfxp"))))
    {
        AddError(TEXT("engine-mesh-tip.lfxp is missing: regenerate the Point Set fixtures."));
        return false;
    }
    FString tipText;
    FGuid tipSystem;
    if (!TestTrue(TEXT("Read tip system id"), FFileHelper::LoadFileToString(tipText, *FPaths::Combine(directory, TEXT("engine-mesh-tip.system.txt")))) ||
        !TestTrue(TEXT("Parse tip system id"), FGuid::Parse(tipText.TrimStartAndEnd(), tipSystem)))
        return false;
    auto *tip = SpawnEngineMeshEffect(*this, *world, FPaths::Combine(directory, TEXT("engine-mesh-tip.lfxp")), false);
    if (!tip) return false;
    if (!TestEqual(TEXT("The component baked the cone"), tip->PointSetMeshBakes.Num(), 1)) return false;
    Step(*world, *tip, 1);
    TestTrue(FString::Printf(TEXT("Tip no error (%s)"), *tip->LastError), tip->LastError.IsEmpty());
    TArray<FVector3f> tipVertices;
    auto top = -1e9f;
    const auto &cone = tip->PointSetMeshBakes[0].Vertices;
    for (auto v = 0; v + 18 <= cone.Num(); v += 18)
    {
        top = FMath::Max(top, cone[v + 2]);
        if (cone[v + 2] >= 45.0f) tipVertices.Add(FVector3f(cone[v + 1] / 100, cone[v + 2] / 100, cone[v] / 100));
    }
    AddInfo(FString::Printf(TEXT("Cone: %d vertices, top %.2f cm, %d at or above 45 cm"), cone.Num() / 18, top, tipVertices.Num()));
    TestTrue(TEXT("The cone stands on Unreal's Z (its top is at least 45 cm up)"), tipVertices.Num() > 0);
    auto onAxis = 0;
    for (const auto &vertex : tipVertices) onAxis += FVector2f(vertex.X, vertex.Z).Size() < 0.05f ? 1 : 0;
    TestEqual(TEXT("Every vertex at or above 45 cm is on the cone's axis (the tip)"), onAxis, tipVertices.Num());
    count = 0;
    TestEqual(TEXT("Read tip particles"), tip->ReadCpuParticleBatch(FGuid(), 0, tipSystem, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
              ELiberaRuntimeResult::Ok);
    auto atTip = 0;
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto position = FVector3f(snapshots[i].position[0], snapshots[i].position[1], snapshots[i].position[2]);
        for (const auto &vertex : tipVertices)
            if (FVector3f::Distance(position, vertex) < 1e-3f)
            {
                ++atTip;
                break;
            }
        if (i == 0) AddInfo(FString::Printf(TEXT("Tip particle 0: %f %f %f"), position.X, position.Y, position.Z));
    }
    AddInfo(FString::Printf(TEXT("Tip: %d particles, %d on the tip"), static_cast<int32>(count), atTip));
    TestEqual(TEXT("The tip burst is alive"), static_cast<int32>(count), 256);
    TestEqual(TEXT("Every particle starts on the cone's tip, on the effect's up axis"), atTip, static_cast<int32>(count));
    tip->Stop();

    // #192: three copies of the cube, 2 m along X and 4 m along Z apart, made by a Procedural Model of the Attribute Graph.
    FString rowText;
    FGuid rowSystem;
    if (!TestTrue(TEXT("Read row system id"), FFileHelper::LoadFileToString(rowText, *FPaths::Combine(directory, TEXT("engine-mesh-row.system.txt")))) ||
        !TestTrue(TEXT("Parse row system id"), FGuid::Parse(rowText.TrimStartAndEnd(), rowSystem)))
        return false;
    auto *row = SpawnEngineMeshEffect(*this, *world, FPaths::Combine(directory, TEXT("engine-mesh-row.lfxp")), false);
    if (!row) return false;
    Step(*world, *row, 1);
    TestTrue(FString::Printf(TEXT("Row no error (%s)"), *row->LastError), row->LastError.IsEmpty());
    count = 0;
    TestEqual(TEXT("Read row particles"), row->ReadCpuParticleBatch(FGuid(), 0, rowSystem, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
              ELiberaRuntimeResult::Ok);
    int32 copies[3]{};
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto *p = snapshots[i].position;
        const auto copy = FMath::Clamp(FMath::RoundToInt32(p[0] / 2), 0, 2);
        const auto extent = FMath::Max3(FMath::Abs(p[0] - copy * 2), FMath::Abs(p[1]), FMath::Abs(p[2] - copy * 4));
        copies[copy] += FMath::Abs(extent - 0.5) < 1e-3 ? 1 : 0;
    }
    AddInfo(FString::Printf(TEXT("Row: %d particles, on the copies %d, %d, %d"), static_cast<int32>(count), copies[0], copies[1], copies[2]));
    TestEqual(TEXT("The row burst is alive"), static_cast<int32>(count), 256);
    TestEqual(TEXT("Every particle starts on a copy of the cube"), copies[0] + copies[1] + copies[2], static_cast<int32>(count));
    TestTrue(TEXT("Each copy has particles"), FMath::Min3(copies[0], copies[1], copies[2]) > 40);
    row->Stop();

    // #192: too many copies for a Procedural Model: the set is empty, and the log says once why, for both components of the effect.
    AddExpectedError(TEXT("is empty: its Procedural Model cannot be built: with [0-9]+ points of the Point Set 'Cube' it has too many vertices"),
                     EAutomationExpectedErrorFlags::Contains, 1);
    auto *first = SpawnEngineMeshEffect(*this, *world, FPaths::Combine(directory, TEXT("engine-mesh-full.lfxp")), false);
    if (!first) return false;
    Step(*world, *first, 3);
    auto *second = SpawnEngineMeshEffect(*this, *world, FPaths::Combine(directory, TEXT("engine-mesh-full.lfxp")), false, first->Package);
    if (!second) return false;
    Step(*world, *second, 3);
    first->Stop();
    second->Stop();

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
        const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
        if (!particle.alive) continue;
        ++alive;
        const auto extent = FMath::Max3(FMath::Abs(particle.position[0]), FMath::Abs(particle.position[1]), FMath::Abs(particle.position[2]));
        gpuOnFace += extent > 0.499f && extent < 0.501f ? 1 : 0;
        const auto normal = FVector3f(particle.color[0], particle.color[1], particle.color[2]);
        axisNormal += FMath::Abs(normal.GetAbsMax() - 1) < 1e-3f && FMath::Abs(normal.Size() - 1) < 1e-3f ? 1 : 0;
        twelve += particle.color[3] == bakedTriangles ? 1 : 0;
        if (index == 0) AddInfo(FString::Printf(TEXT("GPU triangles %f, baked %d"), particle.color[3], bakedTriangles));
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
