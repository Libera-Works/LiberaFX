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
#include "Transport/LiberaQualityContext.h"
#include "UObject/UObjectHash.h"

// Spray of a Fluid 3D's water (#399, docs/design/fluid-spray.md) on a real RHI, same expectations as Godot's fluid_spray_smoke and
// Unity's LiberaFluidSprayVerification. fluid-spray.lfxp pours water into a pool in a box of 2 m; the points that its surface
// throws spawn two GPU "Drops" each, which keep the place and the velocity of their birth. fluid-spray-still.lfxp is the same pool
// without the source: no point, from the first frame on. fluid-spray-full.lfxp has room for one drop: the statistics
// count the others. The water of fluid-spray-stop.lfxp is off on Low: it throws nothing then. Fixtures: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluidSprayTest, "Libera.Runtime.FluidSpray",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluidSprayTest::RunTest(const FString&)
{
    constexpr auto room = 8192, perPoint = 2, frames = 150; // 2.5 s; the jet meets the pool after about 35 frames
    constexpr auto fromSpeed = 1.25f;
    // The jet leaves its source at 1.6 m and meets the pool, 0.6 m deep, around the box's middle.
    constexpr auto highest = 0.85f, widest = 0.4f;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU particles need a real RHI."));
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).RequiresHitProxies(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };

    struct FDrops
    {
        TArray<uint32> State; // SpawnState (LbGpuEventSpawn.h): 3 births, 4 takes, 5 dropped, 8 points
        TArray<TPair<FVector3f, FVector3f>> Alive; // place, velocity
        int64 Counted = -1; // the statistics' gpuEventSpawns
    };
    struct FPart { int32 Tier, Frames; };
    // `thrown` gets the points so far after each part.
    const auto playParts = [&](ULiberaGpuEffectRuntime& drops, const auto& step, const TArray<FPart>& parts, TArray<uint32>* thrown)
    {
        for (const auto& part : parts)
        {
            SetLiberaQualityTier(part.Tier);
            for (auto frame = 0; frame < part.Frames; ++frame) step();
            FString report;
            TArray<uint32> state;
            if (!drops.ReadSpawnStateForTest(state, report)) return false;
            thrown->Add(state[8]);
        }
        return true;
    };
    const auto play = [&](const TCHAR* name, int32 capacity, FDrops& out, const TArray<FPart>& parts = {}, TArray<uint32>* thrown = nullptr)
    {
        TArray<uint8> bytes;
        if (!TestTrue(FString::Printf(TEXT("Read %s"), name),
                FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return false;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectAxes = FIntVector(1, 2, 3); // effect space = world space
        effect->HostUnitsPerMetre = 1;
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocation(FVector(1, -5, 1));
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
            actor->Destroy();
        };
        const auto step = [&]
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::EndAndWaitForGpu();
        };
        for (auto frame = 0; frame < (thrown ? 0 : frames); ++frame) step();
        if (!TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty())) return false;
        auto statistics = FLiberaEffectStatistics{};
        if (!TestTrue(TEXT("Statistics"), effect->GetStatistics(statistics))) return false;
        if (const auto* counter = statistics.Counters.FindByPredicate([](const auto& item) { return item.Id == TEXT("gpuEventSpawns"); }))
            out.Counted = counter->Value;
        ULiberaGpuEffectRuntime* drops = nullptr;
        TArray<UObject*> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
                runtime && runtime->HasRuntimeState() && !runtime->IsFluid3D() && runtime->GetParticleCapacity() == capacity) drops = runtime;
        FString report;
        TArray<uint8> particles;
        if (!TestNotNull(TEXT("Drops runtime"), drops) ||
            !TestTrue(TEXT("Parts"), playParts(*drops, step, parts, thrown)) || !TestTrue(TEXT("SpawnState readback"), drops->ReadSpawnStateForTest(out.State, report)) ||
            !TestTrue(TEXT("Drops readback"), drops->ReadParticlesForTest(capacity, particles, report)))
        {
            AddInfo(report);
            return false;
        }
        for (auto slot = 0; slot < capacity; ++slot)
        {
            const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), slot);
            if (particle.alive)
                out.Alive.Emplace(FVector3f(particle.position[0], particle.position[1], particle.position[2]),
                    FVector3f(particle.velocity[0], particle.velocity[1], particle.velocity[2]));
        }
        AddInfo(FString::Printf(TEXT("%s: points %u, births %u, takes %u, dropped %u, alive %d, counted %lld"), name,
            out.State[8], out.State[3], out.State[4], out.State[5], out.Alive.Num(), out.Counted));
        return true;
    };

    auto still = FDrops{}, pour = FDrops{}, full = FDrops{};
    if (!play(TEXT("fluid-spray-still"), room, still) || !play(TEXT("fluid-spray"), room, pour) || !play(TEXT("fluid-spray-full"), 1, full)) return false;
    const auto previousTier = GetLiberaQualityTier();
    ON_SCOPE_EXIT { SetLiberaQualityTier(previousTier); };
    auto stop = FDrops{};
    auto thrown = TArray<uint32>{};
    SetLiberaQualityTier(2);
    if (!play(TEXT("fluid-spray-stop"), room, stop, {{2, 90}, {0, 30}, {2, 90}}, &thrown)) return false;
    AddInfo(FString::Printf(TEXT("Points while on, off and on again: %u, %u, %u"), thrown[0], thrown[1], thrown[2]));
    TestTrue(TEXT("Water that is off throws no spray"), thrown[0] > 20 && thrown[1] == thrown[0] && thrown[2] > thrown[1]);
    TestTrue(TEXT("With room for all, the statistics count nothing"), still.Counted == 0 && pour.Counted == 0);
    TestTrue(TEXT("The statistics count the drops that had no room"),
        full.State[5] > 20 && full.Counted > 0 && full.Counted <= int64(full.State[5]));
    TestTrue(TEXT("Still water throws nothing"), still.State[4] > 0 && still.State[8] == 0 && still.Alive.IsEmpty());
    TestTrue(TEXT("Every point spawns two drops, none dropped"),
        pour.State[8] > 20 && pour.State[3] == pour.State[8] * perPoint && pour.State[5] == 0);
    TestEqual(TEXT("Every drop lives"), pour.Alive.Num(), int32(pour.State[3]));
    auto outside = 0, slow = 0, elsewhere = 0, down = 0;
    auto places = TSet<FVector3f>{};
    for (const auto& [at, velocity] : pour.Alive)
    {
        places.Add(at);
        if (at.GetMin() < -1e-4f || at.GetMax() > 2 + 1e-4f) ++outside;
        if (velocity.Length() < fromSpeed) ++slow;
        if (at.Y > highest || FVector2f(at.X - 1, at.Z - 1).Length() > widest) ++elsewhere;
        if (velocity.Y <= 0) ++down;
    }
    TestEqual(TEXT("Drops that start outside the box"), outside, 0);
    TestEqual(TEXT("Drops slower than From speed"), slow, 0);
    TestEqual(TEXT("Drops that start away from where the jet hits the pool"), elsewhere, 0);
    TestEqual(TEXT("Drops that are not thrown up"), down, 0);
    TestEqual(TEXT("Places of the points"), places.Num(), int32(pour.State[8]));
    return !HasAnyErrors();
}
#endif
