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
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

#include <vector>

// GPU Event Points (#175, docs/design/event-points.md §6) on a real RHI, as Godot's gpu_event_points_smoke and Unity's
// LiberaGpuEventPointsVerification. gpu-event-points.lfxp: GPU "Sparks" (capacity 64, 16 still sparks at
// (0.25 i - 2, 1, 0)) fire Emit Event once older than 0.1 s and die at 0.2 + 0.01 i s; "Spark deaths" (deaths) and
// "Spark emits" (Emit Event) are their Event Points; GPU "Copy" moves particle i onto the i-th death + (0, 1, 0); CPU
// "Echo" spawns on the read-back deaths. Checks, every 1/60 s frame: each snapshot region equals Core's
// publishParticles with the kinds over the read-back Events copies (the header exactly, the written points' words within
// 1e-5); every spark dies exactly once at its own position; Emit Event copies appear; Copy ends on a death + (0, 1, 0);
// only Spark deaths is read back. #193 broken links: GPU "Pairs" snaps the links of its four pairs at 0.25 s. "Snapped
// links" holds each link once: the middle (0.25, 0, 0.5 k), stretch 4, PointA 2 k + 1, PointB 2 k + 2; GPU "Link copy"
// puts particle k at (PointA, PointB, stretch) of link k, CPU "Link echo" reads them back. Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuEventPointsTest, "Libera.Runtime.GpuEventPoints",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Whether a column word (Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4, then PointA 4 and PointB 4 of broken
// links, each `capacity` points long) belongs to
// one of the first `written` points: readers stop at the count, and the region keeps older rows past it.
bool UsedEventWord(uint32 word, uint32 capacity, uint32 written)
{
    const auto at = word - liberafx::gpu_point_set::kLbRegionHeaderWords;
    auto start = 0u;
    for (const auto width : {3u, 3u, 4u, 2u, 2u, 4u, 4u, 4u})
    {
        if (at < start + width * capacity) return (at - start) / width < written;
        start += width * capacity;
    }
    return false;
}

int32 CompareEventRegion(const TArray<uint32>& gpu, const std::vector<std::uint32_t>& reference, uint32 capacity, FString& first)
{
    if (gpu.Num() != int32(reference.size()) || gpu.IsEmpty())
    {
        first = FString::Printf(TEXT("size %d vs %d"), gpu.Num(), int32(reference.size()));
        return 1;
    }
    auto mismatches = 0;
    for (auto word = 0; word < gpu.Num(); ++word)
    {
        const auto a = gpu[word];
        const auto b = reference[word];
        if (a == b) continue;
        const auto header = uint32(word) < liberafx::gpu_point_set::kLbRegionHeaderWords;
        if (!header && !UsedEventWord(uint32(word), capacity, gpu[0])) continue;
        const auto fa = *reinterpret_cast<const float*>(&a);
        const auto fb = *reinterpret_cast<const float*>(&b);
        if (!header && FMath::IsFinite(fa) && FMath::IsFinite(fb) && FMath::Abs(fa - fb) <= 1e-5f * FMath::Max(1.0f, FMath::Abs(fb)))
            continue;
        if (mismatches++ == 0) first = FString::Printf(TEXT("word %d: GPU 0x%08x, reference 0x%08x"), word, a, b);
    }
    return mismatches;
}
}

