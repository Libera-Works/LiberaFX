// LiberaFxEffect limits and costs (#128, docs/design/limits-and-costs.md). After each frame the player reports
// what only Godot knows to the host (GPU particle slots and bytes, fluid bytes, ribbon vertices, CPU instances) and
// adds the counts it makes itself (fluids dropped by the memory cap, render data builds skipped as not visible).
// get_statistics() returns the host's statistics with every counter and the limit behind it. Godot reports
// no GPU time per effect: RenderingDevice timestamps cover whole frames (limit gpu-time-per-effect).
#include "LiberaFxGodotPlayer.h"
#include "../Gpu/LiberaFxGodotGpuDrawBox.h"
#include "../Renderer/LiberaFxGodotLodViews.h"
#include "../Renderer/LiberaFxGodotSharedMaterials.h"

#include "liberafx/engine/Host/LbStatistics.h"

#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace liberafx::godot_adapter {

void LiberaFxEffect::report_statistics(liberafx::SpawnableHost& host)
{
    auto engine = EngineStatistics{};
    auto visibilitySkips = std::uint64_t{}, fluidDrops = std::uint64_t{}, spawnDrops = std::uint64_t{};
    if (playback_ && playback_->renderer)
    {
        auto vertices = std::uint64_t{}, records = std::uint64_t{}, skips = std::uint64_t{};
        playback_->renderer->engineCounts(vertices, records, skips);
        engine.vertices = vertices;
        engine.instances = records;
        visibilitySkips += skips;
    }
    if (playback_ && playback_->gpu)
    {
        playback_->gpu->costs(engine.gpuCapacity, engine.gpuBytes, fluidDrops, spawnDrops);
        auto built = std::int64_t{}, skipped = std::int64_t{}, skipping = std::int64_t{};
        playback_->gpu->drawVisibilityTotals(built, skipped, skipping);
        visibilitySkips += skipped > 0 ? static_cast<std::uint64_t>(skipped) : 0u;
    }
    host.reportEngineStatistics(engine);
    // The renderers count since this playback began; the host keeps the sum, so add only what is new.
    if (visibilitySkips < reportedVisibilitySkips_) reportedVisibilitySkips_ = 0;
    if (fluidDrops < reportedFluidDrops_) reportedFluidDrops_ = 0;
    if (spawnDrops < reportedSpawnDrops_) reportedSpawnDrops_ = 0;
    static_cast<void>(host.addEngineCount(StatisticsCounter::VisibilitySkips, visibilitySkips - reportedVisibilitySkips_));
    static_cast<void>(host.addEngineCount(StatisticsCounter::FluidDrops, fluidDrops - reportedFluidDrops_));
    static_cast<void>(host.addEngineCount(StatisticsCounter::GpuEventSpawns, spawnDrops - reportedSpawnDrops_));
    reportedVisibilitySkips_ = visibilitySkips;
    reportedFluidDrops_ = fluidDrops;
    reportedSpawnDrops_ = spawnDrops;

    // #192: why a Point Set is empty, once for each effect: a player that plays the same package does not tell it again.
    for (auto text = std::string{}; host.nextPointSetMessage(text);)
    {
        static auto told = std::set<std::pair<std::int64_t, std::string>>{};
        const auto effect = playback_ ? godot::Variant(playback_->package).hash() : std::int64_t{};
        if (told.emplace(effect, text).second)
            godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": ", godot::String::utf8(text.c_str()));
    }

    // #109: warn once per counter when this effect first drops work; it keeps running. The warning names the limit.
    auto counters = decltype(EffectStatistics::counters){};
    if (host.counters(counters) != Result::Ok) return;
    for (auto index = std::size_t{}; index < counters.size(); ++index)
    {
        const auto& entry = limits::kLbCounters[index];
        if (counters[index] == 0 || std::string_view(entry.kind) == "skip" || index >= 16 ||
            (reportedDrops_ & (1u << index)))
            continue;
        reportedDrops_ |= static_cast<uint16_t>(1u << index);
        if (warnGroupLimit(host, static_cast<StatisticsCounter>(index))) continue;
        const auto* limit = findLimit(entry.limit);
        godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": ", entry.title, ": ",
            static_cast<int64_t>(counters[index]),
            limit ? godot::String(" [limit ") + limit->id + ": " + limitClassName(limit->limitClass) + "]" : godot::String());
    }
}

