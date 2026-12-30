#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
// #278 (docs/design/gpu-children.md §8): the shared GPU particle pools. Many placed effects of one package
// (gpu-children-small.lfxp: 256 particles a child; gpu-children.lfxp: 4,096) each start 1 / 4 / 16 children:
// - unbatched: every system keeps buffers of its own and dispatches alone (SetGpuBatching(false));
// - pooled: every batchable system lives in the pool of its program content, across effects; the shared effect world's
//   advance is one batch scope (LiberaSharedEffectWorld.cpp), so a pool steps once per kernel.
// Libera.Runtime.GpuPoolScope.Timings: render graphs, simulation passes, uploads and pools; ms per frame with -LiberaTimings (measure lock only).
// Libera.Runtime.GpuPoolScope.Equal: 16 effects x 4 children hold the same particle bytes both ways.
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "HAL/PlatformTime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Containers/Ticker.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "Engine/Engine.h"

namespace
{
enum class ELbPoolMode : uint8 { Unbatched, Pooled };

const TCHAR* PoolModeName(ELbPoolMode mode)
{
    return mode == ELbPoolMode::Unbatched ? TEXT("unbatched") : TEXT("pooled");
}

// One isolated game world with `effects` placed effects of one package.
struct FLbPoolScopeScene
{
    UWorld* World = nullptr;
    TArray<ULiberaSpawnableComponent*> Effects;
    TArray<AActor*> Actors;
    ELbPoolMode Mode = ELbPoolMode::Pooled;

