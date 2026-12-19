#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "RenderingThread.h"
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

// #197 Moving Home in a real Unreal world, same expectations as Godot's moving_home_smoke and Unity's
// LiberaMovingHomeVerification. Each of a CPU and a GPU pair has a calm and a pushed particle whose Home drifts on the
// same curl noise; a Spring pulls each particle to its Home. The pushed one (ages 0.5-1 s) leaves the calm path and
// settles back onto it, far from where both were born. Fixtures: `LiberaFx.Tests --moving-home-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMovingHomeTest, "Libera.Runtime.MovingHome",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool ReadCpu(ULiberaSpawnableComponent *effect, const FGuid &system, FVector &position)
{
    uint32 count = 0;
    if (effect->ReadCpuParticleCount(system, count) != ELiberaRuntimeResult::Ok || count == 0) return false;
    uint64 particle = 0;
    double x, y, z, r, g, b, a, sx, sy;
    if (effect->ReadCpuParticleAt(system, 0, particle, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok) return false;
    position = FVector(x, y, z);
    return true;
}

// The first alive particle of one GPU runtime (capacity 4, 80-byte particles).
bool ReadGpu(ULiberaGpuEffectRuntime *runtime, FVector &position, FString &report)
{
    TArray<uint8> state;
    if (!runtime->ReadParticlesForTest(4, state, report)) return false;
    for (auto index = 0; index < 4; ++index)
    {
        uint32 alive = 0;
        FMemory::Memcpy(&alive, state.GetData() + index * 80 + 68, sizeof(alive));
        if (alive == 0) continue;
        const auto *particle = reinterpret_cast<const float *>(state.GetData() + index * 80);
        position = FVector(particle[0], particle[1], particle[2]);
        return true;
    }
    return false;
}
} // namespace

bool FLiberaMovingHomeTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMovingHomeFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMovingHomeFixtures"));
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU Moving Home check."));
        return false;
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read moving-home.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("moving-home.txt")))) ||
        !TestTrue(TEXT("Read moving-home.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("moving-home.lfxp")))))
        return false;
    TMap<FString, FGuid> ids;
    for (const auto &line : lines)
    {
        FString role, id;
        FGuid guid;
        if (line.Split(TEXT(" "), &role, &id) && FGuid::Parse(id.TrimStartAndEnd(), guid)) ids.Add(role, guid);
    }
    if (!TestTrue(TEXT("moving-home.txt names the CPU systems"), ids.Contains(TEXT("cpu-calm")) && ids.Contains(TEXT("cpu-pushed"))))
        return false;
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
    TArray<ULiberaGpuEffectRuntime *> gpu;
    const auto findGpu = [&] {
        gpu.Reset();
        objects.Reset();
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) gpu.Add(runtime);
    };
    // One whole game frame, render thread included: an engine frame never lets the game thread run more than a frame
    // ahead of the GPU steps, and without the flush hundreds of queued frames made the readback depend on load.
    const auto tick = [&] {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    };
    const auto birth = FVector(0, 1, 0);
    // During the push (age about 0.9 s): the pushed particles have left the calm path.
    for (auto frame = 0; frame < 54; ++frame) tick();
    FVector calm, pushed, gpuA, gpuB;
    FString report;
    findGpu();
    if (!TestTrue(TEXT("The CPU particles are alive"), ReadCpu(effect, ids[TEXT("cpu-calm")], calm) && ReadCpu(effect, ids[TEXT("cpu-pushed")], pushed)) ||
        !TestEqual(TEXT("The effect runs its two GPU particles"), gpu.Num(), 2) ||
        !TestTrue(TEXT("GPU particle readback"), ReadGpu(gpu[0], gpuA, report) && ReadGpu(gpu[1], gpuB, report)))
    {
        AddInfo(report);
        return false;
    }
    AddInfo(FString::Printf(TEXT("During the push: CPU separation %f m, GPU separation %f m"), FVector::Dist(calm, pushed), FVector::Dist(gpuA, gpuB)));
    TestTrue(TEXT("The push moves the CPU particle off the calm path"), FVector::Dist(calm, pushed) > .1);
    TestTrue(TEXT("The push moves the GPU particle off the calm path"), FVector::Dist(gpuA, gpuB) > .1);
    // Seven more seconds: back on the calm path, far from the birth place (Home moved).
    for (auto frame = 0; frame < 426; ++frame) tick();
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    if (!ReadCpu(effect, ids[TEXT("cpu-calm")], calm) || !ReadCpu(effect, ids[TEXT("cpu-pushed")], pushed) ||
        !ReadGpu(gpu[0], gpuA, report) || !ReadGpu(gpu[1], gpuB, report))
    {
        AddError(TEXT("Read the particles after the settle. ") + report);
        return false;
    }
    AddInfo(FString::Printf(TEXT("After 8 s: CPU separation %f m, drift %f m; GPU separation %f m, drift %f m"),
                            FVector::Dist(calm, pushed), FVector::Dist(calm, birth), FVector::Dist(gpuA, gpuB), FVector::Dist(gpuA, birth)));
    TestTrue(TEXT("The pushed CPU particle is back on the calm path"), FVector::Dist(calm, pushed) < .005);
    TestTrue(TEXT("The pushed GPU particle is back on the calm path"), FVector::Dist(gpuA, gpuB) < .005);
    TestTrue(TEXT("The CPU path drifted away from the birth place"), FVector::Dist(calm, birth) > .5);
    TestTrue(TEXT("The GPU path drifted away from the birth place"), FVector::Dist(gpuA, birth) > .5);
    return true;
}
#endif
