#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
// #266 / #267: one big effect. A Libera Point Source publishes 100 points and one effect draws a fountain at each
// (engine-fountain-points-100x1k, about 100,000 live particles in one CPU system). Its simulation runs in lanes and
// its CPU sprite render data is read and packed in pieces on the game's threads: 1, 2 and 8 threads give the same
// particles and the same render data, bit for bit, as one thread with the render data read on the game thread. The
// milliseconds per frame are logged; they count only from a run under the measure lock (engine_lock.py, #269). #267: the 1,000,000-capacity
// effect (engine-fountain-points-500x1k) plays.
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/LiberaPointSourceComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaBigEffectTest, "Libera.Runtime.BigEffect",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaBigEffectTest
{
struct FRun
{
    uint64 Particles = 0, Render = 0, Taken = 0;
    uint32 Live = 0;
    double Advance = 0, Prepare = 0, Read = 0, Pack = 0, Big = 0; // seconds over the timed frames
    bool Ok = true;
};

static UMaterial* MakeMaterial(EBlendMode blend)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = blend;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto* texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->GetEditorOnlyData()->Opacity.Connect(4, texture);
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();
    return material;
}

static void Mix(uint64& hash, const void* data, SIZE_T size)
{
    const auto* bytes = static_cast<const uint8*>(data);
    for (SIZE_T index = 0; index < size; ++index) hash = (hash ^ bytes[index]) * 1099511628211ull;
}

// The effect's own CPU system, or without one (every system is in a Spawnable Group) an invalid id.
static ULiberaSpawnableAsset* Load(FAutomationTestBase& test, const FString& path, FGuid& system, bool grouped = false)
{
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read fixture ") + path, FFileHelper::LoadFileToArray(bytes, *path))) return nullptr;
    auto native = liberafx::SpawnablePackage{};
    if (!test.TestTrue(TEXT("Load fixture"), liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), native) ==
                                                 liberafx::Result::Ok && (grouped || native.cpuPrograms.size() > 24)))
        return nullptr;
    system = FGuid{};
    if (!grouped)
    {
        const auto* id = native.cpuPrograms.data() + 8;
        const auto word = [id](int32 at) { return (uint32(id[at]) << 24) | (uint32(id[at + 1]) << 16) | (uint32(id[at + 2]) << 8) | uint32(id[at + 3]); };
        system = FGuid(word(0), word(4), word(8), word(12));
    }
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept fixture"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return nullptr;
    return package;
}

