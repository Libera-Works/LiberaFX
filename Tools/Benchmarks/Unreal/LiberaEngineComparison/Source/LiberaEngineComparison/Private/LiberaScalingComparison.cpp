// #256 scaling comparison: Niagara systems against LIBERA FX effects in a running game (-game), measured like
// `stat unit` (the engine's own game thread, render thread and GPU times of each frame), in steady state.
//
//   Niagara           N systems (the engine's Fountain template, sprites, CPU simulation: NS_LiberaFountain_Draw1 /
//                     Draw1k from Benchmark.LiberaComparison.Niagara.CreateAssets with -LiberaComparisonDrawRates)
//   LIBERA effects    N effects (engine-fountain-sim-1 / -1k), shared simulation
//   LIBERA points     1 effect drawing N fountains at N points a Libera Point Source publishes under
//                     LiberaComparison/Fountains (engine-fountain-points-<N>x<1|1k>)
//   N = 10, 100, 500 with ~1 and ~1,000 live particles each. The LIBERA columns run twice: "before" with
//   libera.Threads.PrepareRender 0 and libera.Threads.AsyncAdvance 0 (the hand-off and advance as before #256) and
//   "after" with both on. An empty scene is measured first and last (the engine's own cost).
//
// Run (a scratch project with both plugins and the Niagara assets; never in the automatic runs):
//   UnrealEditor.exe <project> -game -windowed -ResX=1280 -ResY=720 -nosplash -unattended -RenderOffscreen
//     -ini:EditorPerProjectUserSettings:[/Script/UnrealEd.EditorPerformanceSettings]:bThrottleCPUWhenNotForeground=False
//     -ExecCmds="libera.Comparison.Scaling" -LiberaComparisonFixtures=<dir> -LiberaComparisonOutput=<dir>
//     [-LiberaScalingCounts=10,100,500] [-LiberaScalingWarmSeconds=4] [-LiberaScalingFrames=300]
//     [-LiberaScalingColumns=niagara,effects,points] [-LiberaScalingLive=1,1000] [-LiberaScalingToggle=<cvar>]
//     [-LiberaScalingEffect=engine-fountain-scroll]  (the effects column's fixture without its size; each effect then runs at
//      its own speed, so their ages differ. #300: with -LiberaScalingToggle=libera.Render.TimePerParticle -LiberaScalingLive=1000)
//     [-LiberaScalingSampleStartCmd=stat+dumpave+-start+-ms=0.05 -LiberaScalingSampleEndCmd=stat+dumpave+-stop]
// Writes <output>/unreal-scaling.csv and logs "Scaling:" lines; the game quits when done.

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "LiberaEffectComponent.h"
#include "LiberaPointSourceComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"
#include "Async/TaskGraphInterfaces.h"

namespace LiberaScalingComparison
{
namespace
{
enum class EColumn : uint8 { Empty, Niagara, Effects, Points };
struct FConfig
{
    EColumn Column = EColumn::Empty;
    int32 Count = 0, Live = 0;
    bool bAfter = true;
};
struct FResult
{
    FConfig Config;
    double Game = 0, Render = 0, Gpu = 0, Frame = 0; // ms per frame, mean over the sampled frames
    double GameMedian = 0, RenderMedian = 0, GpuMedian = 0;
    int64 Particles = 0;
    int32 Frames = 0;
};

const TCHAR* ColumnName(EColumn column)
{
    switch (column)
    {
    case EColumn::Niagara: return TEXT("Niagara");
    case EColumn::Effects: return TEXT("LIBERA FX N effects");
    case EColumn::Points: return TEXT("LIBERA FX 1 effect + points");
    default: return TEXT("empty scene");
    }
}

double Median(TArray<double> values)
{
    if (values.IsEmpty()) return 0;
    values.Sort();
    return values[values.Num() / 2];
}

int32 NiagaraParticles(UNiagaraComponent& component)
{
    auto controller = component.GetSystemInstanceController();
    auto* instance = controller ? controller->GetSystemInstance_Unsafe() : nullptr;
    if (!instance) return 0;
    auto count = 0;
    for (const auto& emitter : instance->GetEmitters()) count += emitter->GetNumParticles();
    return count;
}

class FRunner
{
  public:
    FString Fixtures, Output;
    TArray<FConfig> Configs;
    TArray<FResult> Results;
    double WarmSeconds = 4;
    int32 SampleFrames = 300;

    void Start()
    {
        Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FRunner::Tick));
    }

