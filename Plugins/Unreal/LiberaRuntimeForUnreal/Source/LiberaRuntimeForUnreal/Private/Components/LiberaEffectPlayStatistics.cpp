// FLiberaEffectPlay limits and costs (#128, docs/design/limits-and-costs.md). When somebody reads the statistics, and else as
// often as Core says (SpawnableHost::takeStatisticsTurn), the component reports what only Unreal knows to the host (GPU
// particle slots, CPU instances and render bytes) and the render data builds skipped as not visible. At Core's turns it warns
// once per counter with the limit behind it. It feeds the LiberaFX stat group in every frame while that is collected
// ("stat LiberaFX"). GPU time is engine-wide ("stat gpu": LiberaFX GPU Simulate, Render Graph, Fluid 3D); per effect
// GPU time is not measured (limit gpu-time-per-effect).
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaEffectPlayPrivate.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEditorServices.h"
#include "Render/LiberaSharedMaterials.h"

#include "Stats/Stats.h"
#include "liberafx/engine/Host/LbStatistics.h"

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

void FLiberaEffectPlay::ApplyGroupLimits(liberafx::SpawnableHostOptions& options) const
{
    if (Effect().MaxActivePerTemplate > 0) options.maxActivePerTemplate = FMath::Min(static_cast<std::size_t>(Effect().MaxActivePerTemplate), liberafx::kLbMaxInstancesPerGroup);
    if (Effect().MemoryBudgetBytesPerTemplate > 0)
        options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(FMath::Max<int64>(1024, Effect().MemoryBudgetBytesPerTemplate));
}

// #376: names the Spawnable Group that left instances out, its limit and the setting; false for another counter.
bool FLiberaEffectPlay::WarnGroupLimit(const liberafx::SpawnableHost& host, liberafx::StatisticsCounter counter) const
{
    const auto memory = counter == liberafx::StatisticsCounter::GroupMemoryRejects;
    auto report = liberafx::InstanceLimitReport{};
    if ((!memory && counter != liberafx::StatisticsCounter::GroupInstanceRejects) ||
        host.instanceLimitReport(memory, report) != liberafx::Result::Ok)
        return false;
    const auto name = LiberaGroupName(host, report);
    const auto text = liberafx::instanceLimitText(report, TCHAR_TO_UTF8(*name),
        memory ? "Memory Budget Bytes Per Template on the component" : "Max Active Per Template on the component");
    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX %s: %s"), *Effect().GetPathName(), UTF8_TO_TCHAR(text.c_str()));
    return true;
}

void FLiberaEffectPlay::ReportStatistics(liberafx::SpawnableHost& host)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    TellCompiling(); // the engine compiles by the clock of the PC, also while the effect stands still
#if STATS
    const auto collecting = FThreadStats::IsCollectingData();
#else
    constexpr auto collecting = false;
#endif
    if (!host.takeStatisticsTurn() && !collecting) return;
    CollectStatistics(host);
    [[maybe_unused]] const auto drops = TellLosses(host);
#if STATS
    if (!collecting) return;
    auto statistics = liberafx::EffectStatistics{};
    if (host.statistics(statistics) != liberafx::Result::Ok) return;
    INC_DWORD_STAT(STAT_LiberaFxEffects);
    INC_FLOAT_STAT_BY(STAT_LiberaFxCpuMs, float(double(statistics.advanceLastNs) / 1e6));
    INC_DWORD_STAT_BY(STAT_LiberaFxCpuParticles, uint32(statistics.cpuParticles));
    INC_DWORD_STAT_BY(STAT_LiberaFxCpuKiB, uint32(statistics.cpuBytes / 1024));
    INC_DWORD_STAT_BY(STAT_LiberaFxGpuCapacity, uint32(statistics.engine.gpuCapacity));
    INC_DWORD_STAT_BY(STAT_LiberaFxGpuKiB, uint32(statistics.engine.gpuBytes / 1024));
    INC_DWORD_STAT_BY(STAT_LiberaFxInstances, uint32(statistics.engine.instances));
    INC_DWORD_STAT_BY(STAT_LiberaFxDrops, uint32(drops));
    const auto prepared = LiberaSharedEffects::PreparedStats(GetWorld());
    SET_DWORD_STAT(STAT_LiberaFxPreparedHosts, uint32(prepared.hosts));
    SET_DWORD_STAT(STAT_LiberaFxPreparedIdle, uint32(prepared.available));
    SET_DWORD_STAT(STAT_LiberaFxPreparedKiB, uint32(prepared.reservedBytes / 1024));
    SET_DWORD_STAT(STAT_LiberaFxPreparedExhausted, uint32(prepared.exhausted));
#endif
}

void FLiberaEffectPlay::TellLastLosses()
{
    auto* host = NativeHost();
    if (!host || !RenderState) return;
    CollectStatistics(*host);
    TellLosses(*host);
}