// One game world with the effect and (points > 0) a Point Source publishing that many points, or (signals > 0) that many
// instances of its Spawnable Group; `frames` frames, then
// `timed` timed frames, then three whose render data is digested (the digest is slow, so those frames are not timed).
static FRun Run(FAutomationTestBase& test, ULiberaSpawnableAsset* package, const FGuid& system, int32 points, int32 frames,
                int32 timed, UMaterial* additive, UMaterial* alpha, int32 signals = 0)
{
    auto run = FRun{};
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .RequiresHitProxies(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world))
    {
        run.Ok = false;
        return run;
    }
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    effect->EffectCameraOverride = camera;
    effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), additive});
    effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), alpha});
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!test.TestEqual(TEXT("Play"), effect->Play(), ELiberaRuntimeResult::Ok))
    {
        test.AddError(effect->LastError);
        run.Ok = false;
        return run;
    }
    ON_SCOPE_EXIT { effect->Stop(); };
    if (points > 0)
    {
        auto* source = NewObject<ULiberaPointSourceComponent>(actor);
        source->SharedName = TEXT("LiberaComparison/Fountains");
        source->RegisterComponent();
        TArray<FVector> grid;
        for (auto index = 0; index < points; ++index) grid.Add(FVector(1500.0, (index % 10 - 4.5) * 150.0, (index / 10 - 4.5) * 150.0));
        source->SetWorldPoints(grid);
        run.Ok &= test.TestTrue(TEXT("Publish the points"), source->Publish());
    }
    for (auto index = 0; index < signals; ++index)
        run.Ok &= test.TestEqual(TEXT("Start an instance"), effect->SendSignalLocation(TEXT("Fountain"),
            FVector(1500.0, (index % 10 - 4.5) * 150.0, (index / 10 - 4.5) * 150.0)), ELiberaRuntimeResult::Ok);
    auto render = uint64{1469598103934665603ull};
    constexpr auto Digested = 3;
    for (auto frame = 0; frame < frames + timed + Digested; ++frame)
    {
        const auto timing = frame >= frames && frame < frames + timed;
        const auto digesting = frame >= frames + timed;
        LiberaHandoffTimings::GDigest = 1469598103934665603ull;
        LiberaHandoffTimings::GDigestEnabled = digesting;
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        const auto start = FPlatformTime::Seconds();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        const auto seconds = FPlatformTime::Seconds() - start;
        LiberaHandoffTimings::GDigestEnabled = false;
        if (digesting)
        {
            const auto digest = LiberaHandoffTimings::GDigest.load();
            Mix(render, &digest, sizeof(digest));
        }
        LiberaTestFrame::End(); // not in the times
        if (!timing) continue;
        run.Advance += seconds;
        auto timings = LiberaSharedEffects::FFrameTimings{};
        if (LiberaSharedEffects::LastFrameTimings(world, timings))
        {
            run.Big += timings.World.lastBigSeconds;
            run.Read += timings.Stages[static_cast<int32>(LiberaHandoffTimings::EStage::SpriteRead)];
            run.Pack += timings.Stages[static_cast<int32>(LiberaHandoffTimings::EStage::SpritePack)];
            run.Prepare += timings.Stages[static_cast<int32>(LiberaHandoffTimings::EStage::Prepare)];
        }
    }
    run.Render = render;
    run.Ok &= effect->LastResult == ELiberaRuntimeResult::Ok;
    if (!system.IsValid()) return run; // the digest of the render data has every instance's particles
    run.Ok &= effect->GetPlay()->ReadCpuParticleCount(system, run.Live) == ELiberaRuntimeResult::Ok;
    auto hash = uint64{1469598103934665603ull};
    TArray<liberafx::CpuParticleSnapshot> snapshots;
    TArray<liberafx::CpuParticleTiming> timings;
    snapshots.SetNumZeroed(static_cast<int32>(run.Live));
    timings.SetNumZeroed(static_cast<int32>(run.Live));
    auto written = SIZE_T{};
    if (run.Live) run.Ok &= effect->GetPlay()->ReadCpuParticleBatch(FGuid{}, 0, system, 0, snapshots.GetData(), timings.GetData(), run.Live,
                                                         written) == ELiberaRuntimeResult::Ok;
    Mix(hash, snapshots.GetData(), sizeof(liberafx::CpuParticleSnapshot) * written);
    for (SIZE_T particle = 0; particle < written; ++particle)
    {
        Mix(hash, &timings[particle].age, sizeof(double));
        Mix(hash, &timings[particle].life, sizeof(double));
    }
    run.Particles = hash;
    return run;
}
} // namespace LiberaBigEffectTest