    bool Create(FAutomationTestBase& test, const TArray<uint8>& bytes, int32 effects, ELbPoolMode mode)
    {
        Mode = mode;
        ULiberaGpuEffectRuntime::SetGpuBatching(mode != ELbPoolMode::Unbatched);
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!test.TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!test.TestNotNull(TEXT("Isolated game world"), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        for (auto index = 0; index < effects; ++index)
        {
            auto* actor = World->SpawnActor<AActor>();
            auto* root = NewObject<USceneComponent>(actor);
            actor->SetRootComponent(root);
            root->RegisterComponent();
            root->SetWorldLocation(FVector(index % 25 * 2000.0, index / 25 * 2000.0, 0));
            auto* camera = NewObject<UCameraComponent>(actor);
            camera->RegisterComponent();
            auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package;
            effect->EffectCameraOverride = camera;
            effect->MemoryBudgetBytesPerTemplate = 64ll * 1024 * 1024; // 16 children of 4,096 particles (the default holds 4 MiB)
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            if (!test.TestEqual(*FString::Printf(TEXT("Play effect %d: %s"), index, *effect->LastError), effect->Play(),
                    ELiberaRuntimeResult::Ok))
                return false;
            Effects.Add(effect);
            Actors.Add(actor);
        }
        return true;
    }
    void Destroy()
    {
        for (auto* effect : Effects) effect->Stop();
        FlushRenderingCommands();
        if (World)
        {
            LiberaTestWorld::Destroy(World);
            GEngine->DestroyWorldContext(World);
        }
        World = nullptr;
        // The next case starts clean: a destroyed world's effects linger until collected, and their render-thread work
        // made every later case slower (A measured after unbatched looked slower than it is).
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        FlushRenderingCommands();
        Effects.Reset();
        Actors.Reset();
        ULiberaGpuEffectRuntime::SetGpuBatching(true);
    }
    // One frame of every effect; the shared effect world's advance (post actor tick) opens the batch scope itself.
    void Frame()
    {
        World->TimeSeconds += 1.0 / 60;
        for (auto* effect : Effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
        for (auto* effect : Effects) effect->UpdateOwnerPresentation();
    }
    bool Fire(FAutomationTestBase& test, int32 from, int32 to)
    {
        for (auto child = from; child < to;)
        {
            for (auto burst = 0; burst < 8 && child < to; ++burst, ++child)
                for (auto* effect : Effects)
                    if (!test.TestEqual(*FString::Printf(TEXT("Fire child %d: %s"), child, *effect->LastError),
                            effect->SendSignalLocation(TEXT("Child"), effect->GetOwner()->GetActorLocation() +
                                FVector(child % 8 * 200.0, child / 8 * 200.0, 0)), ELiberaRuntimeResult::Ok))
                        return false;
            Frame();
            LiberaTestFrame::End();
        }
        return true;
    }
};

void WaitForShaders()
{
    const auto deadline = FPlatformTime::Seconds() + 300;
    while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
    {
        GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
        FPlatformProcess::Sleep(0.01f);
    }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeTimingsTest, "Libera.Runtime.GpuPoolScope.Timings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeTimingsTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU pool scope timings."));
        return true;
    }
    struct FCase { const TCHAR* File; int32 Effects; };
    auto cases = TArray<FCase>{{TEXT("gpu-children.lfxp"), 1}, {TEXT("gpu-children.lfxp"), 16}, {TEXT("gpu-children-small.lfxp"), 1},
        {TEXT("gpu-children-small.lfxp"), 16}, {TEXT("gpu-children-small.lfxp"), 100}, {TEXT("gpu-children-small.lfxp"), 500},
        {TEXT("gpu-children-sparse.lfxp"), 1}};
    // A narrower run: -LiberaPoolScopeEffects=1,100,500 (small fixture), -LiberaPoolScopeChildren=1,
    // -LiberaPoolScopeModes=1,0,1,0 (0 unbatched, 1 pooled; repeats in this order).
    auto modes = TArray<ELbPoolMode>{ELbPoolMode::Unbatched, ELbPoolMode::Pooled};
    auto childCounts = TArray<int32>{1, 4, 16};
    auto option = FString{};
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeEffects="), option, false))
    {
        auto parts = TArray<FString>{};
        option.ParseIntoArray(parts, TEXT(","));
        cases.Reset();
        for (const auto& part : parts) cases.Add({TEXT("gpu-children-small.lfxp"), FCString::Atoi(*part)});
    }
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeChildren="), option))
        childCounts = {FCString::Atoi(*option)};
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeModes="), option, false))
    {
        auto parts = TArray<FString>{};
        option.ParseIntoArray(parts, TEXT(","));
        modes.Reset();
        for (const auto& part : parts) modes.Add(static_cast<ELbPoolMode>(FMath::Clamp(FCString::Atoi(*part), 0, 1)));
    }
    const auto fullTimings = LiberaTestFrame::FullTimings();
    for (const auto& item : cases)
    {
        TArray<uint8> bytes;
        if (!TestTrue(*(FString(TEXT("Read ")) + item.File), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, item.File))))
            return false;
        for (const auto mode : modes)
        {
            auto scene = FLbPoolScopeScene{};
            ON_SCOPE_EXIT { scene.Destroy(); };
            if (!scene.Create(*this, bytes, item.Effects, mode)) return false;
            auto children = 0;
            for (const auto count : childCounts)
            {
                if (!scene.Fire(*this, children, count)) return false;
                children = count;
                WaitForShaders();
                // 8,000 systems that each dispatch alone cost more than a second a frame: this one case plays 30 frames for its
                // counts (the same in every frame) and says that its ms are no steady state. The others go past the 2 s
                // particle life first.
                const auto countsOnly = mode == ELbPoolMode::Unbatched && item.Effects * count >= 8000;
                for (auto frame = 0; frame < (!fullTimings ? 4 : countsOnly ? 20 : 130); ++frame)
                {
                    scene.Frame();
                    LiberaTestFrame::End();
                }
                const auto Frames = !fullTimings ? 4 : countsOnly ? 10 : 60;
                auto game = 0.0, render = 0.0, gpu = 0.0;
                const auto before = LiberaGpuReadDispatchCounts();
                for (auto frame = 0; frame < Frames; ++frame)
                {
                    const auto start = FPlatformTime::Seconds();
                    scene.Frame();
                    const auto ticked = FPlatformTime::Seconds();
                    FlushRenderingCommands();
                    const auto recorded = FPlatformTime::Seconds();
                    ENQUEUE_RENDER_COMMAND(LiberaGpuPoolScopeFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
                    FlushRenderingCommands();
                    const auto done = FPlatformTime::Seconds();
                    game += ticked - start;
                    render += recorded - ticked;
                    gpu += done - recorded;
                    LiberaTestFrame::End(); // not in the times
                }
                const auto after = LiberaGpuReadDispatchCounts();
                uint64 pools = 0, slots = 0, used = 0, poolBytes = 0, usedBytes = 0;
                ULiberaGpuEffectRuntime::ReadGpuPoolTotals(pools, slots, used, poolBytes, usedBytes);
                const auto milliseconds = !fullTimings ? FString(TEXT("not timed")) : FString::Printf(
                    TEXT("ms per frame: game %.3f, render thread %.3f, GPU wait %.3f, total %.3f%s"), game * 1000 / Frames, render * 1000 / Frames,
                    gpu * 1000 / Frames, (game + render + gpu) * 1000 / Frames,
                    countsOnly ? TEXT(" (NOT steady-state ms: 20 + 10 frames, for the counts only)") : TEXT(""));
                AddInfo(FString::Printf(TEXT("pool scope: %s, %d effects x %d children, %s: per frame %.1f render graphs, %.1f simulation passes, ")
                    TEXT("%.1f uploads; shared GPU pools %llu, slots %llu (%llu used), %.3f MiB (%.3f MiB used); %s"), item.File, item.Effects, count,
                    PoolModeName(mode), double(after.Graphs - before.Graphs) / Frames, double(after.Passes - before.Passes) / Frames,
                    double(after.Uploads - before.Uploads) / Frames, pools, slots, used, poolBytes / (1024.0 * 1024.0), usedBytes / (1024.0 * 1024.0), *milliseconds));
                TestTrue(TEXT("The children simulate on the GPU"), after.Passes > before.Passes);
            }
        }
    }
    return !HasAnyErrors();
}

