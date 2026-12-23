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

#include <vector>

// GPU Collide Hit → Emit Event (#175, docs/design/event-points.md §6) on a real RHI, as Godot's gpu_collide_splash_smoke
// and Unity's LiberaGpuCollideSplashVerification: the test graph CollideFixtures.GpuSplash's GPU "Drops" (60 a second from 3 m over a
// 4 m square) hit the ground plane; collideShape("plane:hit") fires emitEvent and ends the drop; "Drop hits" holds those
// Emit Events and the CPU "Splash" spawns at them through the readback. Checks, every 1/60 s frame for 150 frames: the
// snapshot equals Core's publishParticles (Emit Event kind) over the read-back Events copies; every hit lies in the square
// just above the ground (0 <= y <= 0.15, the drop at the start of its landing step); hits happen; Drop hits is handed to
// the CPU and Splash spawns. Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuCollideSplashTest, "Libera.Runtime.GpuCollideSplash",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Whether a column word (Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4, each `capacity` points long) belongs to
// one of the first `written` points: readers stop at the count, and the region keeps older rows past it.
bool UsedSplashWord(uint32 word, uint32 capacity, uint32 written)
{
    const auto at = word - liberafx::gpu_point_set::kLbRegionHeaderWords;
    auto start = 0u;
    for (const auto width : {3u, 3u, 4u, 2u, 2u, 4u})
    {
        if (at < start + width * capacity) return (at - start) / width < written;
        start += width * capacity;
    }
    return false;
}

int32 CompareSplashRegion(const TArray<uint32>& gpu, const std::vector<std::uint32_t>& reference, uint32 capacity, FString& first)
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
        if (!header && !UsedSplashWord(uint32(word), capacity, gpu[0])) continue;
        const auto fa = *reinterpret_cast<const float*>(&a);
        const auto fb = *reinterpret_cast<const float*>(&b);
        if (!header && FMath::IsFinite(fa) && FMath::IsFinite(fb) && FMath::Abs(fa - fb) <= 1e-5f * FMath::Max(1.0f, FMath::Abs(fb)))
            continue;
        if (mismatches++ == 0) first = FString::Printf(TEXT("word %d: GPU 0x%08x, reference 0x%08x"), word, a, b);
    }
    return mismatches;
}
}

bool FLiberaGpuCollideSplashTest::RunTest(const FString &)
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
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-collide-splash.lfxp")))))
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
    ULiberaGpuEffectRuntime *drops = nullptr;
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && runtime->GetPointSetPublishCount() == 1)
                drops = runtime;
    }
    if (!TestNotNull(TEXT("Drops runtime (one publish)"), drops) || !TestEqual(TEXT("Drop hits is Emit Event"), drops->GetPointSetPublish(0)->Events, 2u))
    {
        return false;
    }
    FString splashText;
    FGuid splash;
    for (const auto &line : [&] { TArray<FString> lines; FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("gpu-collide-splash.nodes.txt"))); return lines; }())
    {
        if (line.StartsWith(TEXT("Splash "))) FGuid::Parse(line.RightChop(7).TrimStartAndEnd(), splash);
    }
    if (!TestTrue(TEXT("gpu-collide-splash.nodes.txt names Splash"), splash.IsValid()))
    {
        return false;
    }
    auto hits = 0u;
    auto highest = 0.0f;
    for (auto frame = 1; frame <= 150; ++frame)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        ENQUEUE_RENDER_COMMAND(LiberaGpuCollideSplashFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
        LiberaTestFrame::End();
        const auto &desc = *drops->GetPointSetPublish(0);
        TArray<uint32> region, segments, counters;
        TArray<uint8> copies;
        TArray<FVector4f> points;
        FString report;
        if (!TestTrue(TEXT("Drop hits snapshot readback"), drops->ReadPointSetPublishForTest(0, region, copies, points, segments, counters, report)))
        {
            AddInfo(report);
            return false;
        }
        std::vector<std::uint32_t> reference;
        liberafx::gpu_point_set::publishParticles(reinterpret_cast<const liberafx::gpu_point_set::Particle *>(copies.GetData()),
                                                  desc.Slots, desc.Points, reference, desc.Events);
        FString first;
        if (!TestEqual(FString::Printf(TEXT("Frame %d: Drop hits = Core's publishParticles %s"), frame, *first),
                CompareSplashRegion(region, reference, desc.Points, first), 0))
        {
            AddInfo(first);
            return false;
        }
        for (auto point = 0u; point < region[0]; ++point)
        {
            const auto at = FVector3f(*reinterpret_cast<const float*>(&region[8 + point * 3]),
                *reinterpret_cast<const float*>(&region[9 + point * 3]), *reinterpret_cast<const float*>(&region[10 + point * 3]));
            if (!TestTrue(FString::Printf(TEXT("Hit %u of frame %d lands in the square just above the ground: %s"), point, frame, *at.ToString()),
                    at.Y >= 0 && at.Y <= 0.15f && FMath::Abs(at.X) <= 2 && FMath::Abs(at.Z) <= 2))
            {
                return false;
            }
            highest = FMath::Max(highest, at.Y);
        }
        hits += region[0];
    }
    uint32 splashes = 0;
    const auto counted = effect->ReadCpuParticleCount(splash, splashes);
    AddInfo(FString::Printf(TEXT("Hits %u, highest %.3f m; Drop hits hand-offs %d; Splash %u CPU particles"), hits, highest,
        drops->GetPointSetHandOffs(0), splashes));
    TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    TestTrue(TEXT("Drops hit the ground and fire Emit Event"), hits > 0);
    TestTrue(TEXT("Drop hits reaches the CPU"), drops->GetPointSetHandOffs(0) > 0);
    TestTrue(TEXT("CPU Splash spawns at the hits"), counted == ELiberaRuntimeResult::Ok && splashes > 0);
    return true;
}
#endif