bool FLiberaGpuEventPointsTest::RunTest(const FString &)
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
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-event-points.lfxp")))))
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
        world->DestroyWorld(false);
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
    ULiberaGpuEffectRuntime *sparks = nullptr, *copy = nullptr, *pairs = nullptr, *linkCopy = nullptr;
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
        {
            auto *runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (!runtime || !runtime->HasRuntimeState()) continue;
            if (runtime->GetPointSetPublishCount() == 3) sparks = runtime;
            else if (runtime->GetPointSetPublishCount() == 0 && runtime->GetParticleCapacity() == 16) copy = runtime;
            else if (runtime->GetPointSetPublishCount() == 1 && runtime->GetParticleCapacity() == 8) pairs = runtime;
            else if (runtime->GetPointSetPublishCount() == 0 && runtime->GetParticleCapacity() == 4) linkCopy = runtime;
        }
    }
    if (!TestNotNull(TEXT("Sparks runtime (three publishes)"), sparks) || !TestNotNull(TEXT("Copy runtime"), copy) ||
        !TestNotNull(TEXT("Pairs runtime (one publish)"), pairs) || !TestNotNull(TEXT("Link copy runtime"), linkCopy))
    {
        return false;
    }
    auto deathsIndex = -1, emitsIndex = -1, glitterIndex = -1;
    for (auto index = 0; index < 3; ++index)
    {
        const auto events = sparks->GetPointSetPublish(index)->Events;
        if (liberafx::gpu_point_set::eventKinds(events) == 1) deathsIndex = index;
        else if ((events >> liberafx::gpu_point_set::kLbPublishNames & 255u) != 0) glitterIndex = index;
        else emitsIndex = index;
    }
    if (!TestTrue(TEXT("One deaths and two Emit Event publishes"), deathsIndex >= 0 && emitsIndex >= 0 && glitterIndex >= 0))
    {
        return false;
    }
    constexpr auto sparkCount = 16;
    if (!TestEqual(TEXT("Pairs publishes its broken links"), pairs->GetPointSetPublish(0)->Events, liberafx::gpu_point_set::kLbEventLinks))
    {
        return false;
    }
    TMap<int32, int32> died, snapped, glittered;
    auto emitted = 0u;
    for (auto frame = 1; frame <= 90; ++frame)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        ENQUEUE_RENDER_COMMAND(LiberaGpuEventPointsFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
        LiberaTestFrame::End();
        for (const auto index : {deathsIndex, emitsIndex, glitterIndex})
        {
            const auto &desc = *sparks->GetPointSetPublish(index);
            TArray<uint32> region, segments, counters;
            TArray<uint8> copies;
            TArray<FVector4f> points;
            FString report;
            if (!TestTrue(TEXT("Event Points snapshot readback"), sparks->ReadPointSetPublishForTest(index, region, copies, points, segments, counters, report)))
            {
                AddInfo(report);
                return false;
            }
            std::vector<std::uint32_t> reference;
            liberafx::gpu_point_set::publishParticles(reinterpret_cast<const liberafx::gpu_point_set::Particle *>(copies.GetData()),
                                                      desc.Slots, desc.Points, reference, desc.Events);
            FString first;
            const auto mismatches = CompareEventRegion(region, reference, desc.Points, first);
            if (!TestEqual(FString::Printf(TEXT("Frame %d events %u: region = Core's publishParticles %s"), frame, desc.Events, *first), mismatches, 0))
            {
                return false;
            }
            if (index == emitsIndex)
            {
                emitted += region[0];
                continue;
            }
            if (index == glitterIndex) // #347: only the sparks of an even index fire Glitter; the Velocity follows the 18 words a point
            {
                for (auto point = 0u; point < region[0]; ++point)
                {
                    const auto value = [&](uint32 word) { return *reinterpret_cast<const float*>(&region[8 + word]); };
                    const auto fired = FMath::RoundToInt((value(point * 3) + 2.0f) / 0.25f);
                    const auto lane = 18 * desc.Points + point * 4;
                    const auto velocity = FVector3f(value(lane), value(lane + 1), value(lane + 2));
                    if (!TestTrue(FString::Printf(TEXT("Glitter %u of frame %d: spark %d, Velocity %g"), point, frame, fired, velocity.Z),
                            fired % 2 == 0 && (velocity - FVector3f(0, 0, 0.00001f * (fired + 1))).Length() < 1e-7f))
                    {
                        return false;
                    }
                    glittered.FindOrAdd(fired) += 1;
                }
                continue;
            }
            for (auto point = 0u; point < region[0]; ++point)
            {
                const auto at = FVector3f(*reinterpret_cast<const float*>(&region[8 + point * 3]),
                    *reinterpret_cast<const float*>(&region[9 + point * 3]), *reinterpret_cast<const float*>(&region[10 + point * 3]));
                const auto spark = FMath::RoundToInt((at.X + 2.0f) / 0.25f);
                if (!TestTrue(FString::Printf(TEXT("Death %u of frame %d is a spark: %s"), point, frame, *at.ToString()),
                        spark >= 0 && spark < sparkCount && (at - FVector3f(0.25f * spark - 2.0f, 1, 0)).Length() < 1e-4f))
                {
                    return false;
                }
                died.FindOrAdd(spark) += 1;
            }
        }
        const auto &desc = *pairs->GetPointSetPublish(0);
        TArray<uint32> region, segments, counters;
        TArray<uint8> copies;
        TArray<FVector4f> points;
        FString report, first;
        if (!TestTrue(TEXT("Broken links snapshot readback"), pairs->ReadPointSetPublishForTest(0, region, copies, points, segments, counters, report)))
        {
            AddInfo(report);
            return false;
        }
        std::vector<std::uint32_t> reference;
        liberafx::gpu_point_set::publishParticles(reinterpret_cast<const liberafx::gpu_point_set::Particle *>(copies.GetData()),
                                                  desc.Slots, desc.Points, reference, desc.Events);
        const auto mismatches = CompareEventRegion(region, reference, desc.Points, first);
        if (!TestEqual(FString::Printf(TEXT("Frame %d broken links: region = Core's publishParticles %s"), frame, *first), mismatches, 0))
        {
            return false;
        }
        const auto value = [&](uint32 column, uint32 index) { return *reinterpret_cast<const float *>(&region[8 + column * desc.Points + index]); };
        for (auto link = 0u; link < region[0]; ++link)
        {
            const auto at = FVector3f(value(0, link * 3), value(0, link * 3 + 1), value(0, link * 3 + 2));
            const auto pair = FMath::RoundToInt(at.Z / 0.5f);
            const auto stretch = value(10, link * 2), rest = value(12, link * 2), a = value(18, link * 4), b = value(22, link * 4);
            if (!TestTrue(FString::Printf(TEXT("Link %u of frame %d: %s, stretch %f, rest %f, ends %f and %f"), link, frame, *at.ToString(), stretch, rest, a, b),
                    pair >= 0 && pair < 4 && (at - FVector3f(0.25f, 0, 0.5f * pair)).Length() < 1e-3f && FMath::Abs(stretch - 4) < 1e-2f &&
                        FMath::Abs(rest - 0.1f) < 1e-4f && a == 2 * pair + 1 && b == 2 * pair + 2))
            {
                return false;
            }
            snapped.FindOrAdd(pair) += 1;
        }
    }
    if (!TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty()))
    {
        return false;
    }
    auto once = died.Num() == sparkCount;
    for (const auto &pair : died) once = once && pair.Value == 1;
    AddInfo(FString::Printf(TEXT("Deaths seen for %d sparks, Emit Event points seen %u; deaths hand-offs %d, emits readbacks %d"),
        died.Num(), emitted, sparks->GetPointSetHandOffs(deathsIndex), sparks->GetPointSetReadbacksQueued(emitsIndex)));
    TestTrue(TEXT("Every spark dies exactly once"), once);
    TestTrue(TEXT("Emit Event points appear"), emitted >= uint32(sparkCount));
    TestEqual(TEXT("Sparks that fire Glitter"), glittered.Num(), sparkCount / 2);
    TArray<uint8> copyParticles;
    FString report;
    if (!TestTrue(TEXT("Copy particles"), copy->ReadParticlesForTest(16, copyParticles, report)))
    {
        AddInfo(report);
        return false;
    }
    const auto *first = reinterpret_cast<const float *>(copyParticles.GetData());
    const auto at = FVector3f(first[0], first[1], first[2]);
    const auto spark = FMath::RoundToInt((at.X + 2.0f) / 0.25f);
    TestTrue(FString::Printf(TEXT("Copy particle 0 sits on a death + (0, 1, 0): %s"), *at.ToString()),
        (at - FVector3f(0.25f * spark - 2.0f, 2, 0)).Length() < 1e-4f);
    TestTrue(TEXT("Spark deaths (Echo reads it on the CPU) is handed over"), sparks->GetPointSetHandOffs(deathsIndex) > 0);
    auto snappedOnce = snapped.Num() == 4;
    for (const auto &pair : snapped) snappedOnce = snappedOnce && pair.Value == 1;
    TestTrue(FString::Printf(TEXT("Every link breaks exactly once (%d seen)"), snapped.Num()), snappedOnce);
    TestTrue(TEXT("The broken links (Link echo reads them on the CPU) are handed over"), pairs->GetPointSetHandOffs(0) > 0);
    TArray<uint8> linkParticles;
    if (!TestTrue(TEXT("Link copy particles"), linkCopy->ReadParticlesForTest(4, linkParticles, report)))
    {
        AddInfo(report);
        return false;
    }
    for (auto pair = 0; pair < 4; ++pair)
    {
        const auto values = liberafx::gpu::readGpuParticle(linkParticles.GetData(), pair);
        const auto ends = FVector3f(values.position[0], values.position[1], values.position[2]);
        TestTrue(FString::Printf(TEXT("Link copy %d reads PointA, PointB and the stretch: %s"), pair, *ends.ToString()),
            (ends - FVector3f(2 * pair + 1, 2 * pair + 2, 4)).Length() < 1e-2f);
    }
    TestEqual(TEXT("Spark emits (no CPU reader) is never read back"), sparks->GetPointSetReadbacksQueued(emitsIndex), 0);
    return true;
}
#endif