// #274: destroying a world with playing GPU effects releases their GPU particle resources at once, without garbage
// collection (a level unload must not leave the effects' buffers and render work behind until GC runs).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeReleaseTest, "Libera.Runtime.GpuPoolScope.ReleaseOnDestroy",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeReleaseTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU release test."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children-small.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children-small.lfxp")))))
        return false;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FlushRenderingCommands();
    const auto before = LiberaGpuReadDispatchCounts().LiveParticleResources;
    auto scene = FLbPoolScopeScene{};
    if (!scene.Create(*this, bytes, 8, ELbPoolMode::Pooled) || !scene.Fire(*this, 0, 4))
    {
        scene.Destroy();
        return false;
    }
    for (auto frame = 0; frame < 10; ++frame)
    {
        scene.Frame();
        LiberaTestFrame::End();
    }
    const auto playing = LiberaGpuReadDispatchCounts().LiveParticleResources;
    TestTrue(TEXT("The effects hold GPU particle resources while they play"), playing >= before + 32);
    // Half the effects stop (the game's Stop, as EndPlay does); then the world goes away as a level unload does. No
    // garbage collection in between.
    for (auto index = 0; index < 4; ++index) scene.Effects[index]->Stop();
    FlushRenderingCommands();
    const auto stopped = LiberaGpuReadDispatchCounts().LiveParticleResources;
    {
        auto withState = 0, runtimes = 0;
        for (TObjectIterator<ULiberaGpuEffectRuntime> it; it; ++it)
        {
            if (it->GetWorld() != scene.World) continue;
            ++runtimes;
            withState += it->HasRuntimeState() ? 1 : 0;
        }
        AddInfo(FString::Printf(TEXT("after 4 stops: %d GPU runtimes in the world, %d hold a state"), runtimes, withState));
    }
    scene.Effects.Reset();
    scene.World->DestroyWorld(false);   // on purpose: no EndPlay, as LiberaTestWorld::Destroy would send it
    GEngine->DestroyWorldContext(scene.World);
    scene.World = nullptr;
    FlushRenderingCommands();
    const auto after = LiberaGpuReadDispatchCounts().LiveParticleResources;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FlushRenderingCommands();
    const auto collected = LiberaGpuReadDispatchCounts().LiveParticleResources;
    AddInfo(FString::Printf(TEXT("GPU particle resource sets: %llu before, %llu playing, %llu after 4 of 8 effects stop, %llu after ")
        TEXT("the world is destroyed (no GC), %llu after GC"), before, playing, stopped, after, collected));
    TestEqual(TEXT("Stopped effects release their GPU particle resources without garbage collection"), stopped, before + (playing - before) / 2);
    TestEqual(TEXT("A destroyed world's GPU particle resources are released without garbage collection"), after, before);
    scene.Destroy();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeEqualTest, "Libera.Runtime.GpuPoolScope.Equal",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeEqualTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU pool scope comparison."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children.lfxp")))))
        return false;
    // 16 effects x 4 children, 90 frames on: every system's particle buffer, sorted (the systems differ by position).
    uint64 sharedPools = 0, sharedUsed = 0;
    // #296: each system's particles with where they came from (effect, runtime, pool slot), sorted by the particles.
    struct FLbSystemRead
    {
        TArray<uint8> Particles;
        FString Origin;
    };
    const auto run = [&](ELbPoolMode mode, TArray<FLbSystemRead>& particles, uint64& passes) -> bool
    {
        auto scene = FLbPoolScopeScene{};
        ON_SCOPE_EXIT { scene.Destroy(); };
        {
            uint64 pools = 0, slots = 0, used = 0, poolBytes = 0, usedBytes = 0;
            ULiberaGpuEffectRuntime::ReadGpuPoolTotals(pools, slots, used, poolBytes, usedBytes);
            AddInfo(FString::Printf(TEXT("%s, before: %llu pools, %llu slots, %llu used, %llu pool buffers made so far"),
                PoolModeName(mode), pools, slots, used, ULiberaGpuEffectRuntime::ReadGpuPoolAllocations()));
        }
        const auto allocationsBefore = ULiberaGpuEffectRuntime::ReadGpuPoolAllocations();
        const auto started = FPlatformTime::Seconds();
        if (!scene.Create(*this, bytes, 16, mode) || !scene.Fire(*this, 0, 4)) return false;
        const auto before = LiberaGpuReadDispatchCounts();
        for (auto frame = 0; frame < 90; ++frame)
        {
            scene.Frame();
            LiberaTestFrame::End();
        }
        passes = LiberaGpuReadDispatchCounts().Passes - before.Passes;
        AddInfo(FString::Printf(TEXT("%s: %.2f s, %llu pool buffers made during the run"), PoolModeName(mode),
            FPlatformTime::Seconds() - started, ULiberaGpuEffectRuntime::ReadGpuPoolAllocations() - allocationsBefore));
        uint64 slots = 0, poolBytes = 0, usedBytes = 0;
        if (mode == ELbPoolMode::Pooled) ULiberaGpuEffectRuntime::ReadGpuPoolTotals(sharedPools, slots, sharedUsed, poolBytes, usedBytes);
        auto holders = TMap<FIntVector, int32>{};
        for (auto* actor : scene.Actors)
        {
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && !runtime->IsFluid3D())
                {
                    auto& entry = particles.AddDefaulted_GetRef();
                    entry.Origin = FString::Printf(TEXT("effect %d %s, emitter seed %08x"), scene.Actors.IndexOfByKey(actor),
                        *runtime->GetName(), uint32(runtime->EmitterSeed));
                    auto report = FString{};
                    if (!TestTrue(*(TEXT("Read particles: ") + report),
                            runtime->ReadParticlesForTest(runtime->GetParticleCapacity(), entry.Particles, report)))
                        return false;
                    // #296: every pooled system owns a slot of its own.
                    auto place = FIntVector(-1, -1, -1);
                    if (mode == ELbPoolMode::Pooled && runtime->ReadPoolSlotForTest(place) && place.Z >= 0)
                    {
                        auto& count = holders.FindOrAdd(place);
                        if (++count == 2)
                            AddError(FString::Printf(TEXT("Two pooled systems hold pool, chunk, slot %s"), *place.ToString()));
                    }
                    uint32 given = 0, recorded = 0;
                    runtime->ReadStepCountsForTest(given, recorded);
                    // #296: no step is lost between the game thread and the render thread (a racing scope check dropped one).
                    TestEqual(*FString::Printf(TEXT("%s, %s: every step given is recorded"), PoolModeName(mode),
                        *runtime->GetName()), recorded, given);
                    entry.Origin += FString::Printf(TEXT(", pool, chunk, slot %s, steps given %u, recorded %u"), *place.ToString(), given, recorded);
                }
        }
        if (mode == ELbPoolMode::Pooled)
        {
            // The pools these systems hold: the totals also count pools an earlier test emptied (held for 2 s).
            auto held = TSet<int32>{};
            for (const auto& holder : holders) held.Add(holder.Key.X);
            sharedPools = held.Num();
        }
        particles.Sort([](const FLbSystemRead& left, const FLbSystemRead& right)
        {
            const auto& a = left.Particles;
            const auto& b = right.Particles;
            const auto common = FMath::Min(a.Num(), b.Num());
            const auto order = FMemory::Memcmp(a.GetData(), b.GetData(), common);
            return order != 0 ? order < 0 : a.Num() < b.Num();
        });
        return true;
    };
    // #296: -LiberaPoolScopeEqualRepeat=N runs the comparison N times in one session (to reproduce a rare mismatch).
    auto repeat = 1;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeEqualRepeat="), repeat);
    for (auto round = 0; round < FMath::Max(1, repeat); ++round)
    {
    if (repeat > 1) AddInfo(FString::Printf(TEXT("round %d of %d"), round + 1, repeat));
    TArray<FLbSystemRead> results[2];
    uint64 passes[2] = {};
    const ELbPoolMode modes[] = {ELbPoolMode::Unbatched, ELbPoolMode::Pooled};
    for (auto index = 0; index < 2; ++index)
        if (!run(modes[index], results[index], passes[index])) return false;
    AddInfo(FString::Printf(TEXT("16 effects x 4 children, 90 frames: %llu simulation passes unbatched, %llu pooled; %llu shared pools, ")
        TEXT("%llu slots used"), passes[0], passes[1], sharedPools, sharedUsed));
    for (auto index = 0; index < 2; ++index)
        TestEqual(*FString::Printf(TEXT("%s: 64 systems read"), PoolModeName(modes[index])), results[index].Num(), 64);
    TestTrue(TEXT("Pooled takes fewer passes than unbatched"), passes[1] < passes[0]);
    // One pool per program content across the 16 effects: the 64 children share theirs.
    TestTrue(TEXT("The 64 children share pools across the effects"), sharedUsed >= 64 && sharedPools * 16 <= sharedUsed);
    for (auto mode = 1; mode < 2; ++mode)
        if (results[mode].Num() == results[0].Num())
            for (auto index = 0; index < results[0].Num(); ++index)
                if (!TestTrue(*FString::Printf(TEXT("%s, system %d: the same particle bytes as unbatched"), PoolModeName(modes[mode]), index),
                        results[mode][index].Particles == results[0][index].Particles))
                {
                    // #296: where they differ, to tell a stale slot, a missed step or a different value apart.
                    const auto& a = results[0][index].Particles;
                    const auto& b = results[mode][index].Particles;
                    constexpr auto stride = static_cast<int32>(liberafx::gpu::kLbGpuFullParticleBytes);
                    const auto liveCount = [](const TArray<uint8>& particles) {
                        auto live = 0;
                        for (auto at = 0; at + stride <= particles.Num(); at += stride)
                            for (auto word = 0; word < stride; ++word)
                                if (particles[at + word] != 0) { ++live; break; }
                        return live;
                    };
                    auto differing = 0, first = -1;
                    for (auto at = 0; at + stride <= FMath::Min(a.Num(), b.Num()); at += stride)
                        if (FMemory::Memcmp(a.GetData() + at, b.GetData() + at, stride) != 0)
                        {
                            ++differing;
                            if (first < 0) first = at / stride;
                        }
                    AddError(FString::Printf(TEXT("System %d: %d / %d bytes, %d / %d non-zero particles, %d particles differ, first %d"),
                        index, a.Num(), b.Num(), liveCount(a), liveCount(b), differing, first));
                    if (first >= 0)
                        for (const auto* side : {&a, &b})
                        {
                            const auto p = liberafx::gpu::readGpuParticle(side->GetData(), first);
                            const auto line = FString::Printf(TEXT(" position %g %g %g age %g velocity %g %g %g lifetime %g color %g %g %g %g size %g %g ")
                                TEXT("rotation %g alive %d seed %u"), p.position[0], p.position[1], p.position[2], p.age, p.velocity[0], p.velocity[1], p.velocity[2],
                                p.lifetime, p.color[0], p.color[1], p.color[2], p.color[3], p.size[0], p.size[1], p.rotation, int32(p.alive), p.seed);
                            AddError(FString::Printf(TEXT("  %s:%s"), side == &a ? TEXT("unbatched") : TEXT("pooled"), *line));
                        }
                    // Every system of each run that the other run has nowhere, with its origin and first particle.
                    for (auto side = 0; side < 2; ++side)
                        for (const auto& entry : results[side == 0 ? 0 : mode])
                        {
                            const auto& other = results[side == 0 ? mode : 0];
                            if (other.ContainsByPredicate([&](const FLbSystemRead& read) { return read.Particles == entry.Particles; }))
                                continue;
                            const auto p = liberafx::gpu::readGpuParticle(entry.Particles.GetData(), 0);
                            const auto line = FString::Printf(TEXT(" position %g %g %g age %g velocity %g %g %g lifetime %g color %g %g %g %g size %g %g ")
                                TEXT("rotation %g alive %d seed %u"), p.position[0], p.position[1], p.position[2], p.age, p.velocity[0], p.velocity[1], p.velocity[2],
                                p.lifetime, p.color[0], p.color[1], p.color[2], p.color[3], p.size[0], p.size[1], p.rotation, int32(p.alive), p.seed);
                            AddError(FString::Printf(TEXT("  only %s: %s; first particle%s"),
                                side == 0 ? TEXT("unbatched") : TEXT("pooled"), *entry.Origin, *line));
                        }
                    break;
                }
    if (HasAnyErrors()) break;
    }
    return !HasAnyErrors();
}

