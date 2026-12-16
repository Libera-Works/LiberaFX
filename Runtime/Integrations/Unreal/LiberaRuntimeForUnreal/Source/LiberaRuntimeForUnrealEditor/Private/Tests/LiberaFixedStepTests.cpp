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

// #147 fixed step (docs/design/time-determinism.md, "Fixed step") in a real Unreal world, the same check as Godot's
// fixed_step_smoke and Unity's LiberaFixedStepVerification. The fixture (`LiberaFx.Tests --fixed-step-fixtures <dir>`)
// has a 60 Hz fixed step and a CPU and a GPU system with the same emission: 30 per second, a burst in step 31 and one in
// step 34 (the first and the second step of a 30 fps frame). Played for 1 s at 30, 60 and 144 fps, the CPU particles and
// the whole GPU particle buffer are the same bit for bit: the GPU is dispatched once per step with that step's inputs.
// Those runs read the simulation itself (render interpolation off). #250: a 144 fps run that interpolates simulates the
// same buffer, and draws each live particle between its copy from before the last step and its last step by the alpha.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFixedStepTest, "Libera.Runtime.FixedStep",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr auto kLbFixedStepCapacity = 64;

struct FFixedStepRun
{
    TArray<uint8> Gpu;           // the GPU particle buffer, whatever its layout
    TMap<uint64, FVector> Cpu;   // CPU particles by id (float positions, compared exactly)
    double EffectTime = -1;
    // #250, interpolating runs only: the previous-step copy, the drawn particles and the alpha they were mixed by.
    TArray<uint8> Previous, Drawn;
    bool bBlended = false;
    float Blend = -1;
};

