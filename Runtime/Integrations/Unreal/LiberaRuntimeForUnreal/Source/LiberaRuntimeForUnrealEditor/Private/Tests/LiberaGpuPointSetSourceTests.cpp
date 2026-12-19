#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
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
#include "liberafx/LbGpuPointSetSource.h"

#include <vector>

// GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md) on a real RHI.
// gpu-point-set-source.lfxp: GPU "Swarm" (capacity 64, 16 still particles at (0.25 i - 2, 1, 0)) publishes the Point Set
// "Swarm Points" (its particles) and "Swarm Lines" (a publish-only Chain topology through them); GPU "Copy" moves its
// particle i onto point i of Swarm Points + (0, 0, 1) on the GPU; CPU "Echo" spawns on Swarm Points through the readback.
// Checks: (a) each GPU snapshot region equals Core's reference publisher (liberafx::gpu_point_set::publishParticles /
// publishTopology) over the same read-back buffers, word for word (floats within 1e-5); (b) Copy's particles sit on the
// Swarm points + (0, 0, 1); (c) the readback hands Swarm Points to Core within a few frames and Swarm Lines (no CPU
// reader) is never read back. Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPointSetSourceTest, "Libera.Runtime.GpuPointSetSource",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Integer words of a region: the header (but word 2, the total length) and the primitive corners; the rest are floats.
bool IntegerWord(uint32 word, uint32 points, uint32 primitives)
{
    const auto corners = liberafx::gpu_point_set::kLbRegionHeaderWords + liberafx::gpu_point_set::kLbPointWords * points;
    return (word < liberafx::gpu_point_set::kLbRegionHeaderWords && word != 2) || (word >= corners && word < corners + 3 * primitives);
}

int32 CompareRegion(const TArray<uint32>& gpu, const std::vector<std::uint32_t>& reference, uint32 points, uint32 primitives,
    FString& first)
{
    if (gpu.Num() != int32(reference.size()))
    {
        first = FString::Printf(TEXT("size %d vs %d"), gpu.Num(), int32(reference.size()));
        return FMath::Max(1, gpu.Num());
    }
    auto mismatches = 0;
    for (auto word = 0; word < gpu.Num(); ++word)
    {
        const auto a = gpu[word];
        const auto b = reference[word];
        if (a == b) continue;
        auto same = false;
        if (!IntegerWord(uint32(word), points, primitives))
        {
            const auto x = FMath::Abs(*reinterpret_cast<const float*>(&a));
            const auto y = FMath::Abs(*reinterpret_cast<const float*>(&b));
            const auto fa = *reinterpret_cast<const float*>(&a);
            const auto fb = *reinterpret_cast<const float*>(&b);
            same = FMath::IsFinite(fa) && FMath::IsFinite(fb) && FMath::Abs(fa - fb) <= 1e-5f * FMath::Max(1.0f, FMath::Max(x, y));
        }
        if (same) continue;
        if (mismatches++ == 0) first = FString::Printf(TEXT("word %d: GPU 0x%08x, reference 0x%08x"), word, a, b);
    }
    return mismatches;
}
}