  private:
    enum class EPhase : uint8 { Setup, Spawn, Warm, Sample, Clear, Settle, Done };
    EPhase Phase = EPhase::Setup;
    int32 Index = 0, Frame = 0;
    double PhaseStart = 0;
    FTSTicker::FDelegateHandle Handle;
    TArray<TWeakObjectPtr<AActor>> Spawned;
    TArray<TWeakObjectPtr<UNiagaraComponent>> NiagaraComponents;
    TArray<TWeakObjectPtr<ULiberaEffectComponent>> LiberaComponents;
    TArray<double> Game, Render, Gpu, Frames;
    int64 ParticleSum = 0;
    TMap<FString, ULiberaSpawnableAsset*> Packages;

    UWorld* World() const
    {
        for (const auto& context : GEngine->GetWorldContexts())
            if (context.WorldType == EWorldType::Game && context.World()) return context.World();
        return nullptr;
    }

    ULiberaSpawnableAsset* Package(const FString& name)
    {
        if (auto* found = Packages.FindRef(name)) return found;
        TArray<uint8> bytes;
        if (!FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(Fixtures, name + TEXT(".lfxp"))))
        {
            UE_LOG(LogTemp, Error, TEXT("Scaling: missing fixture %s"), *name);
            return nullptr;
        }
        auto* package = NewObject<ULiberaSpawnableAsset>(GetTransientPackage());
        package->AddToRoot();
        if (package->SetPackageBytes(bytes) != ELiberaRuntimeResult::Ok) return nullptr;
        Packages.Add(name, package);
        return package;
    }

    // The fountains stand in a vertical grid 150 units apart, in front of the camera, all in view.
    static TArray<FVector> Grid(int32 count)
    {
        if (count <= 0) return {};
        const auto columns = FMath::CeilToInt(FMath::Sqrt(static_cast<double>(count)));
        const auto rows = (count + columns - 1) / columns;
        const auto distance = FMath::Max(columns, rows) * 150.0 + 600.0;
        TArray<FVector> points;
        for (auto index = 0; index < count; ++index)
            points.Add(FVector(distance, (index % columns - (columns - 1) * 0.5) * 150.0,
                               (index / columns - (rows - 1) * 0.5) * 150.0));
        return points;
    }

    // -LiberaScalingSampleStartCmd= / -LiberaScalingSampleEndCmd= (profiling): a console command at the start and end
    // of each sample window, e.g. "stat dumpave -start -ms=0.2" and "stat dumpave -stop"; '+' stands for a space.
    static void SampleCommand(UWorld& world, const TCHAR* option)
    {
        auto command = FString{};
        if (!FParse::Value(FCommandLine::Get(), option, command, false)) return;
        command.ReplaceInline(TEXT("+"), TEXT(" "));
        if (GEngine) GEngine->Exec(&world, *command);
    }

    void SetLibera(bool after)
    {
        // -LiberaScalingToggle=<console variable> (#265: libera.Render.BatchDraws): "before" and "after" switch only that
        // variable off and on, with the #256 hand-off on in both.
        auto toggle = FString{};
        FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingToggle="), toggle);
        for (const auto* name : {TEXT("libera.Threads.PrepareRender"), TEXT("libera.Threads.AsyncAdvance")})
            if (auto* variable = IConsoleManager::Get().FindConsoleVariable(name))
                variable->Set(after || !toggle.IsEmpty() ? 1 : 0, ECVF_SetByCode);
        if (!toggle.IsEmpty())
            if (auto* variable = IConsoleManager::Get().FindConsoleVariable(*toggle)) variable->Set(after ? 1 : 0, ECVF_SetByCode);
    }

    ULiberaEffectComponent* SpawnLibera(UWorld& world, ULiberaSpawnableAsset* package, const FVector& location)
    {
        auto* actor = world.SpawnActor<AActor>(location, FRotator::ZeroRotator);
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(location);
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->Package = package;
        effect->bUseSharedSimulation = true;
        effect->MemoryBudgetBytesPerTemplate = int64(1024) * 1024 * 1024; // 500 fountains x 1,000 in one effect
        effect->SetupAttachment(root);
        effect->RegisterComponent();
        Spawned.Add(actor);
        LiberaComponents.Add(effect);
        if (effect->Play() != ELiberaRuntimeResult::Ok)
            UE_LOG(LogTemp, Error, TEXT("Scaling: LIBERA FX effect did not play: %s"), *effect->LastError);
        return effect;
    }

    void Spawn(UWorld& world, const FConfig& config)
    {
        const auto points = Grid(config.Count);
        const auto size = config.Live == 1 ? TEXT("1") : TEXT("1k");
        if (config.Column == EColumn::Niagara)
        {
            const auto path = FString::Printf(TEXT("/Game/LiberaComparison/NS_LiberaFountain_Draw%s.NS_LiberaFountain_Draw%s"), size, size);
            auto* system = LoadObject<UNiagaraSystem>(nullptr, *path);
            if (!system)
            {
                UE_LOG(LogTemp, Error, TEXT("Scaling: missing %s (run Benchmark.LiberaComparison.Niagara.CreateAssets with -LiberaComparisonDrawRates)"), *path);
                return;
            }
            for (const auto& point : points)
                if (auto* component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(&world, system, point, FRotator::ZeroRotator,
                                                                                    FVector::OneVector, false))
                    NiagaraComponents.Add(component);
        }
        else if (config.Column == EColumn::Effects)
        {
            auto name = FString(TEXT("engine-fountain-sim"));
            const auto chosen = FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingEffect="), name);
            auto* package = Package(name + TEXT("-") + size);
            for (auto index = 0; package && index < points.Num(); ++index)
            {
                auto* effect = SpawnLibera(world, package, points[index]);
                if (chosen) effect->GetOwner()->CustomTimeDilation = 0.75f + 0.5f * index / points.Num();
            }
        }
        else if (config.Column == EColumn::Points)
        {
            auto* package = Package(FString::Printf(TEXT("engine-fountain-points-%dx%s"), config.Count, size));
            if (!package) return;
            // The effect at the origin reads the points in world space; one Point Source publishes all of them.
            auto* effect = SpawnLibera(world, package, FVector::ZeroVector);
            auto* source = NewObject<ULiberaPointSourceComponent>(effect->GetOwner());
            source->SharedName = TEXT("LiberaComparison/Fountains");
            source->RegisterComponent();
            source->SetWorldPoints(points);
            source->Publish();
        }
    }

    void Clear()
    {
        for (auto& component : NiagaraComponents)
            if (auto* niagara = component.Get()) niagara->DestroyComponent();
        for (auto& actor : Spawned)
            if (auto* value = actor.Get()) value->Destroy();
        NiagaraComponents.Reset();
        LiberaComponents.Reset();
        Spawned.Reset();
    }

    int64 Particles() const
    {
        auto total = int64{};
        for (const auto& component : NiagaraComponents)
            if (auto* niagara = component.Get()) total += NiagaraParticles(*niagara);
        for (const auto& component : LiberaComponents)
            if (auto* effect = component.Get())
            {
                auto logical = 0, primitives = 0, opaque = 0, batches = 0, particles = 0, allocated = 0;
                auto bytes = uint64{};
                effect->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, particles, allocated, bytes);
                total += particles;
            }
        return total;
    }

    void Finish()
    {
        auto lines = FString(TEXT("column,count,live_per_fountain,libera,frames,live_particles,game_ms,render_ms,gpu_ms,frame_ms,")
                             TEXT("game_median_ms,render_median_ms,gpu_median_ms,worker_threads\n"));
        const auto workers = FTaskGraphInterface::Get().GetNumWorkerThreads();
        for (const auto& result : Results)
            lines += FString::Printf(TEXT("%s,%d,%d,%s,%d,%lld,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d\n"), ColumnName(result.Config.Column),
                                     result.Config.Count, result.Config.Live,
                                     result.Config.Column == EColumn::Niagara || result.Config.Column == EColumn::Empty
                                         ? TEXT("-") : result.Config.bAfter ? TEXT("after") : TEXT("before"),
                                     result.Frames, result.Particles, result.Game, result.Render, result.Gpu, result.Frame,
                                     result.GameMedian, result.RenderMedian, result.GpuMedian, workers);
        IFileManager::Get().MakeDirectory(*Output, true);
        FFileHelper::SaveStringToFile(lines, *FPaths::Combine(Output, TEXT("unreal-scaling.csv")));
        UE_LOG(LogTemp, Display, TEXT("Scaling: done, %d configurations, written to %s"), Results.Num(), *Output);
        RequestEngineExit(TEXT("LIBERA FX scaling comparison done"));
    }

    bool Tick(float)
    {
        auto* world = World();
        if (!world || !world->HasBegunPlay()) return true;
        const auto now = world->GetTimeSeconds();
        switch (Phase)
        {
        case EPhase::Setup:
        {
            // A fixed camera at the origin looking along +X, so every column draws the same view.
            auto* controller = UGameplayStatics::GetPlayerController(world, 0);
            auto* camera = world->SpawnActor<ACameraActor>(FVector::ZeroVector, FRotator::ZeroRotator);
            if (controller && camera) controller->SetViewTarget(camera);
            if (auto* variable = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"))) variable->Set(0, ECVF_SetByCode);
            if (auto* variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))) variable->Set(0, ECVF_SetByCode);
            Phase = EPhase::Spawn;
            return true;
        }
        case EPhase::Spawn:
            if (Index >= Configs.Num())
            {
                Finish();
                return false;
            }
            SetLibera(Configs[Index].bAfter);
            Spawn(*world, Configs[Index]);
            PhaseStart = now;
            Phase = EPhase::Warm;
            return true;
        case EPhase::Warm:
            if (now - PhaseStart < WarmSeconds) return true;
            Game.Reset();
            Render.Reset();
            Gpu.Reset();
            Frames.Reset();
            ParticleSum = 0;
            Frame = 0;
            Phase = EPhase::Sample;
            SampleCommand(*world, TEXT("LiberaScalingSampleStartCmd="));
            return true;
        case EPhase::Sample:
        {
            // The engine's own times of the last frame, as stat unit shows them.
            Game.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
            Render.Add(FPlatformTime::ToMilliseconds(GRenderThreadTime));
            Gpu.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
            Frames.Add(FApp::GetDeltaTime() * 1000.0);
            if (Frame % 30 == 0) ParticleSum += Particles();
            if (++Frame < SampleFrames) return true;
            SampleCommand(*world, TEXT("LiberaScalingSampleEndCmd="));
            auto result = FResult{Configs[Index]};
            const auto mean = [](const TArray<double>& values) {
                auto sum = 0.0;
                for (const auto value : values) sum += value;
                return values.IsEmpty() ? 0.0 : sum / values.Num();
            };
            result.Game = mean(Game);
            result.Render = mean(Render);
            result.Gpu = mean(Gpu);
            result.Frame = mean(Frames);
            result.GameMedian = Median(Game);
            result.RenderMedian = Median(Render);
            result.GpuMedian = Median(Gpu);
            result.Frames = Frame;
            result.Particles = ParticleSum / ((SampleFrames + 29) / 30);
            Results.Add(result);
            UE_LOG(LogTemp, Display, TEXT("Scaling: %s, N=%d x ~%d live, LIBERA %s: %lld live particles, ms per frame: game %.3f, ")
                   TEXT("render %.3f, GPU %.3f (frame %.3f); medians %.3f / %.3f / %.3f"), ColumnName(result.Config.Column),
                   result.Config.Count, result.Config.Live, result.Config.bAfter ? TEXT("after") : TEXT("before"),
                   result.Particles, result.Game, result.Render, result.Gpu, result.Frame, result.GameMedian,
                   result.RenderMedian, result.GpuMedian);
            Clear();
            PhaseStart = now;
            Phase = EPhase::Settle;
            return true;
        }
        case EPhase::Settle:
            if (now - PhaseStart < 1.0) return true;
            ++Index;
            Phase = EPhase::Spawn;
            return true;
        default:
            return false;
        }
    }
};

