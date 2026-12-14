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
#include "RHIGlobals.h"
#include "UObject/UObjectHash.h"

// #224 Spawn timing (docs/design/time-determinism.md, "Start step") in a real Unreal world, the same checks as Godot's
// spawn_timing_smoke and Unity's LiberaSpawnTimingVerification. One CPU and one GPU system burst 8 particles at (0, 1, 0)
// moving +X at 1 m/s. Play runs the start step: both systems hold 8 particles at x = 0 before any tick, and each tick
// of 1/60 s moves them by 1/60 m, matching the CPU reference (liberafx_spawn_timing_tests).
// Fixtures: `LiberaFx.Tests --spawn-timing-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnTimingTest, "Libera.Runtime.SpawnTiming",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr auto kLbSpawnTimingCount = 8;
constexpr auto kLbSpawnTimingFrames = 3;

// The CPU system's particle count and its worst distance from the expected position.
bool ReadSpawnTimingCpu(ULiberaSpawnableComponent *effect, const FGuid &system, const FVector &expected, int32 &count, double &worst)
{
    uint32 total = 0;
    if (effect->ReadCpuParticleCount(system, total) != ELiberaRuntimeResult::Ok) return false;
    count = static_cast<int32>(total);
    for (auto index = 0u; index < total; ++index)
    {
        uint64 particle = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (effect->ReadCpuParticleAt(system, index, particle, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok) return false;
        worst = FMath::Max(worst, FVector::Dist(FVector(x, y, z), expected));
    }
    return true;
}

// The GPU system's alive particles (capacity 8, 80-byte particles) and their worst distance from the expected position.
bool ReadSpawnTimingGpu(ULiberaGpuEffectRuntime *runtime, const FVector &expected, int32 &count, double &worst, FString &report)
{
    TArray<uint8> state;
    if (!runtime->ReadParticlesForTest(kLbSpawnTimingCount, state, report)) return false;
    count = 0;
    for (auto index = 0; index < kLbSpawnTimingCount; ++index)
    {
        uint32 alive = 0;
        FMemory::Memcpy(&alive, state.GetData() + index * 80 + 68, sizeof(alive));
        if (alive == 0) continue;
        ++count;
        const auto *particle = reinterpret_cast<const float *>(state.GetData() + index * 80);
        worst = FMath::Max(worst, FVector::Dist(FVector(particle[0], particle[1], particle[2]), expected));
    }
    return true;
}
} // namespace

bool FLiberaSpawnTimingTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSpawnTimingFixtures="), directory))
    {
        AddWarning(TEXT("Spawn timing fixtures not supplied; pass -LiberaSpawnTimingFixtures=<dir> to execute this test."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU spawn timing check."));
        return false;
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read spawn-timing.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("spawn-timing.txt")))) ||
        !TestTrue(TEXT("Read spawn-timing.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("spawn-timing.lfxp")))))
        return false;
    TMap<FString, FGuid> ids;
    for (const auto &line : lines)
    {
        FString role, id;
        FGuid guid;
        if (line.Split(TEXT(" "), &role, &id) && FGuid::Parse(id.TrimStartAndEnd(), guid)) ids.Add(role, guid);
    }
    if (!TestTrue(TEXT("spawn-timing.txt names the CPU system"), ids.Contains(TEXT("cpu")))) return false;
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
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->PrewarmEffect();
    const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
    if (played != ELiberaRuntimeResult::Ok)
    {
        AddError(FString::Printf(TEXT("Effect prepare=%d play=%d: %s"), static_cast<int32>(prepared), static_cast<int32>(played),
                                 *effect->LastError));
        return false;
    }
    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    ULiberaGpuEffectRuntime *gpu = nullptr;
    for (auto *object : objects)
        if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
    if (!TestNotNull(TEXT("The effect runs its GPU system"), gpu)) return false;
    for (auto frame = 0; frame <= kLbSpawnTimingFrames; ++frame)
    {
        if (frame > 0)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
        const auto expected = FVector(frame / 60.0, 1, 0);
        auto cpuCount = 0, gpuCount = 0;
        auto worst = 0.0;
        FString report;
        if (!TestTrue(TEXT("Read the CPU particles"), ReadSpawnTimingCpu(effect, ids[TEXT("cpu")], expected, cpuCount, worst)) ||
            !TestTrue(TEXT("GPU particle readback"), ReadSpawnTimingGpu(gpu, expected, gpuCount, worst, report)))
        {
            AddInfo(report);
            return false;
        }
        AddInfo(FString::Printf(TEXT("Frame %d: CPU %d, GPU %d particles, worst distance from x = %f: %f"), frame, cpuCount, gpuCount,
                                expected.X, worst));
        TestEqual(FString::Printf(TEXT("Frame %d CPU particles"), frame), cpuCount, kLbSpawnTimingCount);
        TestEqual(FString::Printf(TEXT("Frame %d GPU particles"), frame), gpuCount, kLbSpawnTimingCount);
        TestTrue(FString::Printf(TEXT("Frame %d: every particle is at x = %f (worst %f)"), frame, expected.X, worst), worst < 1e-4);
    }
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    return true;
}
#endif