// #278: a game that spawns and destroys the same effect every frame keeps its pool: after the first frame no pool buffer
// is created again for 2 s, and once nothing plays the empty pool is freed after the 2 s hold.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeHoldTest, "Libera.Runtime.GpuPoolScope.HoldEmptyPool",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeHoldTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU pool hold test."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children-small.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children-small.lfxp")))))
        return false;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FlushRenderingCommands();
    auto scene = FLbPoolScopeScene{};
    ON_SCOPE_EXIT { scene.Destroy(); };
    if (!scene.Create(*this, bytes, 1, ELbPoolMode::Pooled)) return false;
    WaitForShaders();
    auto* effect = scene.Effects[0];
    // Every frame: a child starts, steps once and the effect stops (its systems go), the next frame starts again.
    auto allocationsAfterFirst = uint64(0);
    auto frames = 0;
    const auto start = FPlatformTime::Seconds();
    while (FPlatformTime::Seconds() - start < 2.2 || frames < 120)
    {
        if (!TestEqual(TEXT("Play"), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        effect->SendSignalLocation(TEXT("Child"), effect->GetOwner()->GetActorLocation());
        scene.Frame();
        LiberaTestFrame::End();
        effect->Stop();
        FlushRenderingCommands();
        if (frames++ == 0) allocationsAfterFirst = ULiberaGpuEffectRuntime::ReadGpuPoolAllocations();
    }
    const auto allocations = ULiberaGpuEffectRuntime::ReadGpuPoolAllocations();
    uint64 pools = 0, slots = 0, used = 0, poolBytes = 0, usedBytes = 0;
    ULiberaGpuEffectRuntime::ReadGpuPoolTotals(pools, slots, used, poolBytes, usedBytes);
    AddInfo(FString::Printf(TEXT("%d spawn/destroy frames: %llu pool allocations after the first frame, %llu at the end; %llu pools held"),
        frames, allocationsAfterFirst, allocations, pools));
    TestTrue(TEXT("The first frame creates a pool"), allocationsAfterFirst > 0 && pools > 0);
    TestEqual(TEXT("No pool is created again while the effect comes and goes"), allocations, allocationsAfterFirst);
    // Nothing plays: the empty pool goes after the hold (the core ticker asks for the trim).
    const auto idle = FPlatformTime::Seconds();
    while (FPlatformTime::Seconds() - idle < 3.5)
    {
        FTSTicker::GetCoreTicker().Tick(0.1f);
        FlushRenderingCommands();
        FPlatformProcess::Sleep(0.1f);
    }
    ULiberaGpuEffectRuntime::ReadGpuPoolTotals(pools, slots, used, poolBytes, usedBytes);
    TestEqual(TEXT("The empty pool is freed after the hold"), pools, uint64(0));
    TestEqual(TEXT("Its memory is freed"), poolBytes, uint64(0));
    return !HasAnyErrors();
}
#endif