FRunner* GRunner = nullptr;

void StartScaling(const TArray<FString>&)
{
    if (GRunner) return;
    GRunner = new FRunner();
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), GRunner->Fixtures))
    {
        UE_LOG(LogTemp, Error, TEXT("Scaling: pass -LiberaComparisonFixtures=<Tests --engine-comparison-fixtures output>"));
        return;
    }
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonOutput="), GRunner->Output))
        GRunner->Output = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LiberaComparison"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingWarmSeconds="), GRunner->WarmSeconds);
    FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingFrames="), GRunner->SampleFrames);
    auto counts = FString(TEXT("10,100,500"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingCounts="), counts, false);
    TArray<FString> parts;
    counts.ParseIntoArray(parts, TEXT(","));
    // -LiberaScalingColumns=niagara,effects,points and -LiberaScalingLive=1,1000 pick a part of the run.
    auto columns = FString(TEXT("niagara,effects,points"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingColumns="), columns, false);
    auto lives = FString(TEXT("1,1000"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaScalingLive="), lives, false);
    TArray<FString> liveParts;
    lives.ParseIntoArray(liveParts, TEXT(","));
    TArray<int32> liveCounts;
    for (const auto& part : liveParts) liveCounts.Add(FCString::Atoi(*part));
    const auto niagara = columns.Contains(TEXT("niagara")), effects = columns.Contains(TEXT("effects")),
               pointColumn = columns.Contains(TEXT("points"));
    GRunner->Configs.Add({EColumn::Empty, 0, 0, true});
    for (const auto live : liveCounts)
        for (const auto& part : parts)
        {
            const auto count = FCString::Atoi(*part);
            if (niagara) GRunner->Configs.Add({EColumn::Niagara, count, live, true});
            for (const auto after : {false, true})
            {
                if (effects) GRunner->Configs.Add({EColumn::Effects, count, live, after});
                if (pointColumn) GRunner->Configs.Add({EColumn::Points, count, live, after});
            }
        }
    GRunner->Configs.Add({EColumn::Empty, 0, 0, true});
    GRunner->Start();
}

FAutoConsoleCommand GScalingCommand(TEXT("libera.Comparison.Scaling"),
    TEXT("#256: Niagara against LIBERA FX (N effects; 1 effect + points) at N = 10/100/500 in this game; writes unreal-scaling.csv."),
    FConsoleCommandWithArgsDelegate::CreateStatic(&StartScaling));
} // namespace
} // namespace LiberaScalingComparison
