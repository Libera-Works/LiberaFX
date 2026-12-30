#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectAsset.h"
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

// Indirect GPU spawn (#212, docs/design/gpu-event-spawn.md) on a real RHI, as Godot's gpu_event_spawn_smoke and Unity's
// LiberaGpuEventSpawnVerification. gpu-fireworks.lfxp: 8 GPU "Rockets" (x = 0.5 i - 1.75) rise and die at 0.3 + 0.05 i s;
// GPU "Sparks" spawn 24 children per death on the GPU (Events so far x 24), each at its rocket's death. After 90 frames
// of 1/60 s, as the CPU event spawn would: SpawnState holds 8 events taken and 192 births, none dropped; 192 sparks live,
// in 8 groups of 24 at one point each: rocket i's death, (0.5 i - 1.75, 2 (0.3 + 0.05 i), 0) within 0.05.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuEventSpawnTest, "Libera.Runtime.GpuEventSpawn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuEventSpawnTest::RunTest(const FString &)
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
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-fireworks.lfxp")))))
    {
        return false;
    }
    bytes[28] = 0; // Root GPU particles need a manually ended root, as in the GPU fixture test.
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectAxes = FIntVector(1, 2, 3); // effect space = world space
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = effect->Play();
    if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
    {
        AddInfo(effect->LastError);
        return false;
    }
    ON_SCOPE_EXIT
    {
        effect->Stop();
    };
    constexpr uint32 rocketCount = 8, perEvent = 24, capacity = 512;
    ULiberaGpuEffectRuntime *sparks = nullptr;
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
        {
            auto *runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (runtime && runtime->HasRuntimeState() && runtime->GetParticleCapacity() == int32(capacity)) sparks = runtime;
        }
    }
    if (!TestNotNull(TEXT("Sparks runtime (512 slots)"), sparks))
    {
        return false;
    }
    for (auto frame = 1; frame <= 90; ++frame)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        ENQUEUE_RENDER_COMMAND(LiberaGpuEventSpawnFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
        LiberaTestFrame::End();
        // #574: a pause of two frames after each step loses no birth: the events wait for the step that takes them.
        for (auto still = 0; still < 2; ++still)
        {
            effect->TickComponent(0, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0);
            LiberaTestFrame::End();
        }
    }
    if (!TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty()))
    {
        return false;
    }
    TArray<uint32> state;
    FString report;
    if (!TestTrue(TEXT("SpawnState readback"), sparks->ReadSpawnStateForTest(state, report)))
    {
        AddInfo(report);
        return false;
    }
    AddInfo(FString::Printf(TEXT("SpawnState: births %u, events %u, takes %u, dropped %u, set %u, K %u"),
        state[3], state[8], state[4], state[5], state[6], state[7]));
    if (!TestTrue(TEXT("8 rocket deaths spawn 24 sparks each, none dropped"),
            state[8] == rocketCount && state[3] == rocketCount * perEvent && state[5] == 0 && state[7] == perEvent))
    {
        return false;
    }
    TArray<uint8> particleBytes;
    if (!TestTrue(TEXT("Spark particles"), sparks->ReadParticlesForTest(int32(capacity), particleBytes, report)))
    {
        AddInfo(report);
        return false;
    }
    TMap<int32, TArray<FVector3f>> groups;
    auto alive = 0u;
    for (auto slot = 0u; slot < capacity; ++slot)
    {
        const auto particle = liberafx::gpu::readGpuParticle(particleBytes.GetData(), slot);
        if (!particle.alive) continue;
        ++alive;
        const auto at = FVector3f(particle.position[0], particle.position[1], particle.position[2]);
        groups.FindOrAdd(FMath::RoundToInt((at.X + 1.75f) / 0.5f)).Add(at);
    }
    AddInfo(FString::Printf(TEXT("Alive sparks %u in %d groups"), alive, groups.Num()));
    if (!TestTrue(TEXT("192 sparks live, from every rocket"), alive == rocketCount * perEvent && groups.Num() == int32(rocketCount)))
    {
        return false;
    }
    auto previousY = -MAX_flt;
    for (auto rocket = 0; rocket < int32(rocketCount); ++rocket)
    {
        const auto *points = groups.Find(rocket);
        if (!TestNotNull(FString::Printf(TEXT("Rocket %d spawns"), rocket), points)) return false;
        const auto first = (*points)[0];
        AddInfo(FString::Printf(TEXT("Rocket %d: %d sparks at %s"), rocket, points->Num(), *first.ToString()));
        auto together = points->Num() == int32(perEvent);
        for (const auto &at : *points) together = together && (at - first).Length() < 1e-5f;
        if (!TestTrue(FString::Printf(TEXT("24 sparks at rocket %d's death"), rocket), together)) return false;
        if (!TestTrue(FString::Printf(TEXT("Rocket %d's sparks start at its death, higher than the earlier rockets'"), rocket),
                FMath::Abs(first.X - (0.5f * rocket - 1.75f)) < 1e-4f && first.Y > previousY && FMath::Abs(first.Y - 2.0f * (0.3f + 0.05f * rocket)) < 0.05f))
            return false;
        previousY = first.Y;
    }
    return true;
}
#endif
