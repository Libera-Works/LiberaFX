// Engine comparison (#144): Niagara CPU Fountain against its LIBERA FX mirror inside one Unreal process.
//
// LiberaComparison.Fountain.Timing   simulation-only timing at 1k and 10k steady-state particles
//   Niagara: the generated system assets (renderers disabled) tick in an isolated game world. Reported:
//     Niagara's own per-system counters (fx.ParticlePerfStats: game thread tick, concurrent tick on task
//     threads, finalize, end of frame), the world tick wall time above an empty world, and the process CPU
//     time (all threads) above an empty world.
//   LIBERA FX: liberafx::SpawnableHost::advance on the calling thread, automatic (batch) and interpreter,
//     no drawing. One thread, so CPU time = wall time.
// LiberaComparison.Fountain.TemplateTiming (#151 stage 0)  the engine's Fountain template at Spawn Rate 10000/s
//   against engine-fountain-template.lfxp; Niagara on the game thread and with its default async tick.
// LiberaComparison.Fountain.Capture  the visual systems side by side at the same simulated time.
//
// Arguments: -LiberaComparisonFixtures=<dir with engine-fountain-*.lfxp> -LiberaComparisonOutput=<dir>
//   [-LiberaComparisonWarmup=<frames>] [-LiberaComparisonFrames=<frames>] [-LiberaComparisonRepeats=<n>]
// Assets come from LiberaComparison.Niagara.CreateAssets (editor module): /Game/LiberaComparison/NS_*.

#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/ParticlePerfStatsManager.h"
#include "RenderingThread.h"
#include "liberafx/LbSpawnableHost.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

#include <memory>
#include <vector>

