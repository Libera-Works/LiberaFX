#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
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
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "RenderingThread.h"

// Engine Spline Point Sets (#105) in Unreal: the CpuMeshSurface sample with its sphere replaced by the Engine Spline
// slot "Rail" (curve uniform). A Spline Component on the effect's actor (the default binding) is a closed circle of
// radius 300 cm in the XY plane (exact Bezier handles); Core converts it with the Unreal basis to a 3 m circle in the
// effect's XZ plane, so every particle starts on it. Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetEngineSplineTest, "Libera.Runtime.PointSetEngineSpline",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPointSetEngineSplineTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    FString systemText;
    if (!TestTrue(TEXT("Read system id"), FFileHelper::LoadFileToString(systemText, *FPaths::Combine(directory, TEXT("engine-spline.system.txt")))))
        return false;
    FGuid system;
    if (!TestTrue(TEXT("Parse system id"), FGuid::Parse(systemText.TrimStartAndEnd(), system))) return false;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("engine-spline.lfxp"))))) return false;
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

    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    // A closed circle, radius 300 cm: Hermite tangents 3 x the Bezier handle (0.5523 r).
    auto *spline = NewObject<USplineComponent>(actor);
    spline->SetupAttachment(root);
    spline->RegisterComponent();
    spline->ClearSplinePoints(false);
    constexpr double radius = 300, tangent = 3 * 0.5522847 * radius;
    const FVector points[] = {{radius, 0, 0}, {0, radius, 0}, {-radius, 0, 0}, {0, -radius, 0}};
    const FVector directions[] = {{0, 1, 0}, {-1, 0, 0}, {0, -1, 0}, {1, 0, 0}};
    for (auto index = 0; index < 4; ++index) spline->AddSplinePoint(points[index], ESplineCoordinateSpace::Local, false);
    spline->SetClosedLoop(true, false);
    for (auto index = 0; index < 4; ++index)
        spline->SetTangentsAtSplinePoint(index, directions[index] * tangent, directions[index] * tangent, ESplineCoordinateSpace::Local, false);
    spline->UpdateSpline();
    actor->AddInstanceComponent(spline);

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
    AddInfo(FString::Printf(TEXT("prepare=%d play=%d %s"), static_cast<int32>(prepared), static_cast<int32>(played), *effect->LastError));
    if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        return false;
    effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
    effect->UpdateOwnerPresentation();
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    FlushRenderingCommands();
    TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());

    liberafx::CpuParticleSnapshot snapshots[512];
    SIZE_T count = 0;
    TestEqual(TEXT("Read CPU particles"), effect->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
              ELiberaRuntimeResult::Ok);
    auto onCircle = 0, positiveX = 0, positiveZ = 0;
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto *p = snapshots[i].position;
        // One 1/60 s step at 3 m/s along the curve's normal (+Y) lifts them 0.05 m.
        onCircle += FMath::Abs(FMath::Sqrt(p[0] * p[0] + p[2] * p[2]) - 3) < 0.05 && FMath::Abs(p[1] - 0.05) < 0.01 ? 1 : 0;
        positiveX += p[0] > 0 ? 1 : 0;
        positiveZ += p[2] > 0 ? 1 : 0;
        if (i < 2) AddInfo(FString::Printf(TEXT("Particle %d: %f %f %f"), static_cast<int32>(i), p[0], p[1], p[2]));
    }
    AddInfo(FString::Printf(TEXT("%d particles, %d on the circle, %d +x, %d +z"), static_cast<int32>(count), onCircle, positiveX, positiveZ));
    TestEqual(TEXT("The burst is alive"), static_cast<int32>(count), 256);
    TestEqual(TEXT("Every particle starts on the Spline Component's circle"), onCircle, static_cast<int32>(count));
    TestTrue(TEXT("The particles go all the way round"), positiveX > 100 && positiveZ > 100);
    effect->Stop();
    return !HasAnyErrors();
}
#endif
