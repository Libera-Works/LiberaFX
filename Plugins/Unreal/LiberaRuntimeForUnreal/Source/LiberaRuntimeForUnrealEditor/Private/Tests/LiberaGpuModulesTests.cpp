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

// #175 box 5 GPU standard modules in a real Unreal world, same expectations as Godot's gpu_modules_smoke and Unity's
// LiberaGpuModulesVerification: the GpuStandardModules sample runs the same module stack (Initialize Particle, Point
// Attraction Force, Limit Velocity, Velocity / Color / Size over Life) on a CPU row (standard CPU modules) and a GPU
// row (the same groups in kernels) offset along Z; the size of both rows swings with a Wave (#207). Every setting is deterministic, so after 60 ticks each GPU particle, moved
// back by the offset, matches a CPU particle's position, color and size.
// Fixtures: `LiberaFx.Tests --gpu-modules-fixtures <dir>`, passed as -LiberaGpuModulesFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuModulesTest, "Libera.Runtime.GpuModules",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuModulesTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaGpuModulesFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaGpuModulesFixtures"));
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU standard modules check."));
        return false;
    }
    TArray<FString> lines;
    FGuid cpuSystem;
    double offset = 0;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-modules.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("gpu-modules.txt")))))
    {
        return false;
    }
    for (const auto &line : lines)
    {
        if (line.StartsWith(TEXT("cpu "))) FGuid::Parse(line.RightChop(4).TrimStartAndEnd(), cpuSystem);
        if (line.StartsWith(TEXT("offset "))) offset = FCString::Atod(*line.RightChop(7));
    }
    if (!TestTrue(TEXT("gpu-modules.txt names the CPU system and the row offset"), cpuSystem.IsValid() && offset > 0) ||
        !TestTrue(TEXT("Read gpu-modules.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-modules.lfxp")))))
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
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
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
    for (auto tick = 0; tick < 60; ++tick)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);

    struct FCpuParticle
    {
        FVector Position;
        FVector4 Color;
        FVector2D Size;
    };
    TArray<FCpuParticle> cpu;
    uint32 count = 0;
    if (effect->ReadCpuParticleCount(cpuSystem, count) == ELiberaRuntimeResult::Ok)
    {
        for (uint32 index = 0; index < count; ++index)
        {
            uint64 particle = 0;
            double x, y, z, r, g, b, a, sx, sy;
            if (effect->ReadCpuParticleAt(cpuSystem, index, particle, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok)
                cpu.Add({FVector(x, y, z), FVector4(r, g, b, a), FVector2D(sx, sy)});
        }
    }
    if (!TestEqual(TEXT("16 CPU particles are alive"), cpu.Num(), 16)) return false;

    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    ULiberaGpuEffectRuntime *gpu = nullptr;
    for (auto *object : objects)
        if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
    TArray<uint8> state;
    FString report;
    if (!TestNotNull(TEXT("The effect runs its GPU particle"), gpu) || !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(16, state, report)))
    {
        AddInfo(report);
        return false;
    }
    auto matched = 0;
    double worstPosition = 0, worstColor = 0, worstSize = 0;
    for (auto index = 0; index < 16; ++index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), index);
        if (!particle.alive) continue;
        const FVector position(particle.position[0], particle.position[1], particle.position[2] - offset);
        // The nearest CPU particle (the rows start 0.5 m apart).
        const FCpuParticle *nearest = nullptr;
        for (const auto &other : cpu)
            if (!nearest || FVector::DistSquared(other.Position, position) < FVector::DistSquared(nearest->Position, position)) nearest = &other;
        worstPosition = FMath::Max(worstPosition, FVector::Dist(nearest->Position, position));
        for (auto lane = 0; lane < 4; ++lane) worstColor = FMath::Max(worstColor, FMath::Abs(particle.color[lane] - nearest->Color[lane]));
        worstSize = FMath::Max(worstSize, FMath::Max(FMath::Abs(particle.size[0] - nearest->Size.X), FMath::Abs(particle.size[1] - nearest->Size.Y)));
        if (matched++ == 0)
            AddInfo(FString::Printf(TEXT("GPU %s color (%f, %f, %f, %f) size %f; CPU %s color %s"), *position.ToString(), particle.color[0], particle.color[1],
                                    particle.color[2], particle.color[3], particle.size[0], *nearest->Position.ToString(), *nearest->Color.ToString()));
    }
    AddInfo(FString::Printf(TEXT("%d GPU particles; worst position %.2e m, color %.2e, size %.2e"), matched, worstPosition, worstColor, worstSize));
    TestEqual(TEXT("16 GPU particles are alive"), matched, 16);
    TestTrue(TEXT("GPU modules match the CPU modules"), worstPosition < 2e-3 && worstColor < 2e-3 && worstSize < 1e-3);
    return true;
}
#endif
