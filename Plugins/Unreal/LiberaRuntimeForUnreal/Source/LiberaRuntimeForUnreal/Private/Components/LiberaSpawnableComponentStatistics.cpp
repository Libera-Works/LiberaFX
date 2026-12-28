// ULiberaSpawnableComponent limits and costs (#128, docs/design/limits-and-costs.md). After each frame the component
// reports what only Unreal knows to the host (GPU particle slots, CPU instances and render bytes) and the render data
// builds skipped as not visible, warns once per counter with the limit behind it, and feeds the LiberaFX stat group
// ("stat LiberaFX"). GPU time is engine-wide ("stat gpu": LiberaFX GPU Simulate, Render Graph, Fluid 3D); per effect
// GPU time is not measured (limit gpu-time-per-effect).
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "LiberaSpawnableAsset.h"
#include "Render/LiberaCompilingMaterials.h"
#include "Render/LiberaSharedMaterials.h"

#include "Stats/Stats.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <string>

DECLARE_STATS_GROUP(TEXT("LiberaFX"), STATGROUP_LiberaFX, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT(TEXT("Effects"), STAT_LiberaFxEffects, STATGROUP_LiberaFX);
DECLARE_FLOAT_COUNTER_STAT(TEXT("CPU advance (ms)"), STAT_LiberaFxCpuMs, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("CPU particles"), STAT_LiberaFxCpuParticles, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("CPU particle KiB"), STAT_LiberaFxCpuKiB, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("GPU particle slots"), STAT_LiberaFxGpuCapacity, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("GPU particle KiB"), STAT_LiberaFxGpuKiB, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("Instances submitted"), STAT_LiberaFxInstances, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("Work dropped or skipped"), STAT_LiberaFxDrops, STATGROUP_LiberaFX);
// #493: set, not summed: the materials of every effect.
DECLARE_DWORD_COUNTER_STAT(TEXT("Materials still compiling"), STAT_LiberaFxCompiling, STATGROUP_LiberaFX);
// #153: the world's prepared pools (set, not summed: every component reports the same world).
DECLARE_DWORD_COUNTER_STAT(TEXT("Prepared hosts"), STAT_LiberaFxPreparedHosts, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("Prepared hosts idle"), STAT_LiberaFxPreparedIdle, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("Prepared host KiB"), STAT_LiberaFxPreparedKiB, STATGROUP_LiberaFX);
DECLARE_DWORD_COUNTER_STAT(TEXT("Prepared acquires refused"), STAT_LiberaFxPreparedExhausted, STATGROUP_LiberaFX);

static FGuid LiberaGroupId(const liberafx::InstanceLimitReport& report)
{
    auto id = FGuid{};
    FGuid::ParseExact(BytesToHex(report.containerId.data(), 16), EGuidFormats::Digits, id);
    return id;
}

// With its owners, "Rocket / Burst"; the id when the package has no name for it.
static FString LiberaGroupName(const liberafx::SpawnableHost& host, const liberafx::InstanceLimitReport& report)
{
    auto name = std::string{};
    if (host.groupName(report.containerId.data(), name) != liberafx::Result::Ok)
        return LiberaGroupId(report).ToString(EGuidFormats::DigitsWithHyphensLower);
    return UTF8_TO_TCHAR(name.c_str());
}

void ULiberaSpawnableComponent::ApplyGroupLimits(liberafx::SpawnableHostOptions& options) const
{
    if (MaxActivePerTemplate > 0) options.maxActivePerTemplate = FMath::Min(static_cast<std::size_t>(MaxActivePerTemplate), liberafx::kLbMaxInstancesPerGroup);
    if (MemoryBudgetBytesPerTemplate > 0)
        options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(FMath::Max<int64>(1024, MemoryBudgetBytesPerTemplate));
}

// #376: names the Spawnable Group that left instances out, its limit and the setting; false for another counter.
bool ULiberaSpawnableComponent::WarnGroupLimit(const liberafx::SpawnableHost& host, liberafx::StatisticsCounter counter) const
{
    const auto memory = counter == liberafx::StatisticsCounter::GroupMemoryRejects;
    auto report = liberafx::InstanceLimitReport{};
    if ((!memory && counter != liberafx::StatisticsCounter::GroupInstanceRejects) ||
        host.instanceLimitReport(memory, report) != liberafx::Result::Ok)
        return false;
    const auto name = LiberaGroupName(host, report);
    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX %s: the Spawnable Group '%s' left out %llu new instance(s), over its %s of %llu %s. ")
        TEXT("Check its Life Time against how often it is spawned, and groups inside groups. %s"), *GetPathName(), *name, uint64(report.rejected),
        memory ? TEXT("memory limit") : TEXT("limit"), uint64(memory ? report.limit / 1024 : report.limit),
        memory ? TEXT("KiB") : TEXT("live instances"),
        memory ? TEXT("If you need that much, raise Memory Budget Bytes Per Template on the component, or memoryPerTemplateKiB in the platform profile, whose value goes first.")
        : report.limit < liberafx::kLbMaxInstancesPerGroup
            ? TEXT("The limit is lowered by Max Active Per Template on the component, or by maxActivePerTemplate in the platform profile, whose value goes first.")
            : TEXT("A group can not run more."));
    return true;
}