namespace LiberaFountainComparison
{
namespace
{
constexpr auto kDelta = 1.0f / 60.0f;

double ProcessCpuMs()
{
    FILETIME creation, exit, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
    const auto toUnits = [](const FILETIME& time) { return (uint64(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    return double(toUnits(kernel) + toUnits(user)) / 10000.0; // 100 ns units
}

int32 IntArgument(const TCHAR* name, int32 fallback)
{
    auto value = fallback;
    FParse::Value(FCommandLine::Get(), name, value);
    return value;
}

FString OutputDirectory()
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonOutput="), directory) || directory.IsEmpty())
        directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LiberaComparison"));
    IFileManager::Get().MakeDirectory(*directory, true);
    return directory;
}

UWorld* CreateWorld(const TCHAR* name)
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(name), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!world) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    world->InitializeActorsForPlay(FURL());
    world->BeginPlay();
    return world;
}

void DestroyWorld(UWorld* world)
{
    if (!world) return;
    world->DestroyWorld(false);
    GEngine->DestroyWorldContext(world);
}

// One game frame of the isolated world: actors and components tick (Niagara's world manager included),
// the perf stats roll over like at the start of an engine frame, and the render thread catches up.
void TickWorld(UWorld& world)
{
    // The tick manager runs a tick function at most once per GFrameCounter; these frames all run inside one engine
    // frame, so advance it as the engine loop does, or every tick function (Niagara's world manager included) runs once.
    ++GFrameCounter;
    FParticlePerfStatsManager::Tick();
    world.Tick(LEVELTICK_All, kDelta);
    world.SendAllEndOfFrameUpdates();
}

struct FFrameCost
{
    double WallMs = 0;    // world tick wall time per frame
    double ProcessMs = 0; // process CPU time per frame, all threads
};

FFrameCost MeasureWorld(UWorld& world, int32 frames)
{
    FlushRenderingCommands();
    const auto cpu = ProcessCpuMs();
    auto wall = 0.0;
    for (auto frame = 0; frame < frames; ++frame)
    {
        const auto start = FPlatformTime::Seconds();
        TickWorld(world);
        wall += FPlatformTime::Seconds() - start;
    }
    FlushRenderingCommands();
    return {wall * 1000.0 / frames, (ProcessCpuMs() - cpu) / frames};
}

int32 NiagaraParticles(UNiagaraComponent& component)
{
    auto controller = component.GetSystemInstanceController();
    auto* instance = controller ? controller->GetSystemInstance_Unsafe() : nullptr;
    if (!instance) return -1;
    auto count = 0;
    for (const auto& emitter : instance->GetEmitters()) count += emitter->GetNumParticles();
    return count;
}

UNiagaraComponent* SpawnNiagara(UWorld& world, UNiagaraSystem& system, const FVector& location)
{
    auto* actor = world.SpawnActor<AActor>();
    auto* component = NewObject<UNiagaraComponent>(actor);
    component->SetAsset(&system);
    component->SetAutoActivate(true);
    actor->SetRootComponent(component);
    component->SetWorldLocation(location);
    component->RegisterComponent();
    component->Activate(true);
    return component;
}

struct FNiagaraRun
{
    bool Ok = false;
    int32 Particles = 0, StatFrames = 0;
    double GtMs = 0, ConcurrentMs = 0; // Niagara's own counters per frame
    double WorldWallMs = 0, ProcessMs = 0; // above an empty world
};

// One system in a new isolated world: the empty world's cost, then warm-up, then the measured frames.
FNiagaraRun MeasureNiagara(UNiagaraSystem& system, int32 warmup, int32 frames)
{
    auto run = FNiagaraRun{};
    auto* world = CreateWorld(TEXT("LiberaComparisonTiming"));
    if (!world) return run;
    ON_SCOPE_EXIT { DestroyWorld(world); };
    for (auto frame = 0; frame < 60; ++frame) TickWorld(*world);
    const auto empty = MeasureWorld(*world, frames);
    auto* component = SpawnNiagara(*world, system, FVector::ZeroVector);
    for (auto frame = 0; frame < warmup; ++frame) TickWorld(*world);
    auto listener = MakeShared<FParticlePerfStatsListener_GatherAll, ESPMode::ThreadSafe>(false, true, false);
    FParticlePerfStatsManager::AddListener(listener);
    const auto cost = MeasureWorld(*world, frames);
    // The last frame's counters are only folded in at the next stats tick.
    FParticlePerfStatsManager::Tick();
    if (auto* accumulated = listener->GetStats(&system))
    {
        auto& gt = accumulated->GetGameThreadStats();
        run.StatFrames = int32(gt.NumFrames);
        const auto toMs = [&](uint64 cycles) { return FPlatformTime::ToMilliseconds64(cycles) / FMath::Max(1, run.StatFrames); };
        run.GtMs = toMs(gt.AccumulatedStats.TickGameThreadCycles + gt.AccumulatedStats.FinalizeCycles +
            gt.AccumulatedStats.ActivationCycles.Load() + gt.AccumulatedStats.WaitCycles);
        run.ConcurrentMs = toMs(gt.AccumulatedStats.TickConcurrentCycles.Load() + gt.AccumulatedStats.EndOfFrameCycles.Load());
    }
    FParticlePerfStatsManager::RemoveListener(listener);
    run.Particles = NiagaraParticles(*component);
    run.WorldWallMs = cost.WallMs - empty.WallMs;
    run.ProcessMs = cost.ProcessMs - empty.ProcessMs;
    run.Ok = true;
    return run;
}

struct FLiberaRun
{
    double MeanMs = 0, P95Ms = 0;
    uint64 Particles = 0;
    FString Error;
};

FLiberaRun RunLiberaHost(const TArray<uint8>& bytes, bool batching, int32 warmup, int32 frames)
{
    auto run = FLiberaRun{};
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok ||
        package.cpuPrograms.size() < 24)
    {
        run.Error = TEXT("package does not load or has no CPU system");
        return run;
    }
    std::array<std::uint8_t, 16> system{};
    std::copy_n(package.cpuPrograms.data() + 8, 16, system.data());
    auto options = liberafx::SpawnableHostOptions{};
    options.cpuParticleBatching = batching;
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    if (liberafx::SpawnableHost::create(package, options, host) != liberafx::Result::Ok || host->advance(0, 0) != liberafx::Result::Ok)
    {
        run.Error = TEXT("host does not start");
        return run;
    }
    auto samples = std::vector<double>{};
    for (auto frame = 1; frame <= warmup + frames; ++frame)
    {
        const auto start = FPlatformTime::Seconds();
        const auto result = host->advance(frame * double(kDelta), kDelta);
        const auto elapsed = (FPlatformTime::Seconds() - start) * 1000.0;
        if (result != liberafx::Result::Ok) { run.Error = TEXT("advance failed"); return run; }
        if (frame > warmup) samples.push_back(elapsed);
    }
    auto count = std::size_t{};
    host->cpuParticleCount(system.data(), count);
    run.Particles = count;
    auto sum = 0.0;
    for (const auto sample : samples) sum += sample;
    run.MeanMs = sum / samples.size();
    std::sort(samples.begin(), samples.end());
    run.P95Ms = samples[std::size_t(samples.size() * .95)];
    return run;
}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFountainTimingTest, "LiberaComparison.Fountain.Timing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFountainTimingTest::RunTest(const FString&)
{
    using namespace LiberaFountainComparison;
    auto fixtures = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), fixtures))
    {
        AddError(TEXT("Pass -LiberaComparisonFixtures=<dir> (Tests --engine-comparison-fixtures)."));
        return false;
    }
    const auto warmup = IntArgument(TEXT("LiberaComparisonWarmup="), 600);
    const auto frames = IntArgument(TEXT("LiberaComparisonFrames="), 600);
    const auto repeats = IntArgument(TEXT("LiberaComparisonRepeats="), 3);
    auto rows = TArray<FString>{};
    rows.Add(TEXT("engine,case,mode,repeat,particles,frames,sim_cpu_ms,sim_gt_ms,sim_concurrent_ms,world_wall_over_empty_ms,process_cpu_over_empty_ms,p95_ms"));
    auto& stats = FParticlePerfStats::bStatsEnabled;
    const auto statsWereEnabled = stats.Load();
    FParticlePerfStats::SetStatsEnabled(true);
    ON_SCOPE_EXIT { FParticlePerfStats::SetStatsEnabled(statsWereEnabled); };
    for (const auto* size : {TEXT("1k"), TEXT("10k")})
    {
        const auto systemPath = FString::Printf(TEXT("/Game/LiberaComparison/NS_LiberaFountain_Sim%s.NS_LiberaFountain_Sim%s"), size, size);
        auto* system = LoadObject<UNiagaraSystem>(nullptr, *systemPath);
        if (!TestNotNull(*(TEXT("Niagara system ") + systemPath), system)) return false;
        system->WaitForCompilationComplete();
        for (auto repeat = 1; repeat <= repeats; ++repeat)
        {
            const auto run = MeasureNiagara(*system, warmup, frames);
            if (!TestTrue(TEXT("Timing world"), run.Ok)) return false;
            rows.Add(FString::Printf(TEXT("niagara,%s,cpu-sim,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,"), size, repeat,
                run.Particles, run.StatFrames, run.GtMs + run.ConcurrentMs, run.GtMs, run.ConcurrentMs,
                run.WorldWallMs, run.ProcessMs));
            AddInfo(rows.Last());
        }
        auto bytes = TArray<uint8>{};
        const auto fixture = FPaths::Combine(fixtures, FString::Printf(TEXT("engine-fountain-sim-%s.lfxp"), size));
        if (!TestTrue(*(TEXT("LIBERA FX fixture loads: ") + fixture), FFileHelper::LoadFileToArray(bytes, *fixture))) return false;
        for (auto repeat = 1; repeat <= repeats; ++repeat)
        {
            for (const auto batching : {true, false})
            {
                const auto run = RunLiberaHost(bytes, batching, warmup, frames);
                if (!TestTrue(*(TEXT("LIBERA FX host runs: ") + run.Error), run.Error.IsEmpty())) return false;
                rows.Add(FString::Printf(TEXT("libera,%s,%s,%d,%llu,%d,%.4f,%.4f,0,,,%.4f"), size,
                    batching ? TEXT("automatic") : TEXT("interpreter"), repeat, run.Particles, frames,
                    run.MeanMs, run.MeanMs, run.P95Ms));
                AddInfo(rows.Last());
            }
        }
    }
    const auto file = FPaths::Combine(OutputDirectory(), TEXT("unreal-fountain-timing.csv"));
    FFileHelper::SaveStringArrayToFile(rows, *file);
    AddInfo(TEXT("Wrote ") + file);
    return true;
}

