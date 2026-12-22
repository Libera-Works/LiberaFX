// Engine comparison (#144): instance lifecycle and per-instance overhead, Niagara CPU Fountain against the
// LIBERA FX mirror. Every measured region is wrapped in a named trace scope ("LiberaComparison.*") so an
// Unreal Insights trace (-trace=cpu,frame,task -statnamedevents) can attribute all-thread work to it; the
// test also writes its own wall-clock samples (min / median / p95 / max).
//
// Benchmark.LiberaComparison.Fountain.Lifecycle   cold first spawn, warm spawn with and without pooling, first
//                                        simulated frame, deactivate + destroy / return to pool, burst of
//                                        100 instances in one frame, memory per instance
// Benchmark.LiberaComparison.Fountain.Instances   per-frame cost of 1 / 10 / 100 / 1000 instances x ~10 particles
//
// Arguments as Benchmark.LiberaComparison.Fountain.Timing (-LiberaComparisonFixtures, -LiberaComparisonOutput).

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/ParticlePerfStatsManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderingThread.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace LiberaFountainLifecycle
{
namespace
{
constexpr auto kDelta = 1.0f / 60.0f;

struct FSamples
{
    std::vector<double> Values;
    void Add(double value) { Values.push_back(value); }
    FString Row(const FString& engine, const FString& name, const FString& unit) const
    {
        if (Values.empty()) return FString::Printf(TEXT("%s,%s,%s,0,,,,,"), *engine, *name, *unit);
        auto sorted = Values;
        std::sort(sorted.begin(), sorted.end());
        auto sum = 0.0;
        for (const auto value : sorted) sum += value;
        const auto at = [&](double q) { return sorted[std::min(sorted.size() - 1, std::size_t(q * (sorted.size() - 1) + .5))]; };
        return FString::Printf(TEXT("%s,%s,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f"), *engine, *name, *unit, int32(sorted.size()),
            sorted.front(), at(.5), at(.95), sorted.back(), sum / sorted.size());
    }
};

double NowMs() { return FPlatformTime::Seconds() * 1000.0; }
double PrivateBytes() { return double(FPlatformMemory::GetStats().UsedVirtual); }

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

double TickWorld(UWorld& world)
{
    const auto start = NowMs();
    // The tick manager runs a tick function at most once per GFrameCounter; these frames all run inside one engine
    // frame, so advance it as the engine loop does, or every tick function (Niagara's world manager included) runs once.
    ++GFrameCounter;
    FParticlePerfStatsManager::Tick();
    world.Tick(LEVELTICK_All, kDelta);
    world.SendAllEndOfFrameUpdates();
    return NowMs() - start;
}

double EmptyTickMs(UWorld& world, int32 frames)
{
    for (auto frame = 0; frame < 30; ++frame) TickWorld(world);
    auto total = 0.0;
    for (auto frame = 0; frame < frames; ++frame) total += TickWorld(world);
    return total / frames;
}

UNiagaraComponent* Spawn(UWorld& world, UNiagaraSystem& system, ENCPoolMethod pooling, const FVector& location)
{
    return UNiagaraFunctionLibrary::SpawnSystemAtLocation(&world, &system, location, FRotator::ZeroRotator,
        FVector::OneVector, false, true, pooling, false);
}

void Release(UNiagaraComponent* component, ENCPoolMethod pooling)
{
    component->DeactivateImmediate();
    if (pooling == ENCPoolMethod::ManualRelease) component->ReleaseToPool();
    else component->DestroyComponent();
}

struct FLibera
{
    liberafx::SpawnablePackage Package;
    liberafx::SpawnableHostOptions Options;
    bool Load(const FString& file, bool batching)
    {
        auto bytes = TArray<uint8>{};
        if (!FFileHelper::LoadFileToArray(bytes, *file)) return false;
        Options.cpuParticleBatching = batching;
        return liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), Package) == liberafx::Result::Ok;
    }
};