void ULiberaSpawnableComponent::ReportStatistics(liberafx::SpawnableHost& host)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto engine = liberafx::EngineStatistics{};
    auto visibilitySkips = uint64{}, spawnDrops = uint64{};
    if (RenderState)
    {
        auto logical = 0, primitives = 0, opaque = 0, cpuBatches = 0, liveCpu = 0, allocated = 0;
        auto submitted = uint64{};
        RenderState->GetNativeRenderSubmissionStats(logical, primitives, opaque, cpuBatches, liveCpu, allocated, submitted);
        engine.instances = uint64(FMath::Max(liveCpu, 0));
        engine.renderBytes = submitted;
        RenderState->GpuCapacity(engine.gpuCapacity);
        engine.gpuBytes = engine.gpuCapacity * liberafx::gpu::kLbGpuParticleStrideBytes;
        auto built = int64{}, skipped = int64{};
        auto skipping = 0;
        RenderState->GetDrawVisibility(built, skipped, skipping);
        visibilitySkips = uint64(FMath::Max<int64>(skipped, 0));
        spawnDrops = RenderState->GpuEventSpawnDrops();
    }
    host.reportEngineStatistics(engine);
    // The render state counts since playback began; the host keeps the sum, so add only what is new.
    if (visibilitySkips < ReportedVisibilitySkips) ReportedVisibilitySkips = 0;
    static_cast<void>(host.addEngineCount(liberafx::StatisticsCounter::VisibilitySkips, visibilitySkips - ReportedVisibilitySkips));
    ReportedVisibilitySkips = visibilitySkips;
    if (spawnDrops < ReportedSpawnDrops) ReportedSpawnDrops = 0;
    static_cast<void>(host.addEngineCount(liberafx::StatisticsCounter::GpuEventSpawns, spawnDrops - ReportedSpawnDrops));
    ReportedSpawnDrops = spawnDrops;

#if WITH_EDITOR
    // #493: nothing is drawn with a material whose shaders are not there yet: say it. Four times a second is enough.
    constexpr auto kLbCompilingSeconds = 0.25;
    if (const auto now = FPlatformTime::Seconds(); RenderState && now - CompilingChecked >= kLbCompilingSeconds)
    {
        CompilingChecked = now;
        auto materials = TArray<UMaterialInterface*>{};
        RenderState->GetCompilingMaterials(materials);
        LiberaCompilingMaterials::Report(materials, *this);
        [[maybe_unused]] const auto compiling = LiberaCompilingMaterials::Update();
        SET_DWORD_STAT(STAT_LiberaFxCompiling, uint32(compiling));
    }