bool PlayFixedStep(FAutomationTestBase &test, const TArray<uint8> &bytes, const FGuid &cpuSystem, int32 fps, FFixedStepRun &out,
    bool bInterpolate = false)
{
    auto *package = NewObject<ULiberaSpawnableAsset>();
    auto copy = bytes;
    copy[28] = 0; // root GPU particles need a manually ended root, as in the other package checks
    if (!test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(copy), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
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
        test.AddError(FString::Printf(TEXT("%d fps: prepare=%d play=%d: %s"), fps, int32(prepared), int32(played), *effect->LastError));
        return false;
    }
    if (!test.TestEqual(TEXT("Set render interpolation"), effect->SetRenderInterpolation(bInterpolate), ELiberaRuntimeResult::Ok))
        return false;
    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    ULiberaGpuEffectRuntime *gpu = nullptr;
    for (auto *object : objects)
        if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu = runtime;
    if (!test.TestNotNull(TEXT("The effect runs its GPU system"), gpu)) return false;
    // 1 s of frames, then a quarter step more: the engine's float deltas do not add up to exactly 1 s, and the extra
    // time (less than a step) makes every frame rate run the same 60 steps.
    auto tick = [&](float delta)
    {
        effect->TickComponent(delta, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
    };
    for (auto frame = 0; frame < fps; ++frame) tick(1.0f / fps);
    tick(1.0f / 240);
    if (!test.TestEqual(FString::Printf(TEXT("%d fps: advance succeeded"), fps), effect->LastResult, ELiberaRuntimeResult::Ok))
    {
        test.AddInfo(effect->LastError);
        return false;
    }
    out.EffectTime = effect->TimeSeconds;
    FString report;
    if (!gpu->ReadParticlesForTest(kLbFixedStepCapacity, out.Gpu, report))
    {
        test.AddError(FString::Printf(TEXT("%d fps: GPU particle readback: %s"), fps, *report));
        return false;
    }
    out.Blend = effect->ReadRenderBlend();
    if (bInterpolate && !gpu->ReadRenderBlendForTest(kLbFixedStepCapacity, out.Previous, out.Drawn, out.bBlended, report))
    {
        test.AddError(FString::Printf(TEXT("%d fps: render blend readback: %s"), fps, *report));
        return false;
    }
    uint32 total = 0;
    if (effect->ReadCpuParticleCount(cpuSystem, total) != ELiberaRuntimeResult::Ok) return false;
    for (auto index = 0u; index < total; ++index)
    {
        uint64 particle = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (effect->ReadCpuParticleAt(cpuSystem, index, particle, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok) return false;
        out.Cpu.Add(particle, FVector(x, y, z));
    }
    return true;
}
} // namespace

bool FLiberaFixedStepTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFixedStepFixtures="), directory))
    {
        AddWarning(TEXT("Fixed step fixtures not supplied; pass -LiberaFixedStepFixtures=<dir> to execute this test."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU fixed step check."));
        return false;
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read fixed-step.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("fixed-step.txt")))) ||
        !TestTrue(TEXT("Read fixed-step.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("fixed-step.lfxp")))))
        return false;
    TMap<FString, FGuid> ids;
    for (const auto &line : lines)
    {
        FString role, id;
        FGuid guid;
        if (line.Split(TEXT(" "), &role, &id) && FGuid::Parse(id.TrimStartAndEnd(), guid)) ids.Add(role, guid);
    }
    if (!TestTrue(TEXT("fixed-step.txt names the CPU system"), ids.Contains(TEXT("cpu")))) return false;
    TMap<int32, FFixedStepRun> runs;
    for (const auto fps : {30, 60, 144})
        if (!PlayFixedStep(*this, bytes, ids[TEXT("cpu")], fps, runs.Add(fps))) return false;
    const auto &reference = runs[60];
    // 30 per second for 1 s plus the bursts of 5 and 3.
    TestEqual(TEXT("60 fps: the CPU system holds 38 particles"), reference.Cpu.Num(), 38);
    // The same particles live on the GPU (80-byte particles, alive flag at byte 68, as in SpawnTiming).
    auto gpuAlive = 0;
    for (auto index = 0; index + 80 <= reference.Gpu.Num(); index += 80)
    {
        uint32 alive = 0;
        FMemory::Memcpy(&alive, reference.Gpu.GetData() + index + 68, sizeof(alive));
        gpuAlive += alive != 0;
    }
    TestEqual(TEXT("60 fps: the GPU system holds 38 particles"), gpuAlive, 38);
    for (const auto fps : {30, 144})
    {
        const auto &run = runs[fps];
        AddInfo(FString::Printf(TEXT("%d fps: effect time %.9f, %d CPU particles, %d GPU bytes"), fps, run.EffectTime, run.Cpu.Num(), run.Gpu.Num()));
        TestEqual(FString::Printf(TEXT("%d fps: the effect ran 60 steps"), fps), run.EffectTime, reference.EffectTime);
        auto sameCpu = run.Cpu.Num() == reference.Cpu.Num();
        for (const auto &particle : run.Cpu)
        {
            const auto *other = reference.Cpu.Find(particle.Key);
            sameCpu = sameCpu && other && *other == particle.Value;
        }
        TestTrue(FString::Printf(TEXT("%d fps: the CPU particles match 60 fps bit for bit"), fps), sameCpu);
        for (auto byte = 0; byte < FMath::Min(run.Gpu.Num(), reference.Gpu.Num()); ++byte)
            if (run.Gpu[byte] != reference.Gpu[byte])
            {
                AddInfo(FString::Printf(TEXT("%d fps: first GPU difference at byte %d (of %d)"), fps, byte, run.Gpu.Num()));
                break;
            }
        TestTrue(FString::Printf(TEXT("%d fps: the GPU particle buffer matches 60 fps bit for bit"), fps),
                 run.Gpu.Num() == reference.Gpu.Num() && FMemory::Memcmp(run.Gpu.GetData(), reference.Gpu.GetData(), run.Gpu.Num()) == 0);
    }
    TestEqual(TEXT("60 fps: effect time is 1 s"), reference.EffectTime, 1.0);
    // #250: interpolating changes only what is drawn.
    FFixedStepRun mixed;
    if (!PlayFixedStep(*this, bytes, ids[TEXT("cpu")], 144, mixed, true)) return false;
    TestTrue(TEXT("Interpolating, the GPU simulation matches 144 fps without it bit for bit"),
             mixed.Gpu.Num() == runs[144].Gpu.Num() && FMemory::Memcmp(mixed.Gpu.GetData(), runs[144].Gpu.GetData(), mixed.Gpu.Num()) == 0);
    TestEqual(TEXT("Not interpolating, the blend is -1 (draw the last step)"), runs[144].Blend, -1.0f);
    AddInfo(FString::Printf(TEXT("Interpolating at 144 fps: alpha %.6f"), mixed.Blend));
    TestTrue(TEXT("Interpolating, the alpha lies between 0 and 1 and the drawn buffer is the blend"),
             mixed.Blend > 0 && mixed.Blend < 1 && mixed.bBlended);
    auto mixedSlots = 0;
    auto worst = 0.0f;
    for (auto slot = 0; slot * 80 + 80 <= mixed.Gpu.Num(); ++slot)
    {
        const auto *current = reinterpret_cast<const float *>(mixed.Gpu.GetData() + slot * 80);
        const auto *previous = reinterpret_cast<const float *>(mixed.Previous.GetData() + slot * 80);
        const auto *drawn = reinterpret_cast<const float *>(mixed.Drawn.GetData() + slot * 80);
        const auto *currentWords = reinterpret_cast<const uint32 *>(current);
        const auto *previousWords = reinterpret_cast<const uint32 *>(previous);
        // Words 16-19 are seed / alive / Custom1 / Custom2: the same particle is alive in both with the same seed.
        const auto same = currentWords[17] != 0 && previousWords[17] != 0 && currentWords[16] == previousWords[16] &&
                          previous[3] <= current[3];
        // Mixed: position and age (0-3), colour (8-11), size and rotation (12-14); the rest is the last step's.
        for (auto word = 0; word < 20; ++word)
        {
            const auto mixes = same && (word < 4 || (word >= 8 && word < 15));
            const auto want = mixes ? previous[word] + (current[word] - previous[word]) * mixed.Blend : current[word];
            const auto error = mixes ? FMath::Abs(drawn[word] - want) : (currentWords[word] == reinterpret_cast<const uint32 *>(drawn)[word] ? 0.0f : 1.0f);
            worst = FMath::Max(worst, error);
        }
        mixedSlots += same && FMemory::Memcmp(previous, current, 12) != 0;
    }
    AddInfo(FString::Printf(TEXT("Interpolating: %d moving particles mixed, largest difference %g"), mixedSlots, worst));
    TestTrue(TEXT("Interpolating, moving live particles are drawn between their two steps"), mixedSlots > 10);
    TestTrue(TEXT("Interpolating, every drawn particle is its blend (1e-5)"), worst <= 1e-5f);
    return true;
}
#endif