bool FLiberaBigEffectTest::RunTest(const FString&)
{
    using namespace LiberaBigEffectTest;
    FString folder;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), folder))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    }
    auto* additive = MakeMaterial(BLEND_Additive);
    auto* alpha = MakeMaterial(BLEND_Translucent);
    auto* lanes = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Threads.Lanes"));
    auto* prepare = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Threads.PrepareRender"));
    if (!TestNotNull(TEXT("libera.Threads.Lanes"), lanes) || !TestNotNull(TEXT("libera.Threads.PrepareRender"), prepare)) return false;
    const auto previousLanes = lanes->GetInt();
    const auto previousPrepare = prepare->GetInt();
    ON_SCOPE_EXIT
    {
        lanes->Set(previousLanes, ECVF_SetByCode);
        prepare->Set(previousPrepare, ECVF_SetByCode);
        LiberaHandoffTimings::GDigestEnabled = false;
    };

    // #267: a 1,000,000-capacity CPU system starts (it was refused with InsufficientWork whatever the memory budget).
    {
        auto system = FGuid{};
        auto* package = Load(*this, FPaths::Combine(folder, TEXT("comparison/engine-fountain-points-500x1k.lfxp")), system);
        if (!package) return false;
        lanes->Set(0, ECVF_SetByCode);
        prepare->Set(1, ECVF_SetByCode);
        TestTrue(TEXT("The 1,000,000-capacity effect plays"), Run(*this, package, system, 0, 4, 0, additive, alpha).Ok);
    }

    // #266: about 100,000 particles in one effect. 300 frames fill it, the next 60 are timed, the last 3 digested.
    auto system = FGuid{};
    auto* package = Load(*this, FPaths::Combine(folder, TEXT("comparison/engine-fountain-points-100x1k.lfxp")), system);
    if (!package) return false;
    TArray<FRun> runs;
    for (const auto count : {0, 1, 2, 8})
    {
        lanes->Set(FMath::Max(count, 1), ECVF_SetByCode);
        prepare->Set(count == 0 ? 0 : 1, ECVF_SetByCode);
        LiberaHandoffTimings::GPreparedTaken = 0;
        runs.Add(Run(*this, package, system, 100, 300, 60, additive, alpha));
        runs.Last().Taken = LiberaHandoffTimings::GPreparedTaken.load();
        const auto& run = runs.Last();
        if (!TestTrue(FString::Printf(TEXT("%d thread(s) ran the big effect"), count), run.Ok)) return false;
        const auto ms = [](double seconds) { return seconds * 1000 / 60; };
        AddInfo(FString::Printf(TEXT("Big effect, %s, %u live particles, ms per frame (quiet-machine numbers only under the measure lock): post-tick %.3f, big phase %.3f, ")
                                TEXT("prepare %.3f, sprite read %.3f, pack %.3f"),
                                count == 0 ? TEXT("one thread, render data on the game thread") : *FString::Printf(TEXT("%d thread(s)"), count),
                                run.Live, ms(run.Advance), ms(run.Big), ms(run.Prepare), ms(run.Read), ms(run.Pack)));
    }
    TestTrue(TEXT("The big effect is big"), runs[0].Live > 50000);
    TestEqual(TEXT("Nothing prepared with libera.Threads.PrepareRender 0"), runs[0].Taken, uint64{0});
    for (auto index = 1; index < runs.Num(); ++index)
    {
        TestTrue(FString::Printf(TEXT("Run %d took prepared render data"), index), runs[index].Taken > 0);
        TestEqual(FString::Printf(TEXT("Run %d: the particles equal one thread's"), index), runs[index].Particles, runs[0].Particles);
        TestEqual(FString::Printf(TEXT("Run %d: the render data equals the game thread's"), index), runs[index].Render, runs[0].Render);
    }

    // #394: 40 instances of one effect, each with its own CPU system: every draw takes what was prepared for it.
    package = Load(*this, FPaths::Combine(folder, TEXT("comparison/engine-fountain-signals-1k.lfxp")), system, true);
    if (!package) return false;
    constexpr auto kInstances = 40;
    constexpr auto kFrames = 60;
    runs.Reset();
    for (const auto count : {0, 1, 2, 8})
    {
        lanes->Set(FMath::Max(count, 1), ECVF_SetByCode);
        prepare->Set(count == 0 ? 0 : 1, ECVF_SetByCode);
        LiberaHandoffTimings::GPreparedTaken = 0;
        runs.Add(Run(*this, package, system, 0, kFrames, 0, additive, alpha, kInstances));
        runs.Last().Taken = LiberaHandoffTimings::GPreparedTaken.load();
        if (!TestTrue(FString::Printf(TEXT("%d thread(s) ran the instances"), count), runs.Last().Ok)) return false;
    }
    TestEqual(TEXT("No instance prepared with libera.Threads.PrepareRender 0"), runs[0].Taken, uint64{0});
    for (auto index = 1; index < runs.Num(); ++index)
    {
        TestTrue(FString::Printf(TEXT("Instances, run %d: every draw took prepared render data (%llu)"), index, runs[index].Taken),
            runs[index].Taken >= uint64{kInstances} * (kFrames - 5));
        TestEqual(FString::Printf(TEXT("Instances, run %d: the render data equals the game thread's"), index), runs[index].Render, runs[0].Render);
    }
    return !HasAnyErrors();
}
#endif