// #151 stage 0: the engine's Fountain template as shipped, only Spawn Rate 10000/s (Lifetime stays the template's
// random 1.4-1.75 s, so ~15,750 live particles), against engine-fountain-template.lfxp built to the same values.
// Niagara runs with fx.Niagara.SystemSimulation.AllowASync 0 (the game thread) and 1 (the default: task threads);
// the Vector VM runs one emitter's chunks one after another either way. LIBERA FX has no worker split for one
// system yet, so its rows are the calling thread.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFountainTemplateTimingTest, "LiberaComparison.Fountain.TemplateTiming",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFountainTemplateTimingTest::RunTest(const FString&)
{
    using namespace LiberaFountainComparison;
    auto fixtures = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), fixtures))
    {
        AddError(TEXT("Pass -LiberaComparisonFixtures=<dir> (Tests --engine-comparison-fixtures)."));
        return false;
    }
    const auto warmup = IntArgument(TEXT("LiberaComparisonWarmup="), 600);
    const auto frames = IntArgument(TEXT("LiberaComparisonFrames="), 600);
    const auto repeats = IntArgument(TEXT("LiberaComparisonRepeats="), 3);
    auto* system = LoadObject<UNiagaraSystem>(nullptr,
        TEXT("/Game/LiberaComparison/NS_LiberaFountain_Template.NS_LiberaFountain_Template"));
    if (!TestNotNull(TEXT("Niagara template system (run LiberaComparison.Niagara.CreateAssets)"), system)) return false;
    system->WaitForCompilationComplete();
    auto* async = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.Niagara.SystemSimulation.AllowASync"));
    if (!TestNotNull(TEXT("fx.Niagara.SystemSimulation.AllowASync"), async)) return false;
    const auto asyncWas = async->GetInt();
    ON_SCOPE_EXIT { async->Set(asyncWas, ECVF_SetByCode); };
    FParticlePerfStats::SetStatsEnabled(true);
    ON_SCOPE_EXIT { FParticlePerfStats::SetStatsEnabled(false); };
    auto rows = TArray<FString>{};
    rows.Add(TEXT("engine,threading,mode,repeat,particles,frames,sim_cpu_ms,sim_gt_ms,sim_concurrent_ms,world_wall_over_empty_ms,process_cpu_over_empty_ms,p95_ms"));
    for (auto repeat = 1; repeat <= repeats; ++repeat)
        for (const auto allowAsync : {0, 1})
        {
            async->Set(allowAsync, ECVF_SetByCode);
            const auto run = MeasureNiagara(*system, warmup, frames);
            if (!TestTrue(TEXT("Timing world"), run.Ok)) return false;
            rows.Add(FString::Printf(TEXT("niagara,%s,cpu-sim,%d,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,"),
                allowAsync ? TEXT("default-async") : TEXT("game-thread"), repeat, run.Particles, run.StatFrames,
                run.GtMs + run.ConcurrentMs, run.GtMs, run.ConcurrentMs, run.WorldWallMs, run.ProcessMs));
            AddInfo(rows.Last());
        }
    auto bytes = TArray<uint8>{};
    const auto fixture = FPaths::Combine(fixtures, TEXT("engine-fountain-template.lfxp"));
    if (!TestTrue(*(TEXT("LIBERA FX fixture loads: ") + fixture), FFileHelper::LoadFileToArray(bytes, *fixture))) return false;
    for (auto repeat = 1; repeat <= repeats; ++repeat)
        for (const auto batching : {true, false})
        {
            const auto run = RunLiberaHost(bytes, batching, warmup, frames);
            if (!TestTrue(*(TEXT("LIBERA FX host runs: ") + run.Error), run.Error.IsEmpty())) return false;
            rows.Add(FString::Printf(TEXT("libera,calling-thread,%s,%d,%llu,%d,%.4f,%.4f,0,,,%.4f"),
                batching ? TEXT("automatic") : TEXT("interpreter"), repeat, run.Particles, frames, run.MeanMs, run.MeanMs, run.P95Ms));
            AddInfo(rows.Last());
        }
    const auto file = FPaths::Combine(OutputDirectory(), TEXT("unreal-fountain-template-timing.csv"));
    FFileHelper::SaveStringArrayToFile(rows, *file);
    AddInfo(TEXT("Wrote ") + file);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFountainCaptureTest, "LiberaComparison.Fountain.Capture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFountainCaptureTest::RunTest(const FString&)
{
    using namespace LiberaFountainComparison;
    auto fixtures = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), fixtures))
    {
        AddError(TEXT("Pass -LiberaComparisonFixtures=<dir>."));
        return false;
    }
    auto* system = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/LiberaComparison/NS_LiberaFountain_Visual.NS_LiberaFountain_Visual"));
    if (!TestNotNull(TEXT("Visual Niagara system"), system)) return false;
    system->WaitForCompilationComplete(true);
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Visual LIBERA FX fixture"), FFileHelper::LoadFileToArray(bytes,
        *FPaths::Combine(fixtures, TEXT("engine-fountain-visual.lfxp"))))) return false;
    const auto seconds = IntArgument(TEXT("LiberaComparisonCaptureFrames="), 180);
    const auto spacing = 150.0;
    auto* world = CreateWorld(TEXT("LiberaComparisonCapture"));
    if (!TestNotNull(TEXT("Capture world"), world)) return false;
    ON_SCOPE_EXIT { DestroyWorld(world); };
    auto* niagara = SpawnNiagara(*world, *system, FVector(0, -spacing, 0));
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(FVector(0, spacing, 0));
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    auto* package = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("LIBERA FX package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    effect->Package = package;
    // The bundled sample is authored in metres, Y up; the component's default axes and 100 units per metre
    // map it onto Unreal's centimetres, Z up, the units the Niagara template uses.
    effect->bUseSharedSimulation = false;
    effect->RegisterComponent();
    if (!TestEqual(TEXT("LIBERA FX plays"), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    auto* captureActor = world->SpawnActor<ASceneCapture2D>();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(960, 540, PF_B8G8R8A8, false);
    target->UpdateResourceImmediate(true);
    auto* capture = captureActor->GetCaptureComponent2D();
    capture->TextureTarget = target;
    capture->bCaptureEveryFrame = false;
    capture->bCaptureOnMovement = false;
    capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
    capture->FOVAngle = 60.0f;
    capture->ShowFlags.SetLighting(false);
    capture->ShowFlags.SetTranslucency(true);
    capture->ShowFlags.SetFog(false);
    capture->ShowFlags.SetAtmosphere(false);
    capture->ShowFlags.SetPostProcessing(false);
    auto cameraDistance = 700.0;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonCameraDistance="), cameraDistance);
    auto cameraHeight = 150.0;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonCameraHeight="), cameraHeight);
    captureActor->SetActorLocationAndRotation(FVector(-cameraDistance, 0, cameraHeight), FRotator(0, 0, 0));
    for (auto frame = 0; frame < seconds; ++frame)
    {
        TickWorld(*world);
        FlushRenderingCommands();
    }
    world->SendAllEndOfFrameUpdates();
    FlushRenderingCommands();
    capture->CaptureScene();
    FlushRenderingCommands();
    auto pixels = TArray<FColor>{};
    if (!TestTrue(TEXT("Capture read back"), target->GameThread_GetRenderTargetResource()->ReadPixels(pixels))) return false;
    auto png = TArray64<uint8>{};
    FImageUtils::PNGCompressImageArray(960, 540, TArrayView64<const FColor>(pixels.GetData(), pixels.Num()), png);
    const auto file = FPaths::Combine(OutputDirectory(), FString::Printf(TEXT("unreal-fountain-frame%d.png"), seconds));
    FFileHelper::SaveArrayToFile(png, *file);
    AddInfo(FString::Printf(TEXT("Frame %d: Niagara particles %d (left), LIBERA FX on the right. Wrote %s"), seconds,
        NiagaraParticles(*niagara), *file));
    effect->Stop();
    return true;
}