bool FLiberaGpuPointSetSourceTest::RunTest(const FString &)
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
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-point-set-source.lfxp")))))
    {
        return false;
    }
    // Root GPU particles need a manually ended root, as in the GPU fixture test.
    bytes[28] = 0;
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
        world->DestroyWorld(false);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre: effect space is world space.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->PrewarmEffect();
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
    // Swarm publishes two Point Sets; Copy (16 slots) publishes none.
    ULiberaGpuEffectRuntime *swarm = nullptr, *copy = nullptr;
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
        {
            auto *runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (!runtime || !runtime->HasRuntimeState()) continue;
            if (runtime->GetPointSetPublishCount() == 2) swarm = runtime;
            else if (runtime->GetPointSetPublishCount() == 0 && runtime->GetParticleCapacity() == 16) copy = runtime;
        }
    }
    if (!TestNotNull(TEXT("Swarm runtime (two publishes)"), swarm) || !TestNotNull(TEXT("Copy runtime"), copy))
    {
        return false;
    }
    auto pointsIndex = -1, linesIndex = -1;
    for (auto index = 0; index < 2; ++index)
    {
        (swarm->GetPointSetPublish(index)->Topology < 0 ? pointsIndex : linesIndex) = index;
    }
    if (!TestTrue(TEXT("One particle publish and one topology publish"), pointsIndex >= 0 && linesIndex >= 0))
    {
        return false;
    }
    auto firstHandOff = -1;
    constexpr auto frames = 10;
    for (auto frame = 1; frame <= frames; ++frame)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        // Let the frame's GPU work finish, as a real 1/60 s frame would. UE 5.9 completes readback fences
        // asynchronously, so a tight loop of FlushRenderingCommands alone sees them several frames late.
        ENQUEUE_RENDER_COMMAND(LiberaGpuPointSetSourceFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
        LiberaTestFrame::End();
        if (firstHandOff < 0 && swarm->GetPointSetHandOffs(pointsIndex) > 0) firstHandOff = frame;
    }
    if (!TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty()))
    {
        return false;
    }

    // (a) The GPU snapshot against Core's reference over the same buffers.
    {
        const auto &desc = *swarm->GetPointSetPublish(pointsIndex);
        TArray<uint32> region, segments, counters;
        TArray<uint8> particles;
        TArray<FVector4f> points;
        FString report;
        if (!TestTrue(TEXT("Swarm Points snapshot readback"), swarm->ReadPointSetPublishForTest(pointsIndex, region, particles, points, segments, counters, report)))
        {
            AddInfo(report);
            return false;
        }
        std::vector<std::uint32_t> reference;
        liberafx::gpu_point_set::publishParticles(reinterpret_cast<const liberafx::gpu_point_set::Particle *>(particles.GetData()),
                                                  desc.Slots, desc.Points, reference);
        FString first;
        const auto mismatches = CompareRegion(region, reference, desc.Points, desc.Primitives, first);
        AddInfo(FString::Printf(TEXT("Swarm Points: %u points written, %d mismatching words %s"), region.IsEmpty() ? 0u : region[0], mismatches, *first));
        TestEqual(TEXT("Swarm Points: 16 points"), region.IsEmpty() ? 0u : region[0], 16u);
        TestEqual(TEXT("Swarm Points region = Core's publishParticles over the read-back particles"), mismatches, 0);
    }
    {
        const auto &desc = *swarm->GetPointSetPublish(linesIndex);
        TArray<uint32> region, segments, counters;
        TArray<uint8> particles;
        TArray<FVector4f> points;
        FString report;
        if (!TestTrue(TEXT("Swarm Lines snapshot readback"), swarm->ReadPointSetPublishForTest(linesIndex, region, particles, points, segments, counters, report)))
        {
            AddInfo(report);
            return false;
        }
        std::vector<std::uint32_t> reference;
        liberafx::gpu_point_set::publishTopology(reinterpret_cast<const liberafx::gpu_point_set::TopologyPoint *>(points.GetData()),
                                                 counters[0], segments.GetData(), counters[1], desc.Slots, desc.Points, desc.Primitives, reference);
        FString first;
        const auto mismatches = CompareRegion(region, reference, desc.Points, desc.Primitives, first);
        AddInfo(FString::Printf(TEXT("Swarm Lines: built %u points, %u segments; region %u points, %u lines; %d mismatching words %s"),
                                counters[0], counters[1], region[0], region[1], mismatches, *first));
        TestEqual(TEXT("Swarm Lines: the chain's 16 points"), region[0], 16u);
        TestEqual(TEXT("Swarm Lines: 15 segments"), region[1], 15u);
        TestEqual(TEXT("Swarm Lines region = Core's publishTopology over the read-back topology"), mismatches, 0);
    }

    // (b) Copy's particle i sits on point i of Swarm Points (the live Swarm particles in slot order) + (0, 0, 1).
    {
        TArray<uint8> swarmParticles, copyParticles;
        FString report;
        if (!TestTrue(TEXT("Swarm particles"), swarm->ReadParticlesForTest(64, swarmParticles, report)) ||
            !TestTrue(TEXT("Copy particles"), copy->ReadParticlesForTest(16, copyParticles, report)))
        {
            AddInfo(report);
            return false;
        }
        TArray<FVector3f> swarmPoints;
        for (auto slot = 0; slot < 64; ++slot)
        {
            uint32 alive = 0;
            FMemory::Memcpy(&alive, swarmParticles.GetData() + slot * 80 + 68, 4);
            const auto *p = reinterpret_cast<const float *>(swarmParticles.GetData() + slot * 80);
            if (alive) swarmPoints.Add(FVector3f(p[0], p[1], p[2]));
        }
        TestEqual(TEXT("Swarm has 16 live particles"), swarmPoints.Num(), 16);
        auto placed = 0;
        for (auto slot = 0; slot < 16 && slot < swarmPoints.Num(); ++slot)
        {
            const auto *p = reinterpret_cast<const float *>(copyParticles.GetData() + slot * 80);
            const auto at = FVector3f(p[0], p[1], p[2]);
            const auto expected = swarmPoints[slot] + FVector3f(0, 0, 1);
            if (FVector3f::Distance(at, expected) < 1e-4f) ++placed;
            else if (placed == slot) AddInfo(FString::Printf(TEXT("Copy %d at %s, expected %s"), slot, *at.ToString(), *expected.ToString()));
        }
        TestEqual(TEXT("Copy's particles sit on the Swarm points + (0, 0, 1)"), placed, 16);
    }

    // (c) Readback only for the set a CPU reader reads.
    AddInfo(FString::Printf(TEXT("Swarm Points: first hand-off at frame %d, %d hand-offs, %d readbacks; Swarm Lines: %d readbacks"),
                            firstHandOff, swarm->GetPointSetHandOffs(pointsIndex), swarm->GetPointSetReadbacksQueued(pointsIndex),
                            swarm->GetPointSetReadbacksQueued(linesIndex)));
    TestTrue(TEXT("Core accepted a read-back Swarm Points region within 6 frames"), firstHandOff > 0 && firstHandOff <= 6);
    TestEqual(TEXT("Swarm Lines (no CPU reader) is never read back"), swarm->GetPointSetReadbacksQueued(linesIndex), 0);
    TestEqual(TEXT("Swarm Lines is never handed over"), swarm->GetPointSetHandOffs(linesIndex), 0);
    return true;
}
#endif