#endif

    // #192: why a Point Set is empty, once for each effect asset until it is imported again.
    for (auto text = std::string{}; host.nextPointSetMessage(text);)
        if (const auto message = FString(UTF8_TO_TCHAR(text.c_str())); !Package || Package->TellOnce(message))
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX %s: %s"), *GetPathNameSafe(Package), *message);

    // #257: only the counters every frame (no allocation); the full statistics only while stats are collected.
    auto counters = decltype(liberafx::EffectStatistics::counters){};
    if (host.counters(counters) != liberafx::Result::Ok) return;
    auto drops = uint64{};
    for (auto index = size_t{}; index < counters.size(); ++index)
    {
        const auto& entry = liberafx::limits::kLbCounters[index];
        drops += counters[index];
        // #109: warn once per counter when this effect first drops or truncates work; it keeps running.
        if (counters[index] == 0 || FCStringAnsi::Strcmp(entry.kind, "skip") == 0 || index >= 16 ||
            (ReportedDrops & (1u << index)))
            continue;
        ReportedDrops |= uint16(1u << index);
        if (WarnGroupLimit(host, static_cast<liberafx::StatisticsCounter>(index))) continue;
        const auto* limit = liberafx::findLimit(entry.limit);
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX %s: %s: %llu [limit %s: %s]"), *GetPathName(), ANSI_TO_TCHAR(entry.title),
            counters[index], ANSI_TO_TCHAR(entry.limit),
            limit ? ANSI_TO_TCHAR(liberafx::limitClassName(limit->limitClass)) : TEXT(""));
    }
#if STATS
    if (!FThreadStats::IsCollectingData()) return;
    auto statistics = liberafx::EffectStatistics{};
    if (host.statistics(statistics) != liberafx::Result::Ok) return;
    INC_DWORD_STAT(STAT_LiberaFxEffects);
    INC_FLOAT_STAT_BY(STAT_LiberaFxCpuMs, float(double(statistics.advanceLastNs) / 1e6));
    INC_DWORD_STAT_BY(STAT_LiberaFxCpuParticles, uint32(statistics.cpuParticles));
    INC_DWORD_STAT_BY(STAT_LiberaFxCpuKiB, uint32(statistics.cpuBytes / 1024));
    INC_DWORD_STAT_BY(STAT_LiberaFxGpuCapacity, uint32(engine.gpuCapacity));
    INC_DWORD_STAT_BY(STAT_LiberaFxGpuKiB, uint32(engine.gpuBytes / 1024));
    INC_DWORD_STAT_BY(STAT_LiberaFxInstances, uint32(engine.instances));
    INC_DWORD_STAT_BY(STAT_LiberaFxDrops, uint32(drops));
    const auto prepared = LiberaSharedEffects::PreparedStats(GetWorld());
    SET_DWORD_STAT(STAT_LiberaFxPreparedHosts, uint32(prepared.hosts));
    SET_DWORD_STAT(STAT_LiberaFxPreparedIdle, uint32(prepared.available));
    SET_DWORD_STAT(STAT_LiberaFxPreparedKiB, uint32(prepared.reservedBytes / 1024));
    SET_DWORD_STAT(STAT_LiberaFxPreparedExhausted, uint32(prepared.exhausted));
#else
    static_cast<void>(drops);
#endif
}

bool ULiberaSpawnableComponent::GetPreparedPoolStatistics(FLiberaPreparedPoolStatistics& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Out = FLiberaPreparedPoolStatistics{};
    auto* world = GetWorld();
    if (!world || !world->IsGameWorld()) return false;
    const auto prepared = LiberaSharedEffects::PreparedStats(world);
    Out.Pools = int32(prepared.pools);
    Out.Hosts = int64(prepared.hosts);
    Out.Active = int64(prepared.active);
    Out.Idle = int64(prepared.available);
    Out.Growths = int64(prepared.growths);
    Out.Exhausted = int64(prepared.exhausted);
    Out.ReservedBytes = int64(prepared.reservedBytes);
    Out.MemoryBudgetBytes = int64(FMath::Min<uint64>(prepared.memoryBudgetBytes, uint64(MAX_int64)));
    Out.Trimmed = int64(prepared.trimmed);
    Out.PeakHosts = int64(prepared.peakHosts);
    Out.PeakActive = int64(prepared.peakActive);
    return true;
}

bool ULiberaSpawnableComponent::ReadStatisticsCounters(TMap<FString, uint64>& Counters, uint32& SignalValuesPerFrame) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost()) return false;
    auto counters = decltype(liberafx::EffectStatistics::counters){};
    if (NativeHost()->counters(counters) != liberafx::Result::Ok) return false;
    for (auto index = size_t{}; index < counters.size(); ++index)
        Counters.FindOrAdd(ANSI_TO_TCHAR(liberafx::limits::kLbCounters[index].id)) += counters[index];
    SignalValuesPerFrame = NativeHost()->valuedSignalFiringsPerFrame();
    return true;
}