void FLiberaEffectPlay::CollectStatistics(liberafx::SpawnableHost& host) const
{
    auto engine = liberafx::EngineStatistics{};
    auto visibilitySkips = uint64{}, spawnDrops = uint64{};
    if (RenderState)
    {
        auto logical = 0, primitives = 0, opaque = 0, cpuBatches = 0, liveCpu = 0, allocated = 0;
        auto submitted = uint64{};
        RenderState->GetNativeRenderSubmissionStats(logical, primitives, opaque, cpuBatches, liveCpu, allocated, submitted);
        engine.instances = uint64(FMath::Max(liveCpu, 0));
        engine.renderBytes = submitted;
        RenderState->GpuCapacity(engine.gpuCapacity, engine.gpuBytes);
        auto built = int64{}, skipped = int64{};
        auto skipping = 0;
        RenderState->GetDrawVisibility(built, skipped, skipping);
        visibilitySkips = uint64(FMath::Max<int64>(skipped, 0));
        spawnDrops = RenderState->GpuEventSpawnDrops();
        RenderState->ReportFluidsLeftOut(host);
    }
    host.reportEngineStatistics(engine);
    // The render state counts since playback began; the host keeps the sum, so add only what is new.
    if (visibilitySkips < ReportedVisibilitySkips) ReportedVisibilitySkips = 0;
    static_cast<void>(host.addEngineCount(liberafx::StatisticsCounter::VisibilitySkips, visibilitySkips - ReportedVisibilitySkips));
    ReportedVisibilitySkips = visibilitySkips;
    if (spawnDrops < ReportedSpawnDrops) ReportedSpawnDrops = 0;
    static_cast<void>(host.addEngineCount(liberafx::StatisticsCounter::GpuEventSpawns, spawnDrops - ReportedSpawnDrops));
    ReportedSpawnDrops = spawnDrops;
}

void FLiberaEffectPlay::TellCompiling()
{
    // #493: nothing is drawn with a material whose shaders are not there yet: say it. Four times a second is enough, and
    // only while there is something to find: the engine takes some 0.2 ms to say whether one material compiles.
    constexpr auto kLbCompilingSeconds = 0.25;
    auto* editor = ILiberaEditorServices::Get();
    if (const auto now = editor ? FPlatformTime::Seconds() : 0; editor && RenderState && now - CompilingChecked >= kLbCompilingSeconds && editor->IsAnyCompiling())
    {
        CompilingChecked = now;
        auto materials = TArray<UMaterialInterface*>{};
        RenderState->GetCompilingMaterials(materials);
        [[maybe_unused]] const auto compiling = editor->ReportCompiling(materials, Effect());
        SET_DWORD_STAT(STAT_LiberaFxCompiling, uint32(compiling));
    }
}

uint64 FLiberaEffectPlay::TellLosses(liberafx::SpawnableHost& host)
{
    // #192: why a Point Set is empty, once for each effect asset until it is imported again.
    for (auto text = std::string{}; host.nextPointSetMessage(text);)
        if (const auto message = FString(UTF8_TO_TCHAR(text.c_str())); !Package || Package->TellOnce(message))
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX %s: %s"), *GetPathNameSafe(Package), *message);

    // #257: only the counters (no allocation); the full statistics only while stats are collected.
    auto counters = decltype(liberafx::EffectStatistics::counters){};
    if (host.counters(counters) != liberafx::Result::Ok) return 0;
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
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX %s: %s: %llu [limit %s: %s]"), *Effect().GetPathName(), ANSI_TO_TCHAR(entry.title),
            counters[index], ANSI_TO_TCHAR(entry.limit),
            limit ? ANSI_TO_TCHAR(liberafx::limitClassName(limit->limitClass)) : TEXT(""));
    }
    return drops;
}

bool FLiberaEffectPlay::ReadStatisticsCounters(TMap<FString, uint64>& Counters, uint32& SignalValuesPerFrame) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost()) return false;
    CollectStatistics(*NativeHost());
    auto counters = decltype(liberafx::EffectStatistics::counters){};
    if (NativeHost()->counters(counters) != liberafx::Result::Ok) return false;
    for (auto index = size_t{}; index < counters.size(); ++index)
        Counters.FindOrAdd(ANSI_TO_TCHAR(liberafx::limits::kLbCounters[index].id)) += counters[index];
    SignalValuesPerFrame = NativeHost()->valuedSignalFiringsPerFrame();
    return true;
}

void FLiberaEffectPlay::ReadGroupLimits(TArray<FLiberaGroupLimit>& Groups) const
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

FString FLiberaEffectPlay::GetPreviewReport() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto text = std::string{};
    if (!KeptReport.IsEmpty() || !NativeHost() || NativeHost()->previewReport(liberafx::Result::Ok, text) != liberafx::Result::Ok) return KeptReport;
    return UTF8_TO_TCHAR(text.c_str());
}

bool FLiberaEffectPlay::GetStatistics(FLiberaEffectStatistics& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    Out = FLiberaEffectStatistics{};
    if (!NativeHost()) return false;
    CollectStatistics(*NativeHost());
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
    Out.SharedMaterials = LiberaSharedMaterials::Live().Num();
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