// #376: names the Spawnable Group that left instances out, its limit and the setting; false for another counter.
bool LiberaFxEffect::warnGroupLimit(const liberafx::SpawnableHost& host, StatisticsCounter counter) const
{
    const auto memory = counter == StatisticsCounter::GroupMemoryRejects;
    auto report = InstanceLimitReport{};
    if ((!memory && counter != StatisticsCounter::GroupInstanceRejects) ||
        host.instanceLimitReport(memory, report) != Result::Ok)
        return false;
    const auto name = groupName(host, report);
    godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": the Spawnable Group '", name,
        "' left out ", static_cast<int64_t>(report.rejected), memory ? " new instance(s), over its memory limit of " : " new instance(s), over its limit of ",
        static_cast<int64_t>(memory ? report.limit / 1024 : report.limit), memory ? " KiB. " : " live instances. ",
        "Check its Life Time against how often it is spawned, and groups inside groups. ",
        memory ? "If you need that much, raise memory_budget_bytes_per_template on the effect, or memoryPerTemplateKiB in the platform profile, whose value goes first."
        : report.limit < kLbMaxInstancesPerGroup ? "The limit is lowered by max_active_per_template on the effect, or by maxActivePerTemplate in the platform profile, whose value goes first."
        : "A group can not run more.");
    return true;
}

// With its owners, "Rocket / Burst"; the id when the package has no name for it.
godot::String LiberaFxEffect::groupName(const liberafx::SpawnableHost& host, const liberafx::InstanceLimitReport& report)
{
    auto name = std::string{};
    if (host.groupName(report.containerId.data(), name) != Result::Ok) return uuidString(report.containerId.data());
    return godot::String::utf8(name.c_str(), static_cast<int64_t>(name.size()));
}

godot::Dictionary LiberaFxEffect::get_prepared_pool_statistics()
{
    auto result = godot::Dictionary{};
    if (!is_inside_tree()) return result;
    auto* world = shared_world();
    if (!world) return result;
    const auto stats = world->prepared.stats();
    result["pools"] = static_cast<int64_t>(stats.pools);
    result["hosts"] = static_cast<int64_t>(stats.hosts);
    result["active"] = static_cast<int64_t>(stats.active);
    result["idle"] = static_cast<int64_t>(stats.available);
    result["growths"] = static_cast<int64_t>(stats.growths);
    result["exhausted"] = static_cast<int64_t>(stats.exhausted);
    result["reserved_bytes"] = static_cast<int64_t>(stats.reservedBytes);
    result["memory_budget_bytes"] = static_cast<int64_t>(std::min<std::uint64_t>(stats.memoryBudgetBytes, INT64_MAX));
    result["trimmed"] = static_cast<int64_t>(stats.trimmed);
    result["peak_hosts"] = static_cast<int64_t>(stats.peakHosts);
    result["peak_active"] = static_cast<int64_t>(stats.peakActive);
    return result;
}

bool LiberaFxEffect::trim_prepared_pools(int64_t keep)
{
    if (!is_inside_tree()) return false;
    auto* world = shared_world();
    if (!world) return false;
    return world->prepared.trim(static_cast<std::size_t>(std::max<int64_t>(keep, 0))) == Result::Ok;
}

void LiberaFxEffect::set_measure_draw_boxes(bool measure)
{
    drawBoxLog_ = measure ? std::make_shared<gpu_detail::GpuDrawBoxLog>() : nullptr;
}

godot::Array LiberaFxEffect::get_draw_boxes() const
{
    return drawBoxLog_ ? gpu_detail::drawBoxes(*drawBoxLog_) : godot::Array{};
}

godot::String LiberaFxEffect::get_preview_report() const
{
    auto text = failureReport_;
    if (const auto* host = valueHost(); text.empty() && host && host->previewReport(Result::Ok, text) != Result::Ok) text.clear();
    return godot::String::utf8(text.c_str(), static_cast<int64_t>(text.size()));
}

