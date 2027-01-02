// #128 limits and costs: the statistics C ABI (liberafx/Statistics.h).
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"
#include "liberafx/engine/Host/LbStatistics.h"

#include <algorithm>
#include <cstring>
#include <vector>

using namespace liberafx::interop_detail;

static_assert(LIBERA_STATISTICS_COUNTER_COUNT == liberafx::limits::kLbCounterCount,
    "LIBERA_STATISTICS_* must follow the counters of Editor/Assets/Limits/Limits.json");
static_assert(LIBERA_STATISTICS_COUNTER_COUNT <= LIBERA_STATISTICS_COUNTER_SLOTS, "grow the counter slots");
static_assert(sizeof(LiberaEffectStatistics) == 320, "LiberaEffectStatistics layout is ABI");
static_assert(sizeof(LiberaSystemStatistics) == 144, "LiberaSystemStatistics layout is ABI");
static_assert(LIBERA_CPU_BATCH_FALLBACK_COUNT == static_cast<int>(liberafx::CpuBatchFallback::Count), "CpuBatchFallback is ABI");
static_assert(sizeof(LiberaEngineStatistics) == 56, "LiberaEngineStatistics layout is ABI");

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_counters(
    LiberaSpawnableHostHandle host, uint64_t* counters, uint32_t capacity, uint32_t* count) {
  if (!count || (capacity && !counters)) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto values = decltype(liberafx::EffectStatistics::counters){};
    const auto status = native->counters(values);
    if (status != liberafx::Result::Ok) return toLiberaResult(status);
    *count = LIBERA_STATISTICS_COUNTER_COUNT;
    std::copy_n(values.begin(), std::min<std::size_t>(capacity, values.size()), counters);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_statistics(
    LiberaSpawnableHostHandle host, LiberaEffectStatistics* statistics) {
  if (!statistics || statistics->structSize < 8) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto values = liberafx::EffectStatistics{};
    const auto status = native->statistics(values);
    if (status != liberafx::Result::Ok) return toLiberaResult(status);
    auto out = LiberaEffectStatistics{};
    out.systems = values.systems;
    out.scopes = values.scopes;
    out.counterCount = LIBERA_STATISTICS_COUNTER_COUNT;
    out.cpuParticles = values.cpuParticles;
    out.cpuCapacity = values.cpuCapacity;
    out.cpuBytes = values.cpuBytes;
    out.advanceCount = values.advanceCount;
    out.advanceLastNs = values.advanceLastNs;
    out.advanceMaxNs = values.advanceMaxNs;
    out.advanceTotalNs = values.advanceTotalNs;
    out.gpuCapacity = values.engine.gpuCapacity;
    out.gpuBytes = values.engine.gpuBytes;
    out.gpuTimeNs = values.engine.gpuTimeNs;
    out.vertices = values.engine.vertices;
    out.renderBytes = values.engine.renderBytes;
    out.instances = values.engine.instances;
    out.gpuTimeValid = values.engine.gpuTimeValid ? 1u : 0u;
    std::copy(values.counters.begin(), values.counters.end(), out.counters);
    out.scheduleWork = values.scheduleWork;
    out.scheduleWeight = values.scheduleWeight;
    out.scheduleCostNs = values.scheduleCostNs;
    out.groupFallback = static_cast<uint8_t>(values.instanceGroups.fallback);
    out.groupLanes = static_cast<uint8_t>(std::min<std::uint32_t>(values.instanceGroups.lanes, 255));
    out.groupWorlds = values.instanceGroups.worlds;
    std::copy(values.instanceGroups.node.begin(), values.instanceGroups.node.end(), out.groupFallbackNode);
    out.groups = values.instanceGroups.groups;
    out.serialGroups = values.instanceGroups.serialGroups;
    const auto bytes = std::min<uint32_t>(statistics->structSize, sizeof(out));
    out.structSize = bytes;
    std::memcpy(statistics, &out, bytes);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_cost_timing(LiberaSpawnableHostHandle host, uint32_t on) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    native->setCostTiming(on != 0);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cost_timing(
    LiberaSpawnableHostHandle host, LiberaCostTiming* costTiming) {
  if (!costTiming || costTiming->structSize < 8) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    const auto values = native->costTiming();
    auto out = LiberaCostTiming{};
    out.frames = values.frames;
    out.totalNs = values.totalNs;
    out.particlesNs = values.particlesNs;
    out.childrenNs = values.childrenNs;
    out.fieldTopologyNs = values.fieldTopologyNs;
    out.worldFieldsNs = values.worldFieldsNs;
    out.lingeringWindNs = values.lingeringWindNs;
    out.simulationFieldsNs = values.simulationFieldsNs;
    const auto bytes = std::min<uint32_t>(costTiming->structSize, sizeof(out));
    out.structSize = bytes;
    std::memcpy(costTiming, &out, bytes);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_system_statistics(
    LiberaSpawnableHostHandle host, void* systems, uint32_t stride, uint32_t capacity, uint32_t* count) {
  if (!count || (capacity && (!systems || stride < 24))) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto values = liberafx::EffectStatistics{};
    auto list = std::vector<liberafx::SystemStatistics>{};
    const auto status = native->statistics(values, &list);
    if (status != liberafx::Result::Ok) return toLiberaResult(status);
    *count = static_cast<uint32_t>(list.size());
    const auto bytes = std::min<uint32_t>(stride, sizeof(LiberaSystemStatistics));
    for (uint32_t index = 0; index < capacity && index < list.size(); ++index) {
      const auto& system = list[index];
      auto out = LiberaSystemStatistics{};
      out.structSize = bytes;
      out.scopes = system.scopes;
      std::copy(system.id.begin(), system.id.end(), out.systemId);
      out.particles = system.particles;
      out.capacity = system.capacity;
      out.bytes = system.bytes;
      out.droppedSpawns = system.droppedSpawns;
      out.droppedEvents = system.droppedEvents;
      out.droppedSignals = system.droppedSignals;
      out.spawnFallback = static_cast<uint8_t>(system.stages[0].fallback);
      out.updateFallback = static_cast<uint8_t>(system.stages[1].fallback);
      out.updateLanes = static_cast<uint8_t>(std::min<std::uint32_t>(system.stages[1].lanes, 255));
      std::copy(system.stages[0].node.begin(), system.stages[0].node.end(), out.spawnFallbackNode);
      std::copy(system.stages[1].node.begin(), system.stages[1].node.end(), out.updateFallbackNode);
      out.spawnBatchedRuns = system.stages[0].batchedRuns;
      out.spawnInterpretedRuns = system.stages[0].interpretedRuns;
      out.updateBatchedRuns = system.stages[1].batchedRuns;
      out.updateInterpretedRuns = system.stages[1].interpretedRuns;
      std::memcpy(static_cast<uint8_t*>(systems) + static_cast<std::size_t>(index) * stride, &out, bytes);
    }
    return LIBERA_OK;
  });
}

const char* LIBERA_INTEROP_CALL libera_cpu_batch_fallback_name(uint32_t fallback) {
  return fallback < static_cast<uint32_t>(liberafx::CpuBatchFallback::Count)
             ? liberafx::cpuBatchFallbackName(static_cast<liberafx::CpuBatchFallback>(fallback))
             : "unknown";
}

const char* LIBERA_INTEROP_CALL libera_cpu_group_fallback_name(uint32_t fallback) {
  return fallback < static_cast<uint32_t>(liberafx::CpuGroupFallback::Count)
             ? liberafx::cpuGroupFallbackName(static_cast<liberafx::CpuGroupFallback>(fallback))
             : "unknown";
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_take_statistics_turn(LiberaSpawnableHostHandle host, uint32_t* outNow) {
  if (!outNow) return LIBERA_INVALID_ARGUMENT;
  *outNow = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    *outNow = native->takeStatisticsTurn() ? 1u : 0u;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_report_engine_statistics(
    LiberaSpawnableHostHandle host, const LiberaEngineStatistics* values) {
  if (!values || values->structSize < 8) return LIBERA_INVALID_ARGUMENT;
  auto in = LiberaEngineStatistics{};
  std::memcpy(&in, values, std::min<uint32_t>(values->structSize, sizeof(in)));
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto report = liberafx::EngineStatistics{};
    report.gpuCapacity = in.gpuCapacity;
    report.gpuBytes = in.gpuBytes;
    report.gpuTimeNs = in.gpuTimeNs;
    report.vertices = in.vertices;
    report.renderBytes = in.renderBytes;
    report.instances = in.instances;
    report.gpuTimeValid = in.gpuTimeValid != 0;
    native->reportEngineStatistics(report);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_add_engine_count(
    LiberaSpawnableHostHandle host, uint32_t counter, uint64_t count) {
  if (counter >= LIBERA_STATISTICS_COUNTER_COUNT) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    return toLiberaResult(native->addEngineCount(static_cast<liberafx::StatisticsCounter>(counter), count));
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_left_out(
    LiberaSpawnableHostHandle host, uint32_t width, uint32_t height, uint32_t depth, uint64_t cap) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    using namespace liberafx::gpu;
    native->fluidLeftOut(depth != 0 ? FluidGridKey{FluidGridKind::Fluid3D, width, height, depth} : FluidGridKey{FluidGridKind::Fluid2D, width, height, 1}, cap);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_model_without_material(
    LiberaSpawnableHostHandle host, const char* mesh, uint32_t slot) {
  if (!mesh) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    native->modelWithoutMaterial(mesh, slot);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_held_back(
    LiberaSpawnableHostHandle host, uint32_t width, uint32_t height, uint32_t depth) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    using namespace liberafx::gpu;
    native->fluidHeldBack(depth != 0 ? FluidGridKey{FluidGridKind::Fluid3D, width, height, depth} : FluidGridKey{FluidGridKind::Fluid2D, width, height, 1});
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_limit_report(
    LiberaSpawnableHostHandle host, uint32_t memory, LiberaInstanceLimitReport* out) {
  if (!out || memory > 1) return LIBERA_INVALID_ARGUMENT;
  *out = {};
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto report = liberafx::InstanceLimitReport{};
    const auto result = native->instanceLimitReport(memory != 0, report);
    std::copy(report.containerId.begin(), report.containerId.end(), out->containerId);
    out->rejected = report.rejected;
    out->limit = report.limit;
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_instance_limit_text(const LiberaInstanceLimitReport* report, uint32_t memory,
    const char* group, const char* setting, char* text, uint32_t capacity, uint32_t* outBytes) {
  if (!report || !group || !setting || !outBytes || (!text && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
  *outBytes = 0;
  try {
    auto full = liberafx::InstanceLimitReport{};
    full.rejected = report->rejected;
    full.limit = report->limit;
    full.memory = memory != 0;
    const auto message = liberafx::instanceLimitText(full, group, setting);
    *outBytes = static_cast<uint32_t>(message.size());
    if (capacity != 0) text[message.copy(text, capacity - 1)] = '\0';
  }
  catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
  return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_preview_report(
    LiberaSpawnableHostHandle host, LiberaResult error, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount) {
  if (!outByteCount || (!destination && capacity) || error < 0 || error > 255) return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto text = std::string{};
    if (const auto result = native->previewReport(error == LIBERA_ARITHMETIC_OVERFLOW
            ? liberafx::Result::ArithmeticOverflow : static_cast<liberafx::Result>(error), text); result != liberafx::Result::Ok)
      return toLiberaResult(result);
    *outByteCount = text.size();
    if (!destination) return LIBERA_OK;
    if (capacity < text.size()) return LIBERA_INSUFFICIENT_WORK;
    std::copy(text.begin(), text.end(), destination);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_births(
    LiberaSpawnableHostHandle host, uint32_t burst, const uint8_t containerId[16], const uint8_t nodeId[16], double value, double* out) {
  if (!nodeId || !out || burst > 1) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    *out = native->gpuBirths(burst != 0, containerId, nodeId, value);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_group_name(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount) {
  if (!containerId || !outByteCount || (!destination && capacity)) return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto name = std::string{};
    if (const auto result = native->groupName(containerId, name); result != liberafx::Result::Ok) return toLiberaResult(result);
    *outByteCount = name.size();
    if (!destination) return LIBERA_OK;
    if (capacity < name.size()) return LIBERA_INSUFFICIENT_WORK;
    std::copy(name.begin(), name.end(), destination);
    return LIBERA_OK;
  });
}

uint32_t LIBERA_INTEROP_CALL libera_limit_count(void) { return liberafx::limits::kLbLimitCount; }

LiberaResult LIBERA_INTEROP_CALL libera_limit_info(
    uint32_t index, const char** id, uint32_t* limitClass, const char** title, const char** value) {
  if (index >= liberafx::limits::kLbLimitCount) return LIBERA_INVALID_ARGUMENT;
  const auto& entry = liberafx::limits::kLbLimits[index];
  if (id) *id = entry.id;
  if (limitClass) *limitClass = static_cast<uint32_t>(entry.limitClass);
  if (title) *title = entry.title;
  if (value) *value = entry.value;
  return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_statistics_counter_info(
    uint32_t counter, const char** id, const char** kind, const char** limit, uint8_t* engine) {
  if (counter >= liberafx::limits::kLbCounterCount) return LIBERA_INVALID_ARGUMENT;
  const auto& entry = liberafx::limits::kLbCounters[counter];
  if (id) *id = entry.id;
  if (kind) *kind = entry.kind;
  if (limit) *limit = entry.limit;
  if (engine) *engine = entry.engine ? 1 : 0;
  return LIBERA_OK;
}
