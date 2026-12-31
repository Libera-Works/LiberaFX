#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/MorphTarget.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuVerification.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"

// Skeletal Mesh Point Sets (#103 phase 5) in Unreal: the GPU Point Set fixture on the Skeletal Mesh
// /Engine/EngineMeshes/SkeletalCube, shown by a Poseable Mesh Component whose root bone is raised 2 m before play.
// The component bakes the reference pose and skin, publishes the pose before every step, and every GPU particle
// spawns on the raised cube: its reference-pose bounds (from the bake, cm, Z up) moved up 2 m in effect space.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>` (gpu-skeletal-mesh-unreal.lfxp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetSkeletalMeshTest, "Libera.Runtime.PointSetSkeletalMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPointSetSkeletalMeshTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU particles need a real RHI."));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-skeletal-mesh-unreal.lfxp")))))
        return false;
    bytes[28] = 0;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto *skeletal = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestNotNull(TEXT("SkeletalCube"), skeletal)) return false;
    // A morph target lifting every vertex 100 units (1 m) up, for this test only: morphs move points before skinning.
    const auto &lodModel = skeletal->GetImportedModel()->LODModels[0];
    auto deltas = TArray<FMorphTargetDelta>{};
    for (auto vertex = 0u; vertex < lodModel.NumVertices; ++vertex)
    {
        auto delta = FMorphTargetDelta{};
        delta.PositionDelta = FVector3f(0, 0, 100);
        delta.SourceIdx = vertex;
        deltas.Add(delta);
    }
    auto *lift = NewObject<UMorphTarget>(skeletal, TEXT("LiberaTestLift"), RF_Transient);
    lift->PopulateDeltas(deltas, 0, lodModel.Sections);
    skeletal->RegisterMorphTarget(lift, false);
    ON_SCOPE_EXIT
    {
        skeletal->UnregisterMorphTarget(lift, false);
    };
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
    auto *pose = NewObject<UPoseableMeshComponent>(actor);
    pose->SetSkinnedAssetAndUpdate(skeletal);
    actor->SetRootComponent(pose);
    pose->RegisterComponent();
    const auto root = skeletal->GetRefSkeleton().GetBoneName(0);
    pose->SetBoneLocationByName(root, pose->GetBoneLocationByName(root, EBoneSpaces::ComponentSpace) + FVector(0, 0, 200),
                                EBoneSpaces::ComponentSpace);
    pose->RefreshBoneTransforms();
    pose->MorphTargetWeights.Init(0.0f, skeletal->GetMorphTargets().Num());
    pose->MorphTargetWeights[skeletal->GetMorphTargets().IndexOfByKey(lift)] = 1.0f;
    AddInfo(FString::Printf(TEXT("root bone in component space: %s"), *pose->GetComponentSpaceTransforms()[0].GetLocation().ToString()));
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
    AddInfo(effect->LastError);
    if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        return false;
    if (!TestEqual(TEXT("The component baked the skeletal mesh"), effect->PointSetMeshBakes.Num(), 1) ||
        !TestTrue(TEXT("The bake has a skin"), effect->PointSetMeshBakes[0].BoneCount > 0 &&
                                                   effect->PointSetMeshBakes[0].Bones.Num() == effect->PointSetMeshBakes[0].Vertices.Num() / 18 * 4))
        return false;
    // Reference-pose bounds in effect space: (y, z, x) / 100.
    const auto &bake = effect->PointSetMeshBakes[0];
    auto low = FVector3f(1e9f), high = FVector3f(-1e9f);
    for (auto i = 0; i < bake.Vertices.Num(); i += 18)
    {
        const auto p = FVector3f(bake.Vertices[i + 1], bake.Vertices[i + 2], bake.Vertices[i]) / 100;
        low = FVector3f::Min(low, p);
        high = FVector3f::Max(high, p);
    }
    AddInfo(FString::Printf(TEXT("reference bounds %s .. %s, %d bones, root %s"), *low.ToString(), *high.ToString(), bake.BoneCount, *root.ToString()));
    for (auto step = 0; step < 10; ++step)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    FlushRenderingCommands();
    TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    ULiberaGpuEffectRuntime *runtime = nullptr;
    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    for (auto *object : objects)
        if (auto *candidate = Cast<ULiberaGpuEffectRuntime>(object); candidate && candidate->HasRuntimeState()) runtime = candidate;
    TArray<uint8> particles;
    FString report;
    if (!TestNotNull(TEXT("GPU runtime"), runtime) || !TestTrue(TEXT("GPU particle readback"), FLiberaGpuVerification::ReadParticles(*runtime, 64, particles, report)))
    {
        AddInfo(report);
        return false;
    }
    auto alive = 0, raised = 0;
    for (auto index = 0; index < 64; ++index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
        if (!particle.alive) continue;
        ++alive;
        const auto p = FVector3f(particle.position[0], particle.position[1], particle.position[2]);
        constexpr auto e = 1e-3f;
        raised += p.X >= low.X - e && p.X <= high.X + e && p.Z >= low.Z - e && p.Z <= high.Z + e &&
                  p.Y >= low.Y + 3 - e && p.Y <= high.Y + 3 + e ? 1 : 0;
        if (index == 0) AddInfo(FString::Printf(TEXT("particle 0: %s"), *p.ToString()));
    }
    AddInfo(FString::Printf(TEXT("alive %d, on the raised cube %d"), alive, raised));
    TestEqual(TEXT("Every GPU particle is alive"), alive, 64);
    TestEqual(TEXT("Every GPU particle spawns on the posed (raised 2 m) and morphed (lifted 1 m) mesh"), raised, 64);
    TestEqual(TEXT("The bake has the morph target"), bake.MorphCount, skeletal->GetMorphTargets().Num());
    effect->Stop();
    return !HasAnyErrors();
}
#endif
