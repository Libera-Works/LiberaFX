#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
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
#include "RHIGlobals.h"
#include "UObject/UObjectHash.h"

// #437 births spread along the way of a moving emitter in a real Unreal world, same expectations as Godot's
// spread_births_smoke and Unity's LiberaSpreadBirthsVerification: the actor flies and turns every tick. The births of a tick
// lie apart from each other, and the GPU Particle has each of them where the CPU system has it (GPU slot n - 1 is CPU
// particle n). Fixtures: `LiberaFx.Tests --spread-births-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpreadBirthsTest, "Libera.Runtime.SpreadBirths",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpreadBirthsTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSpreadBirthsFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSpreadBirthsFixtures"));
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the spread births check."));
        return false;
    }
    TArray<FString> lines;
    FGuid cpuSystem;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read spread-births.txt"),
                  FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("spread-births.txt")))) ||
        !TestTrue(TEXT("spread-births.txt names the CPU system"),
                  lines.Num() >= 1 && lines[0].StartsWith(TEXT("cpu ")) && FGuid::Parse(lines[0].RightChop(4).TrimStartAndEnd(), cpuSystem)) ||
        !TestTrue(TEXT("Read spread-births.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("spread-births.lfxp")))))
    {
        return false;
    }
    // Root GPU particles need a manually ended root, as in the other package checks.
    bytes[28] = 0;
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
    auto transform = FTransform(FRotator::ZeroRotator, FVector(1, 2, 3));
    actor->SetActorTransform(transform);
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
    if (played != ELiberaRuntimeResult::Ok)
    {
        AddError(FString::Printf(TEXT("Effect prepare=%d play=%d: %s"), static_cast<int32>(prepared), static_cast<int32>(played),
                                 *effect->LastError));
        return false;
    }
    const auto step = FTransform(FQuat(FVector(1, 1, 1).GetSafeNormal(), FMath::DegreesToRadians(20.0)), FVector(.5, 0, 0));
    for (auto tick = 0; tick < 12; ++tick)
    {
        transform = step * transform;
        actor->SetActorTransform(transform);
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    uint32 count = 0;
    if (!TestEqual(TEXT("Count the CPU particles"), effect->ReadCpuParticleCount(cpuSystem, count), ELiberaRuntimeResult::Ok) ||
        !TestTrue(TEXT("Ten births a tick"), count >= 118 && count <= 120)) return false;

    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    ULiberaGpuEffectRuntime *gpu = nullptr;
    for (auto *object : objects)
        if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
    TArray<uint8> state;
    FString report;
    if (!TestNotNull(TEXT("The effect runs its GPU particle"), gpu) ||
        !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(1024, state, report)))
    {
        AddInfo(report);
        return false;
    }
    auto largest = 0.0;
    auto together = 0;
    auto previous = FVector(1e9);
    for (uint32 index = 0; index < count; ++index)
    {
        uint64 id = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (!TestEqual(TEXT("Read a CPU particle"), effect->ReadCpuParticleAt(cpuSystem, index, id, x, y, z, r, g, b, a, sx, sy), ELiberaRuntimeResult::Ok))
            return false;
        const auto at = FVector(x, y, z);
        const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), static_cast<int32>(id) - 1);
        if (!TestTrue(TEXT("The GPU particle is alive"), particle.alive)) return false;
        largest = FMath::Max(largest, FVector::Dist(at, FVector(particle.position[0], particle.position[1], particle.position[2])));
        // The Color holds what the Emitter Delta of the last Update made of the position.
        largest = FMath::Max(largest, FVector::Dist(FVector(r, g, b), FVector(particle.color[0], particle.color[1], particle.color[2])));
        together += FVector::Dist(at, previous) < 1e-4 ? 1 : 0;
        previous = at;
    }
    AddInfo(FString::Printf(TEXT("%u births, %d on the place of another, largest GPU to CPU distance %f"), count, together, largest));
    TestEqual(TEXT("No two births share a place"), together, 0);
    TestTrue(TEXT("The GPU has every birth where the CPU has it"), largest < 2e-3);
    return true;
}
#endif