void ULiberaSpawnableComponent::ReadGroupLimits(TArray<FLiberaGroupLimit>& Groups) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost()) return;
    for (const auto memory : {false, true})
    {
        auto report = liberafx::InstanceLimitReport{};
        if (NativeHost()->instanceLimitReport(memory, report) != liberafx::Result::Ok) continue;
        const auto id = LiberaGroupId(report);
        if (auto* known = Groups.FindByPredicate([&](const FLiberaGroupLimit& group) { return group.Id == id && group.bMemory == memory; }))
            known->Rejected += int64(report.rejected);
        else
        {
            auto& group = Groups.AddDefaulted_GetRef();
            group.Id = id;
            group.Name = LiberaGroupName(*NativeHost(), report);
            group.Rejected = int64(report.rejected);
            group.Limit = int64(FMath::Min<uint64>(report.limit, uint64(MAX_int64)));
            group.bMemory = memory;
        }
    }
}

FString ULiberaSpawnableComponent::GetPreviewReport() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto text = std::string{};
    if (!KeptReport.IsEmpty() || !NativeHost() || NativeHost()->previewReport(liberafx::Result::Ok, text) != liberafx::Result::Ok) return KeptReport;
    return UTF8_TO_TCHAR(text.c_str());
}

bool ULiberaSpawnableComponent::GetStatistics(FLiberaEffectStatistics& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Out = FLiberaEffectStatistics{};
    if (!NativeHost()) return false;
    auto statistics = liberafx::EffectStatistics{};
    if (NativeHost()->statistics(statistics) != liberafx::Result::Ok) return false;
    const auto milliseconds = [](uint64 ns) { return double(ns) / 1e6; };
    Out.AdvanceCount = int64(statistics.advanceCount);
    Out.CpuMsLast = milliseconds(statistics.advanceLastNs);
    Out.CpuMsMax = milliseconds(statistics.advanceMaxNs);
    Out.CpuMsAverage = statistics.advanceCount ? milliseconds(statistics.advanceTotalNs) / double(statistics.advanceCount) : 0.0;
    Out.ScheduleWeight = int64(statistics.scheduleWeight);
    Out.ScheduleMs = milliseconds(statistics.scheduleCostNs);
    Out.Systems = int32(statistics.systems);
    Out.CpuParticles = int64(statistics.cpuParticles);
    Out.CpuCapacity = int64(statistics.cpuCapacity);
    Out.CpuBytes = int64(statistics.cpuBytes);
    Out.GpuCapacity = int64(statistics.engine.gpuCapacity);
    Out.GpuBytes = int64(statistics.engine.gpuBytes);
    Out.Instances = int64(statistics.engine.instances);
    Out.RenderBytes = int64(statistics.engine.renderBytes);
    if (RenderState) RenderState->GetNotDrawn(Out.NotDrawn); // #285
    if (RenderState) RenderState->GetUnmerged(Out.Unmerged); // #300
    if (RenderState) // #493
    {
        auto materials = TArray<UMaterialInterface*>{};
        RenderState->GetCompilingMaterials(materials);
        for (const auto* material : materials) Out.CompilingMaterials.Add(material->GetPathName());
    }
    if (RenderState) RenderState->GetMissingRenderers(Out.MissingRenderers); // #302
    Out.SharedMaterials = LiberaSharedMaterials::Count();
    ReadGroupLimits(Out.GroupLimits); // #376
    for (auto index = size_t{}; index < statistics.counters.size(); ++index)
    {
        const auto& entry = liberafx::limits::kLbCounters[index];
        auto& counter = Out.Counters.AddDefaulted_GetRef();
        counter.Id = ANSI_TO_TCHAR(entry.id);
        counter.Value = int64(statistics.counters[index]);
        counter.Kind = ANSI_TO_TCHAR(entry.kind);
        counter.Limit = ANSI_TO_TCHAR(entry.limit);
        const auto* limit = liberafx::findLimit(entry.limit);
        counter.LimitClass = limit ? ANSI_TO_TCHAR(liberafx::limitClassName(limit->limitClass)) : TEXT("");
    }
    return true;
}