UNiagaraSystem* LoadSystem(FAutomationTestBase& test, const TCHAR* name)
{
    auto* system = LoadObject<UNiagaraSystem>(nullptr, *FString::Printf(TEXT("/Game/LiberaComparison/%s.%s"), name, name));
    if (test.TestNotNull(name, system)) system->WaitForCompilationComplete();
    return system;
}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFountainLifecycleTest, "Benchmark.LiberaComparison.Fountain.Lifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFountainLifecycleTest::RunTest(const FString&)
{
    using namespace LiberaFountainLifecycle;
    auto fixtures = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), fixtures)) { AddError(TEXT("Pass -LiberaComparisonFixtures=<dir>.")); return false; }
    auto* system = LoadSystem(*this, TEXT("NS_LiberaFountain_Sim1k"));
    if (!system) return false;
    auto rows = TArray<FString>{};
    rows.Add(TEXT("engine,measure,unit,samples,min,median,p95,max,mean"));
    constexpr auto kIterations = 100;
    {
        auto* world = CreateWorld(TEXT("LiberaComparisonLifecycle"));
        if (!TestNotNull(TEXT("Lifecycle world"), world)) return false;
        ON_SCOPE_EXIT { DestroyWorld(world); };
        const auto empty = EmptyTickMs(*world, 120);
        // Cold: the first instance this process ever creates of the (already loaded and compiled) system.
        {
            TRACE_CPUPROFILER_EVENT_SCOPE_STR("Benchmark.LiberaComparison.Niagara.ColdSpawn");
            FSamples spawn, first;
            const auto start = NowMs();
            auto* component = Spawn(*world, *system, ENCPoolMethod::None, FVector::ZeroVector);
            spawn.Add(NowMs() - start);
            first.Add(TickWorld(*world) - empty);
            rows.Add(spawn.Row(TEXT("niagara"), TEXT("cold first spawn call (asset loaded and compiled)"), TEXT("ms")));
            rows.Add(first.Row(TEXT("niagara"), TEXT("cold first simulated frame above empty world"), TEXT("ms")));
            Release(component, ENCPoolMethod::None);
            TickWorld(*world);
        }
        for (const auto pooling : {ENCPoolMethod::None, ENCPoolMethod::ManualRelease})
        {
            const auto label = pooling == ENCPoolMethod::None ? FString(TEXT("no pool")) : FString(TEXT("pool"));
            if (pooling == ENCPoolMethod::ManualRelease)
            {
                // Fill the pool once, so every measured spawn is served from it.
                auto primed = TArray<UNiagaraComponent*>{};
                for (auto index = 0; index < kIterations; ++index) primed.Add(Spawn(*world, *system, pooling, FVector::ZeroVector));
                TickWorld(*world);
                for (auto* component : primed) Release(component, pooling);
                TickWorld(*world);
            }
            TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*(TEXT("Benchmark.LiberaComparison.Niagara.WarmSpawn.") + label));
            FSamples spawn, first, release;
            for (auto index = 0; index < kIterations; ++index)
            {
                auto start = NowMs();
                auto* component = Spawn(*world, *system, pooling, FVector::ZeroVector);
                spawn.Add(NowMs() - start);
                first.Add(TickWorld(*world) - empty);
                start = NowMs();
                Release(component, pooling);
                release.Add(NowMs() - start);
                TickWorld(*world);
            }
            rows.Add(spawn.Row(TEXT("niagara"), TEXT("warm spawn call, ") + label, TEXT("ms")));
            rows.Add(first.Row(TEXT("niagara"), TEXT("first simulated frame above empty world, ") + label, TEXT("ms")));
            rows.Add(release.Row(TEXT("niagara"), TEXT("deactivate + ") + FString(pooling == ENCPoolMethod::None ? TEXT("destroy") : TEXT("release to pool")), TEXT("ms")));
        }
        // Burst: 100 instances in one frame; the spawn calls and the frame that simulates them.
        for (const auto pooling : {ENCPoolMethod::None, ENCPoolMethod::ManualRelease})
        {
            const auto label = pooling == ENCPoolMethod::None ? FString(TEXT("no pool")) : FString(TEXT("pool"));
            TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*(TEXT("Benchmark.LiberaComparison.Niagara.Burst100.") + label));
            FSamples calls, frame, next;
            for (auto burst = 0; burst < 10; ++burst)
            {
                auto components = TArray<UNiagaraComponent*>{};
                const auto start = NowMs();
                for (auto index = 0; index < 100; ++index) components.Add(Spawn(*world, *system, pooling, FVector(index * 10.0, 0, 0)));
                calls.Add(NowMs() - start);
                frame.Add(TickWorld(*world) - empty);
                next.Add(TickWorld(*world) - empty);
                for (auto* component : components) Release(component, pooling);
                TickWorld(*world);
            }
            rows.Add(calls.Row(TEXT("niagara"), TEXT("burst of 100 instances: spawn calls, ") + label, TEXT("ms")));
            rows.Add(frame.Row(TEXT("niagara"), TEXT("burst of 100 instances: first frame above empty, ") + label, TEXT("ms")));
            rows.Add(next.Row(TEXT("niagara"), TEXT("burst of 100 instances: second frame above empty, ") + label, TEXT("ms")));
        }
        // Memory: 100 instances just spawned (0 particles), then after 4 s (about 1,000 particles each).
        {
            CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
            const auto before = PrivateBytes();
            auto components = TArray<UNiagaraComponent*>{};
            for (auto index = 0; index < 100; ++index) components.Add(Spawn(*world, *system, ENCPoolMethod::None, FVector(index * 10.0, 0, 0)));
            const auto spawned = PrivateBytes();
            for (auto frame = 0; frame < 240; ++frame) TickWorld(*world);
            const auto running = PrivateBytes();
            auto particles = 0;
            if (auto controller = components[0]->GetSystemInstanceController(); controller && controller->GetSystemInstance_Unsafe())
                for (const auto& emitter : controller->GetSystemInstance_Unsafe()->GetEmitters()) particles += emitter->GetNumParticles();
            rows.Add(FString::Printf(TEXT("niagara,memory per instance at 0 particles (process private bytes / 100),bytes,1,,,,,%.0f"), (spawned - before) / 100));
            rows.Add(FString::Printf(TEXT("niagara,memory per instance at %d particles (process private bytes / 100),bytes,1,,,,,%.0f"), particles, (running - before) / 100));
            for (auto* component : components) Release(component, ENCPoolMethod::None);
            TickWorld(*world);
        }
    }
    for (const auto batching : {true, false})
    {
        auto libera = FLibera{};
        if (!TestTrue(TEXT("LIBERA FX 1k fixture"), libera.Load(FPaths::Combine(fixtures, TEXT("engine-fountain-sim-1k.lfxp")), batching))) return false;
        const auto engine = FString(batching ? TEXT("libera-automatic") : TEXT("libera-interpreter"));
        {
            FSamples create, first, destroy;
            for (auto index = 0; index < kIterations; ++index)
            {
                TRACE_CPUPROFILER_EVENT_SCOPE_STR("LiberaComparison.Libera.FreshHost");
                auto host = std::unique_ptr<liberafx::SpawnableHost>{};
                auto start = NowMs();
                if (liberafx::SpawnableHost::create(libera.Package, libera.Options, host) != liberafx::Result::Ok) { AddError(TEXT("create")); return false; }
                create.Add(NowMs() - start);
                start = NowMs();
                host->advance(0, 0);
                host->advance(kDelta, kDelta);
                first.Add(NowMs() - start);
                start = NowMs();
                host.reset();
                destroy.Add(NowMs() - start);
            }
            rows.Add(create.Row(engine, TEXT("warm spawn call, no pool (SpawnableHost::create)"), TEXT("ms")));
            rows.Add(first.Row(engine, TEXT("first simulated frame, no pool (advance 0 + one step)"), TEXT("ms")));
            rows.Add(destroy.Row(engine, TEXT("destroy (host released)"), TEXT("ms")));
        }
        {
            auto poolOptions = liberafx::SpawnableHostPoolOptions{};
            poolOptions.capacity = 128;
            poolOptions.preparationWorkers = 1;
            poolOptions.host = libera.Options;
            auto pool = std::unique_ptr<liberafx::SpawnableHostPool>{};
            auto start = NowMs();
            if (liberafx::SpawnableHostPool::create(libera.Package, poolOptions, pool) != liberafx::Result::Ok) { AddError(TEXT("pool")); return false; }
            rows.Add(FString::Printf(TEXT("%s,pool preparation for 128 instances (loading time; 1 worker),ms,1,,,,,%.4f"), *engine, NowMs() - start));
            FSamples acquire, first, release, burst, burstFirst;
            for (auto index = 0; index < kIterations; ++index)
            {
                TRACE_CPUPROFILER_EVENT_SCOPE_STR("LiberaComparison.Libera.PooledHost");
                auto lease = liberafx::SpawnableHostLease{};
                auto* host = static_cast<liberafx::SpawnableHost*>(nullptr);
                start = NowMs();
                pool->acquire(lease, host);
                acquire.Add(NowMs() - start);
                start = NowMs();
                host->advance(0, 0);
                host->advance(kDelta, kDelta);
                first.Add(NowMs() - start);
                start = NowMs();
                pool->release(lease);
                release.Add(NowMs() - start);
            }
            for (auto round = 0; round < 10; ++round)
            {
                TRACE_CPUPROFILER_EVENT_SCOPE_STR("LiberaComparison.Libera.Burst100");
                auto leases = std::vector<liberafx::SpawnableHostLease>(100);
                auto hosts = std::vector<liberafx::SpawnableHost*>(100);
                start = NowMs();
                for (auto index = 0; index < 100; ++index) pool->acquire(leases[index], hosts[index]);
                burst.Add(NowMs() - start);
                start = NowMs();
                for (auto* host : hosts) { host->advance(0, 0); host->advance(kDelta, kDelta); }
                burstFirst.Add(NowMs() - start);
                for (const auto& lease : leases) pool->release(lease);
            }
            rows.Add(acquire.Row(engine, TEXT("warm spawn call, pool (acquire)"), TEXT("ms")));
            rows.Add(first.Row(engine, TEXT("first simulated frame, pool"), TEXT("ms")));
            rows.Add(release.Row(engine, TEXT("release to pool"), TEXT("ms")));
            rows.Add(burst.Row(engine, TEXT("burst of 100 instances: acquire calls, pool"), TEXT("ms")));
            rows.Add(burstFirst.Row(engine, TEXT("burst of 100 instances: first frame, pool"), TEXT("ms")));
        }
        if (batching)
        {
            const auto before = PrivateBytes();
            auto hosts = std::vector<std::unique_ptr<liberafx::SpawnableHost>>(100);
            for (auto& host : hosts) liberafx::SpawnableHost::create(libera.Package, libera.Options, host);
            const auto created = PrivateBytes();
            for (auto frame = 0; frame <= 240; ++frame)
                for (auto& host : hosts) host->advance(frame * double(kDelta), frame ? kDelta : 0);
            const auto running = PrivateBytes();
            auto statistics = liberafx::EffectStatistics{};
            hosts[0]->statistics(statistics);
            rows.Add(FString::Printf(TEXT("%s,memory per instance at 0 particles (process private bytes / 100),bytes,1,,,,,%.0f"), *engine, (created - before) / 100));
            rows.Add(FString::Printf(TEXT("%s,memory per instance at %llu particles (process private bytes / 100),bytes,1,,,,,%.0f"), *engine,
                statistics.cpuParticles, (running - before) / 100));
            rows.Add(FString::Printf(TEXT("%s,particle storage reported by the host (capacity %llu),bytes,1,,,,,%llu"), *engine,
                statistics.cpuCapacity, statistics.cpuBytes));
        }
    }
    const auto file = FPaths::Combine(OutputDirectory(), TEXT("unreal-fountain-lifecycle.csv"));
    FFileHelper::SaveStringArrayToFile(rows, *file);
    for (const auto& row : rows) AddInfo(row);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFountainInstancesTest, "Benchmark.LiberaComparison.Fountain.Instances",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFountainInstancesTest::RunTest(const FString&)
{
    using namespace LiberaFountainLifecycle;
    auto fixtures = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), fixtures)) { AddError(TEXT("Pass -LiberaComparisonFixtures=<dir>.")); return false; }
    auto* system = LoadSystem(*this, TEXT("NS_LiberaFountain_Sim10"));
    if (!system) return false;
    auto frames = 300;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFrames="), frames);
    auto rows = TArray<FString>{};
    rows.Add(TEXT("engine,measure,unit,samples,min,median,p95,max,mean"));
    for (const auto count : {1, 10, 100, 1000})
    {
        auto* world = CreateWorld(TEXT("LiberaComparisonInstances"));
        if (!TestNotNull(TEXT("Instances world"), world)) return false;
        ON_SCOPE_EXIT { DestroyWorld(world); };
        const auto empty = EmptyTickMs(*world, frames);
        auto components = TArray<UNiagaraComponent*>{};
        for (auto index = 0; index < count; ++index) components.Add(Spawn(*world, *system, ENCPoolMethod::None, FVector((index % 40) * 20.0, (index / 40) * 20.0, 0)));
        for (auto frame = 0; frame < 300; ++frame) TickWorld(*world);
        auto particles = 0;
        for (auto* component : components)
            if (auto controller = component->GetSystemInstanceController(); controller && controller->GetSystemInstance_Unsafe())
                for (const auto& emitter : controller->GetSystemInstance_Unsafe()->GetEmitters()) particles += emitter->GetNumParticles();
        FSamples frame;
        {
            TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("Benchmark.LiberaComparison.Niagara.Instances.%d"), count));
            for (auto index = 0; index < frames; ++index) frame.Add(TickWorld(*world) - empty);
        }
        rows.Add(frame.Row(TEXT("niagara"), FString::Printf(TEXT("%d instances (%d particles): world frame above empty"), count, particles), TEXT("ms")));
    }
    for (const auto batching : {true, false})
    {
        auto libera = FLibera{};
        if (!TestTrue(TEXT("LIBERA FX 10-particle fixture"), libera.Load(FPaths::Combine(fixtures, TEXT("engine-fountain-sim-10.lfxp")), batching))) return false;
        for (const auto count : {1, 10, 100, 1000})
        {
            auto hosts = std::vector<std::unique_ptr<liberafx::SpawnableHost>>(count);
            for (auto& host : hosts) liberafx::SpawnableHost::create(libera.Package, libera.Options, host);
            for (auto& host : hosts) host->advance(0, 0);
            auto time = 0.0;
            for (auto frame = 1; frame <= 300; ++frame) { time += kDelta; for (auto& host : hosts) host->advance(time, kDelta); }
            FSamples frame;
            {
                TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("LiberaComparison.Libera.Instances.%d"), count));
                for (auto index = 0; index < frames; ++index)
                {
                    time += kDelta;
                    const auto start = NowMs();
                    for (auto& host : hosts) host->advance(time, kDelta);
                    frame.Add(NowMs() - start);
                }
            }
            auto statistics = liberafx::EffectStatistics{};
            auto particles = std::uint64_t{};
            for (auto& host : hosts) { host->statistics(statistics); particles += statistics.cpuParticles; }
            rows.Add(frame.Row(batching ? TEXT("libera-automatic") : TEXT("libera-interpreter"),
                FString::Printf(TEXT("%d instances (%llu particles): advance all hosts, one thread"), count, particles), TEXT("ms")));
        }
    }
    const auto file = FPaths::Combine(OutputDirectory(), TEXT("unreal-fountain-instances.csv"));
    FFileHelper::SaveStringArrayToFile(rows, *file);
    for (const auto& row : rows) AddInfo(row);
    return true;
}
