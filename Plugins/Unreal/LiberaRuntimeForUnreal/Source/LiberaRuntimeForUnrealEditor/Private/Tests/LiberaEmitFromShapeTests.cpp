#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

// Emit from Shape (#192, docs/design/shape-attribute.md), same fixtures and limits as Godot's emit_from_shape_smoke and
// Unity's LiberaEmitFromShapeVerification: particles on a sphere of radius 1 of the Attribute Graph, from its surface (its
// Point Set), from its inside (the formula) and, for a twisted sphere ("solid"), from the inside by a Point Set with weights
// by volume; "text" is the points of a text (#116). emit-shape-*.lfxp: CPU particles, 100 in the first step; gpu-emit-shape-*.lfxp: 64 GPU particles (text: 256).
// Fixtures: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEmitFromShapeTest, "Libera.Runtime.EmitFromShape",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool EmitShapeReadCpu(FAutomationTestBase& test, ULiberaSpawnableComponent& effect, const FString& directory, const FString& name, TArray<FVector>& places)
{
    FString text;
    FGuid system;
    if (!test.TestTrue(TEXT("Read node id"), FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, name + TEXT(".node.txt"))) &&
                                                 FGuid::Parse(text.TrimStartAndEnd(), system)))
        return false;
    liberafx::CpuParticleSnapshot snapshots[512];
    SIZE_T count = 0;
    if (!test.TestEqual(TEXT("Read CPU particles"), effect.ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
                        ELiberaRuntimeResult::Ok))
        return false;
    for (SIZE_T index = 0; index < count; ++index)
        places.Add(FVector(snapshots[index].position[0], snapshots[index].position[1], snapshots[index].position[2]));
    return true;
}

bool EmitShapeReadGpu(FAutomationTestBase& test, ULiberaSpawnableComponent& effect, TArray<FVector>& places)
{
    ULiberaGpuEffectRuntime* runtime = nullptr;
    TArray<UObject*> objects;
    GetObjectsWithOuter(effect.GetOwner(), objects, EGetObjectsFlags::None);
    for (auto* object : objects)
        if (auto* candidate = Cast<ULiberaGpuEffectRuntime>(object); candidate && candidate->HasRuntimeState()) runtime = candidate;
    TArray<uint8> particles;
    FString report;
    if (!test.TestNotNull(TEXT("GPU runtime"), runtime) || !test.TestTrue(TEXT("GPU particle readback"), runtime->ReadParticlesForTest(runtime->GetParticleCapacity(), particles, report)))
    {
        test.AddInfo(report);
        return false;
    }
    for (auto index = 0; index < runtime->GetParticleCapacity(); ++index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
        if (particle.alive) places.Add(FVector(particle.position[0], particle.position[1], particle.position[2]));
    }
    return true;
}

// A place on the surface has the radius of the sphere (its flat faces lie a little inside); the inside is filled evenly, so
// about a third of the places are nearer to the middle than 0.7.
void EmitShapeCheck(FAutomationTestBase& test, const FString& name, const TArray<FVector>& places, bool surface)
{
    auto smallest = 1e9, largest = 0.0;
    auto inner = 0;
    auto middle = FVector::ZeroVector;
    for (const auto& place : places)
    {
        smallest = FMath::Min(smallest, place.Size());
        largest = FMath::Max(largest, place.Size());
        inner += place.Size() < 0.7 ? 1 : 0;
        middle += place / places.Num();
    }
    const auto line = FString::Printf(TEXT("%s: %d particles, radius %f .. %f, inner %d, middle %s"), *name, places.Num(), smallest, largest, inner, *middle.ToString());
    test.AddInfo(line);
    test.TestTrue(TEXT("Enough particles: ") + line, places.Num() >= 64);
    const auto text = name.EndsWith(TEXT("text"));
    test.TestTrue(TEXT("Every particle is in the sphere: ") + line, largest < (text ? 1.05 : 1.01));
    test.TestTrue(TEXT("The particles are all around: ") + line, middle.Size() < 0.35);
    if (text) // #116: the points of a text are flat, upright and as wide as the word
    {
        FBox box(places);
        test.TestTrue(FString::Printf(TEXT("The particles stand on the word (%s .. %s): %s"), *box.Min.ToString(), *box.Max.ToString(), *line),
                      box.Min.X < -0.7 && box.Max.X > 0.7 && box.Min.Y > -0.2 && box.Max.Y < 0.2 && box.Min.Z > -0.002 && box.Max.Z < 0.002);
    }
    else if (surface) test.TestTrue(TEXT("Every particle is on the surface: ") + line, smallest > 0.94);
    else test.TestTrue(TEXT("The inside is filled: ") + line, inner > places.Num() / 8 && inner < places.Num() * 5 / 8);
}

bool EmitShapeRun(FAutomationTestBase& test, const FString& directory, const FString& name, bool gpu, bool surface)
{
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read ") + name, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, name + TEXT(".lfxp"))))) return false;
    if (gpu) bytes[28] = 0; // root GPU particles need a manually ended root
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept ") + name, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre: effect space is world space.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = effect->Play();
    if (!test.TestEqual(TEXT("Prepare ") + name + TEXT(" ") + effect->LastError, prepared, ELiberaRuntimeResult::Ok) ||
        !test.TestEqual(TEXT("Play ") + name + TEXT(" ") + effect->LastError, played, ELiberaRuntimeResult::Ok))
        return false;
    TArray<FVector> places;
    // The CPU particles are read where their first step made them.
    for (auto step = 0; step < (gpu ? 10 : 3) && places.IsEmpty(); ++step)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        if (!gpu && !EmitShapeReadCpu(test, *effect, directory, name, places)) return false;
    }
    LiberaTestFrame::End();
    test.TestTrue(FString::Printf(TEXT("%s: no error (%s)"), *name, *effect->LastError), effect->LastError.IsEmpty());
    if (gpu && !EmitShapeReadGpu(test, *effect, places)) return false;
    EmitShapeCheck(test, name, places, surface);
    effect->Stop();
    return true;
}
}

bool FLiberaEmitFromShapeTest::RunTest(const FString&)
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
    for (const auto* shape : {TEXT("surface"), TEXT("inside"), TEXT("solid"), TEXT("text")})
        for (const auto gpu : {false, true})
            if (!EmitShapeRun(*this, directory, FString(gpu ? TEXT("gpu-emit-shape-") : TEXT("emit-shape-")) + shape, gpu, FCString::Strcmp(shape, TEXT("surface")) == 0))
                return false;
    return !HasAnyErrors();
}
#endif