godot::Dictionary LiberaFxEffect::get_statistics() const
{
    auto result = godot::Dictionary{};
    const auto* host = valueHost();
    if (!host) return result;
    auto statistics = EffectStatistics{};
    auto systems = std::vector<SystemStatistics>{};
    if (host->statistics(statistics, &systems) != Result::Ok) return result;
    const auto milliseconds = [](std::uint64_t ns) { return static_cast<double>(ns) / 1e6; };
    result["advance_count"] = static_cast<int64_t>(statistics.advanceCount);
    result["cpu_ms_last"] = milliseconds(statistics.advanceLastNs);
    result["cpu_ms_max"] = milliseconds(statistics.advanceMaxNs);
    result["cpu_ms_average"] = statistics.advanceCount ? milliseconds(statistics.advanceTotalNs) / statistics.advanceCount : 0.0;
    // #251: what the shared effect world orders this effect by (compiled weight, measured smoothed ms; 0 = none yet).
    result["schedule_weight"] = static_cast<int64_t>(statistics.scheduleWeight);
    result["schedule_ms"] = milliseconds(statistics.scheduleCostNs);
    result["cpu_particles"] = static_cast<int64_t>(statistics.cpuParticles);
    result["cpu_capacity"] = static_cast<int64_t>(statistics.cpuCapacity);
    result["cpu_bytes"] = static_cast<int64_t>(statistics.cpuBytes);
    result["gpu_capacity"] = static_cast<int64_t>(statistics.engine.gpuCapacity);
    result["gpu_bytes"] = static_cast<int64_t>(statistics.engine.gpuBytes);
    result["gpu_time_ms"] = statistics.engine.gpuTimeValid ? milliseconds(statistics.engine.gpuTimeNs) : -1.0;
    result["vertices"] = static_cast<int64_t>(statistics.engine.vertices);
    result["instances"] = static_cast<int64_t>(statistics.engine.instances);
    // #285: rendering cameras past the reserved LOD view layers (they draw no camera-dependent or LOD limited draw).
    result["cameras_without_view_layer"] = static_cast<int64_t>(lod_views::camerasWithoutLayer());
    // #386: GPU Model draws that run every slot's vertices, not only the live ones, because their mesh has LODs.
    result["lod_models_drawing_capacity"] = static_cast<int64_t>(playback_ && playback_->gpu ? playback_->gpu->lodModelsDrawingCapacity() : 0);
    auto unmerged = playback_ && playback_->renderer ? playback_->renderer->unmerged() : godot::PackedStringArray{}; // #300
    if (playback_ && playback_->gpu)
        for (const auto& line : playback_->gpu->unreadParameters())
            if (!unmerged.has(line)) unmerged.append(line);
    result["unmerged"] = unmerged;
    // #302: the project renderers this effect names and nobody registered; their draws are left out.
    result["missing_renderers"] = playback_ && playback_->renderer ? playback_->renderer->missingRenderers() : godot::PackedStringArray{};
    // #326: the project's node packs whose shader functions run, and whether these changed since the export.
    auto packs = godot::Array{};
    if (playback_ && playback_->gpu)
        for (const auto& pack : playback_->gpu->nodePacks())
        {
            auto item = godot::Dictionary{};
            item["id"] = godot::String::utf8(pack.id.c_str());
            item["exported_version"] = godot::String::utf8(pack.exported.c_str());
            item["version"] = godot::String::utf8(pack.running.c_str());
            item["changed"] = pack.changed;
            packs.append(item);
        }
    result["node_packs"] = packs;
    // #300: material and prepared model copies LIBERA FX holds over every effect: one per template, not per effect.
    result["shared_materials"] = static_cast<int64_t>(shared_materials::count());
    // #263: the per-frame limit of valued signal firings (the counter signalValueRejects counts those past it).
    result["signal_values_per_frame"] = static_cast<int64_t>(host->valuedSignalFiringsPerFrame());
    // #376: the Spawnable Group that left most instances out, at each kind of limit (none while everything fits).
    auto groups = godot::Array{};
    for (const auto memory : {false, true})
    {
        auto report = InstanceLimitReport{};
        if (host->instanceLimitReport(memory, report) != Result::Ok) continue;
        auto item = godot::Dictionary{};
        item["id"] = uuidString(report.containerId.data());
        item["name"] = groupName(*host, report);
        item["rejected"] = static_cast<int64_t>(report.rejected);
        item["limit"] = static_cast<int64_t>(std::min<std::uint64_t>(report.limit, INT64_MAX));
        item["memory"] = memory;
        groups.append(item);
    }
    result["group_limits"] = groups;
    auto list = godot::Array{};
    for (const auto& system : systems)
    {
        auto item = godot::Dictionary{};
        item["system_id"] = uuidString(system.id.data());
        item["scopes"] = static_cast<int64_t>(system.scopes);
        item["particles"] = static_cast<int64_t>(system.particles);
        item["capacity"] = static_cast<int64_t>(system.capacity);
        item["bytes"] = static_cast<int64_t>(system.bytes);
        item["dropped_spawns"] = static_cast<int64_t>(system.droppedSpawns);
        item["dropped_events"] = static_cast<int64_t>(system.droppedEvents);
        item["dropped_signals"] = static_cast<int64_t>(system.droppedSignals);
        list.append(item);
    }
    result["systems"] = list;
    auto counters = godot::Dictionary{};
    for (auto index = std::size_t{}; index < statistics.counters.size(); ++index)
    {
        const auto& entry = limits::kLbCounters[index];
        auto item = godot::Dictionary{};
        item["value"] = static_cast<int64_t>(statistics.counters[index]);
        item["kind"] = entry.kind;
        item["limit"] = entry.limit;
        const auto* limit = findLimit(entry.limit);
        item["limit_class"] = limit ? limitClassName(limit->limitClass) : "";
        counters[entry.id] = item;
    }
    result["counters"] = counters;
    return result;
}

} // namespace liberafx::godot_adapter
