#include "LbInteropThreads.h"
#include <cstddef>
#include <cstring>
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbProjectNodes.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"

using namespace liberafx::interop_detail;

static auto heldPlan(std::shared_ptr<const liberafx::host::EffectPlan> plan, LiberaEffectPlanHandle *outPlan) -> LiberaResult {
  auto pools = liberafx::host::PreparedPools::of(plan);
  if (!pools) return LIBERA_OUT_OF_MEMORY;
  *outPlan = new LiberaEffectPlan{std::move(plan), std::move(pools)};
  return LIBERA_OK;
}

static auto createSpawnableHostWith(const uint8_t *bytes, uint64_t byteCount,
    liberafx::SpawnableHostOptions options, LiberaSpawnableHostHandle *outHost) -> LiberaResult {
  if (!outHost || !bytes || !byteCount ||
      byteCount > std::numeric_limits<std::size_t>::max())
    return LIBERA_INVALID_ARGUMENT;
  *outHost = 0;
  return guarded([&]() -> LiberaResult {
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394
    auto result = liberafx::host::processEffectPlans().get(bytes, static_cast<std::size_t>(byteCount), plan);
    if (result != liberafx::Result::Ok)
      return toLiberaResult(result);
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    const auto projectNodes = customNodeRegistry();
    if (projectNodes.policyCount && !projectNodes.policies)
        return LIBERA_INVALID_ARGUMENT;
    if (projectNodes.policyCount)
        options.customNodePolicies.assign(projectNodes.policies, projectNodes.policies + projectNodes.policyCount);
    result = liberafx::SpawnableHost::create(plan, options,
        projectNodes.descriptors, projectNodes.count, host);
    if (result != liberafx::Result::Ok)
      return toLiberaResult(result);
    if (!nextHandle)
      return LIBERA_INSUFFICIENT_WORK;
    const auto handle = nextHandle++;
    auto owner =
        NativeSpawnableHost{std::this_thread::get_id(), std::move(host)};
    owner.plan = std::move(plan);
    owner.host->setGlobalSender(handle); // #290
    reserveSpawnableHostHandles();
    spawnableHosts.emplace(handle, std::move(owner));
    *outHost = handle;
    return LIBERA_OK;
  });
}

static auto createSpawnableHost(
    const uint8_t *bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, LiberaSpawnableHostHandle *outHost) -> LiberaResult {
  if (memoryBudgetBytesPerTemplate > std::numeric_limits<std::size_t>::max())
    return LIBERA_INVALID_ARGUMENT;
  auto options = liberafx::SpawnableHostOptions{};
  if (maxActivePerTemplate) options.maxActivePerTemplate = maxActivePerTemplate; // #376: 0 = the default, as in _ex
  if (memoryBudgetBytesPerTemplate)
    options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(memoryBudgetBytesPerTemplate);
  options.eventCapacity = eventCapacity;
  options.instructionBudget = instructionBudget;
  return createSpawnableHostWith(bytes, byteCount, std::move(options), outHost);
}

auto liberafx::interop_detail::toHostOptions(const LiberaSpawnableHostOptions *configuration,
    liberafx::SpawnableHostOptions &options) -> LiberaResult {
  options = {};
  if (configuration) {
    const auto &c = *configuration;
    if (c.structSize != sizeof(c) || c.topologyBackend > 1 ||
        c.memoryBudgetBytesPerTemplate > std::numeric_limits<std::size_t>::max())
      return LIBERA_INVALID_ARGUMENT;
    if (c.maxActivePerTemplate) options.maxActivePerTemplate = c.maxActivePerTemplate;
    if (c.memoryBudgetBytesPerTemplate)
      options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(c.memoryBudgetBytesPerTemplate);
    if (c.eventCapacity) options.eventCapacity = c.eventCapacity;
    if (c.instructionBudget) options.instructionBudget = c.instructionBudget;
    options.cpuParticleBatching = c.cpuParticleBatching != 0;
    options.topologyBackend = static_cast<liberafx::TopologyBackend>(c.topologyBackend);
    options.rehearsal = c.rehearsal != 0;
    const auto threads = toThreads(c.lanes, reinterpret_cast<LiberaParallelFor>(c.parallelFor), c.parallelForUser,
                                   c.workerThreads, options.threads);
    if (threads != LIBERA_OK) return threads;
  }
  return LIBERA_OK;
}

static_assert(sizeof(LiberaSpawnableHostOptions) == (sizeof(void*) == 8 ? 64 : 56), "LiberaSpawnableHostOptions layout is ABI");

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create_ex(const uint8_t *bytes,
    uint64_t byteCount, const LiberaSpawnableHostOptions *configuration, LiberaSpawnableHostHandle *outHost) {
  if (outHost) *outHost = 0;
  auto options = liberafx::SpawnableHostOptions{};
  const auto converted = toHostOptions(configuration, options);
  if (converted != LIBERA_OK) return converted;
  return createSpawnableHostWith(bytes, byteCount, std::move(options), outHost);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create(
    const uint8_t *bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, LiberaSpawnableHostHandle *outHost) {
  return createSpawnableHost(bytes, byteCount, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
      eventCapacity, instructionBudget, outHost);
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_host_release(LiberaSpawnableHostHandle host) {
  return guarded([&]() -> LiberaResult {
    auto found = spawnableHosts.find(host);
    if (found == spawnableHosts.end())
      return LIBERA_INVALID_HANDLE;
    if (found->second.ownerThread != std::this_thread::get_id())
      return LIBERA_BUSY;
    if (found->second.playerOwned) return LIBERA_BUSY;
    if (found->second.poolOwner) return releasePooledSpawnableHost(host);
    spawnableHosts.erase(found);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_generation(
    LiberaSpawnableHostHandle host, uint64_t *generation) {
  if (!generation)
    return LIBERA_INVALID_ARGUMENT;
  *generation = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    *generation = findSpawnableHost(host)->debugGeneration();
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_attach(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t *container, LiberaGeneratorInstance instance,
    const char *invitation) {
#if defined(_WIN32)
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto &owner = spawnableHosts.at(host);
    if (owner.ownerThread != std::this_thread::get_id())
      return LIBERA_BUSY;
    if (owner.debug)
      return LIBERA_BUSY;
    if (generation != owner.get()->debugGeneration())
      return LIBERA_INVALID_HANDLE;
    auto scope = liberafx::SpawnableScope{};
    if (!readSpawnableScope(container ? 1 : 0, container, instance, scope))
      return LIBERA_INVALID_ARGUMENT;
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = owner.get()->debugTarget(scope, target);
    if (result != liberafx::Result::Ok)
      return toLiberaResult(result);
    auto debug = std::make_unique<NativeSpawnableDebug>(*owner.get(), target,
        liberafx::host::processEffectPlans().programIdentity(*owner.get()->plan()));
    result = owner.get()->setDebugHooks(target, debug->client.hooks());
    if (result != liberafx::Result::Ok)
      return toLiberaResult(result);
    debug->hooked = true;
    if (!debug->client.start(invitation))
      return LIBERA_INVALID_ARGUMENT;
    owner.debug = std::move(debug);
    return LIBERA_OK;
  });
#else
  (void)host;
  (void)generation;
  (void)container;
  (void)instance;
  (void)invitation;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_submit(
    LiberaSpawnableHostHandle host, uint8_t operation, double time,
    double frameDelta, const uint8_t *container,
    LiberaGeneratorInstance instance, const uint8_t *node, const char *name) {
#if defined(_WIN32)
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto &owner = spawnableHosts.at(host);
    if (!owner.debug)
      return LIBERA_NOT_READY;
    auto request = liberafx::host::SpawnableDebugJob::Request{};
    if (operation > 4 || ((operation == 1 || operation == 4) && !node) ||
        (operation == 2 && (!name || std::strlen(name) >= request.name.size())))
      return LIBERA_INVALID_ARGUMENT;
    request.operation =
        static_cast<liberafx::host::SpawnableDebugOperation>(operation);
    request.time = time;
    request.frameDelta = frameDelta;
    if (node)
      std::memcpy(request.node.data(), node, 16);
    if (name) {
      if (std::strlen(name) >= request.name.size())
        return LIBERA_INVALID_ARGUMENT;
      std::memcpy(request.name.data(), name, std::strlen(name));
    }
    if (!readSpawnableScope(container ? 1 : 0, container, instance,
                            request.scope))
      return LIBERA_INVALID_ARGUMENT;
    return toLiberaResult(owner.debug->job.submit(
        request, {&NativeSpawnableDebug::enqueue, owner.debug.get()}));
  });
#else
  (void)host;
  (void)operation;
  (void)time;
  (void)frameDelta;
  (void)container;
  (void)instance;
  (void)node;
  (void)name;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_debug_poll(LiberaSpawnableHostHandle host, LiberaResult *result) {
  if (!result)
    return LIBERA_INVALID_ARGUMENT;
  *result = LIBERA_NOT_READY;
#if defined(_WIN32)
  return guarded([&]() -> LiberaResult {
    auto found = spawnableHosts.find(host);
    if (found == spawnableHosts.end())
      return LIBERA_INVALID_HANDLE;
    auto &owner = found->second;
    if (owner.ownerThread != std::this_thread::get_id())
      return LIBERA_BUSY;
    if (!owner.debug)
      return LIBERA_NOT_READY;
    auto work = liberafx::Result::NotReady;
    auto status = owner.debug->job.poll(work);
    if (status != liberafx::Result::Ok)
      return toLiberaResult(status);
    if (owner.debug->worker.joinable())
      owner.debug->worker.join();
    *result = toLiberaResult(work);
    return LIBERA_OK;
  });
#else
  (void)host;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_debug_detach(LiberaSpawnableHostHandle host) {
#if defined(_WIN32)
  return guarded([&]() -> LiberaResult {
    auto found = spawnableHosts.find(host);
    if (found == spawnableHosts.end())
      return LIBERA_INVALID_HANDLE;
    if (found->second.ownerThread != std::this_thread::get_id())
      return LIBERA_BUSY;
    found->second.debug.reset();
    return LIBERA_OK;
  });
#else
  (void)host;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_advance(
    LiberaSpawnableHostHandle host, double time, double frameDelta) {
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->advance(time, frameDelta))
                      : LIBERA_INVALID_HANDLE;
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_advance_by(LiberaSpawnableHostHandle host, double seconds) {
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->advanceBy(seconds)) : LIBERA_INVALID_HANDLE;
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_dispatch_signal(
    LiberaSpawnableHostHandle host, const uint8_t nodeId[16]) {
  if (!nodeId)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->dispatchSignal(nodeId))
                      : LIBERA_INVALID_HANDLE;
      },
      true);
}

uint64_t LIBERA_INTEROP_CALL libera_name_id(const char *name, uint64_t length) {
  return name ? liberafx::NameId(std::string_view(name, static_cast<std::size_t>(length))).value : 0;
}

uint64_t LIBERA_INTEROP_CALL libera_shared_name(const char *name, uint64_t length) {
  return name ? liberafx::sharedName(std::string_view(name, static_cast<std::size_t>(length))).value : 0;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId) {
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->fireGameSignal(liberafx::NameId::of(nameId)))
                      : LIBERA_INVALID_HANDLE;
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal(
    LiberaSpawnableHostHandle host, const char *name) {
  return name ? libera_spawnable_host_fire_game_signal_by_id(host, liberafx::NameId(name).value)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_value_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, uint32_t kind,
    const double *values, uint32_t width) {
  if (kind != LIBERA_SIGNAL_VALUE_NUMERIC && !liberafx::hostSpatialKind(static_cast<liberafx::SpatialValueKind>(kind)))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        if (!native)
          return LIBERA_INVALID_HANDLE;
        return toLiberaResult(
            kind == LIBERA_SIGNAL_VALUE_NUMERIC
                ? native->fireGameSignal(liberafx::NameId::of(nameId), values, width)
                : native->fireGameSpatialSignal(
                      liberafx::NameId::of(nameId), static_cast<liberafx::SpatialValueKind>(kind),
                      values, width));
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_value(
    LiberaSpawnableHostHandle host, const char *name, uint32_t kind,
    const double *values, uint32_t width) {
  return name ? libera_spawnable_host_fire_game_signal_value_by_id(host, liberafx::NameId(name).value, kind, values, width)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, const double *values,
    uint32_t width) {
  if (width && !values)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->setGameProperty(liberafx::NameId::of(nameId), values, width))
                  : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_property(
    LiberaSpawnableHostHandle host, const char *name, const double *values,
    uint32_t width) {
  return name ? libera_spawnable_host_set_game_property_by_id(host, liberafx::NameId(name).value, values, width)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_game_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, double values[16], uint32_t *outWidth) {
  if (!values || !outWidth)
    return LIBERA_INVALID_ARGUMENT;
  *outWidth = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto width = std::uint8_t{};
    const auto result = native->gameProperty(liberafx::NameId::of(nameId), values, width);
    if (result == liberafx::Result::Ok) *outWidth = width;
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_game_property(
    LiberaSpawnableHostHandle host, const char *name, double values[16], uint32_t *outWidth) {
  return name ? libera_spawnable_host_get_game_property_by_id(host, liberafx::NameId(name).value, values, outWidth)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_clear_game_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->clearGameProperty(liberafx::NameId::of(nameId))) : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_clear_game_property(
    LiberaSpawnableHostHandle host, const char *name) {
  return name ? libera_spawnable_host_clear_game_property_by_id(host, liberafx::NameId(name).value)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_start_game_property(
    LiberaSpawnableHostHandle host, const char *name, const double *values, uint32_t width) {
  if (!name)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->setStartGameProperty(name, values, width)) : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_drops(
    LiberaSpawnableHostHandle host, uint64_t* spawns, uint64_t* events, uint64_t* signals) {
  if (!spawns || !events || !signals) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    const auto drops = native->cpuParticleDrops();
    *spawns = drops.spawns;
    *events = drops.events;
    *signals = drops.signals;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_quality(
    LiberaSpawnableHostHandle host, uint8_t availability, uint8_t tier,
    uint8_t source, uint64_t frameSerial) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    auto snapshot = liberafx::HostQualitySnapshot{
        static_cast<liberafx::HostQualityAvailability>(availability),
        static_cast<liberafx::HostQualityTier>(tier),
        static_cast<liberafx::HostQualitySource>(source), frameSerial};
    return native ? toLiberaResult(native->setHostQuality(snapshot))
                  : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_quality_tier(
    LiberaSpawnableHostHandle host, int32_t *outTier) {
  if (!outTier) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    const auto quality = native->hostQuality();
    *outTier = quality.availability == liberafx::HostQualityAvailability::Known
                   ? static_cast<int32_t>(quality.tier)
                   : -1;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_renderer(
    LiberaSpawnableHostHandle host, const char *rendererId) {
  if (!rendererId) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->setRenderer(rendererId)) : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_feature_level(
    LiberaSpawnableHostHandle host, uint32_t *outLevel) {
  if (!outLevel) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    *outLevel = native->featureLevel();
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_renderer_warning(
    LiberaSpawnableHostHandle host, uint8_t *destination, uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount) return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if (!destination && capacity != 0) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    const auto text = native->rendererWarning();
    *outByteCount = text.size();
    if (!destination) return LIBERA_OK;
    if (capacity < text.size()) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, text.data(), text.size());
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_system_stopped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], const uint8_t systemId[16], uint8_t *outStopped) {
  if (!systemId || !outStopped) return LIBERA_INVALID_ARGUMENT;
  *outStopped = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    *outStopped = native->gpuSystemStopped(containerId, systemId) ? 1 : 0;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_target(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, uint64_t *outGeneration) {
  if (!containerId || !outGeneration)
    return LIBERA_INVALID_ARGUMENT;
  *outGeneration = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto scope = liberafx::SpawnableScope{};
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, containerId, 16);
    scope.instanceId = instance;
    auto target = liberafx::SpawnableDebugTarget{};
    auto result = native->debugTarget(scope, target);
    if (result == liberafx::Result::Ok)
      *outGeneration = target.hostGeneration;
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_instance_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    uint64_t nameId, const double *values, uint32_t width) {
  if (!containerId || !values)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = generation;
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    std::memcpy(target.scope.containerId, containerId, 16);
    target.scope.instanceId = instance;
    return toLiberaResult(
        native->setInstanceProperty(target, liberafx::NameId::of(nameId), values, width));
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_instance_property(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    const char *name, const double *values, uint32_t width) {
  return name ? libera_spawnable_host_set_instance_property_by_id(host, generation, containerId, instance,
                    liberafx::NameId(name).value, values, width)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_instance_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    uint64_t nameId, double values[16], uint32_t *outWidth) {
  if (!containerId || !values || !outWidth)
    return LIBERA_INVALID_ARGUMENT;
  *outWidth = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto target = liberafx::SpawnableDebugTarget{};
    target.hostGeneration = generation;
    target.scope.kind = liberafx::SpawnableScopeKind::Instance;
    std::memcpy(target.scope.containerId, containerId, 16);
    target.scope.instanceId = instance;
    auto width = uint8_t{};
    auto result = native->instanceProperty(target, liberafx::NameId::of(nameId), values, width);
    if (result == liberafx::Result::Ok)
      *outWidth = width;
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_instance_property(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    const char *name, double values[16], uint32_t *outWidth) {
  return name ? libera_spawnable_host_get_instance_property_by_id(host, generation, containerId, instance,
                    liberafx::NameId(name).value, values, outWidth)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    uint64_t nameId) {
  if (!containerId)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        if (!native)
          return LIBERA_INVALID_HANDLE;
        auto target = liberafx::SpawnableDebugTarget{};
        target.hostGeneration = generation;
        target.scope.kind = liberafx::SpawnableScopeKind::Instance;
        std::memcpy(target.scope.containerId, containerId, 16);
        target.scope.instanceId = instance;
        return toLiberaResult(native->fireInstanceSignal(target, liberafx::NameId::of(nameId)));
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    const char *name) {
  return name ? libera_spawnable_host_fire_instance_signal_by_id(host, generation, containerId, instance,
                    liberafx::NameId(name).value)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal_value_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    uint64_t nameId, uint32_t kind, const double *values, uint32_t width) {
  if (!containerId || (kind != LIBERA_SIGNAL_VALUE_NUMERIC && !liberafx::hostSpatialKind(static_cast<liberafx::SpatialValueKind>(kind))))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        if (!native)
          return LIBERA_INVALID_HANDLE;
        auto target = liberafx::SpawnableDebugTarget{};
        target.hostGeneration = generation;
        target.scope.kind = liberafx::SpawnableScopeKind::Instance;
        std::memcpy(target.scope.containerId, containerId, 16);
        target.scope.instanceId = instance;
        return toLiberaResult(native->fireInstanceSignal(
            target, liberafx::NameId::of(nameId), values, width,
            kind == LIBERA_SIGNAL_VALUE_NUMERIC ? -1 : static_cast<int>(kind)));
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal_value(
    LiberaSpawnableHostHandle host, uint64_t generation,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    const char *name, uint32_t kind, const double *values, uint32_t width) {
  return name ? libera_spawnable_host_fire_instance_signal_value_by_id(host, generation, containerId, instance,
                    liberafx::NameId(name).value, kind, values, width)
              : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_host_copy_instance_game_io_port_name(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    uint32_t index, uint8_t *destination, uint64_t capacity,
    uint64_t *outByteCount) {
  if (!containerId || !outByteCount || (!destination && capacity))
    return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto name = static_cast<const char *>(nullptr);
    auto result = native->instancePortName(containerId, index, name);
    if (result != liberafx::Result::Ok)
      return toLiberaResult(result);
    const auto size = std::strlen(name);
    *outByteCount = size;
    if (!destination)
      return LIBERA_OK;
    if (capacity < size)
      return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, name, size);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_owner_matrix(
    LiberaSpawnableHostHandle host, const double values[12]) {
  if (!values)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->setOwnerMatrix(values, 12))
                  : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_origin(
    LiberaSpawnableHostHandle host, const double hostPosition[3]) {
  if (!hostPosition)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->setOrigin(hostPosition)) : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_origin(
    LiberaSpawnableHostHandle host, double effectOut[3], double hostOut[3], uint32_t* outFixed) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    if (effectOut) {
      const auto status = native->origin(effectOut);
      if (status != liberafx::Result::Ok) return toLiberaResult(status);
    }
    if (hostOut) {
      const auto status = native->hostOrigin(hostOut);
      if (status != liberafx::Result::Ok) return toLiberaResult(status);
    }
    if (outFixed) *outFixed = native->originFixed() ? 1u : 0u;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source_draw_matrix(
    LiberaSpawnableHostHandle host, uint32_t source, const double values[16]) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    return native ? toLiberaResult(native->setGpuFieldSourceDrawMatrix(source, values))
                  : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_finish_state(LiberaSpawnableHostHandle host, double outValues[3]) {
  if (!outValues) return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    const auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    const auto state = native->finishState();
    outValues[0] = state.requested ? 2 : state.active ? 1 : 0;
    outValues[1] = state.time;
    outValues[2] = state.progress;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_host_finish(LiberaSpawnableHostHandle host, double seconds) {
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->finish(seconds))
                      : LIBERA_INVALID_HANDLE;
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL
libera_spawnable_host_stop(LiberaSpawnableHostHandle host) {
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->stop()) : LIBERA_INVALID_HANDLE;
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_force_terminate(
    LiberaSpawnableHostHandle host, uint32_t scopeKind,
    const uint8_t containerId[16], LiberaGeneratorInstance instance) {
  auto scope = liberafx::SpawnableScope{};
  if (!readSpawnableScope(scopeKind, containerId, instance, scope))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = static_cast<liberafx::SpawnableHost *>(nullptr);
    auto result = ownedSpawnableHost(host, native);
    return result == LIBERA_OK ? toLiberaResult(native->forceTerminate(scope))
                              : result;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scope_clock(
    LiberaSpawnableHostHandle host, uint32_t scopeKind,
    const uint8_t containerId[16], LiberaGeneratorInstance instance, LiberaScopeClock* outClock) {
  auto scope = liberafx::SpawnableScope{};
  if (!outClock || !readSpawnableScope(scopeKind, containerId, instance, scope))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    const auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    auto clock = liberafx::ScopeClock{};
    const auto result = native->scopeClock(scope, clock);
    *outClock = {clock.age, clock.effectAge, clock.realEffectAge, clock.realAge, clock.frameDelta, clock.normalizedAge};
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scope_pause(
    LiberaSpawnableHostHandle host, uint32_t scopeKind,
    const uint8_t containerId[16], LiberaGeneratorInstance instance, LiberaScopePause* outPause) {
  auto scope = liberafx::SpawnableScope{};
  if (!outPause || !readSpawnableScope(scopeKind, containerId, instance, scope))
    return LIBERA_INVALID_ARGUMENT;
  *outPause = {};
  return guardedSpawnable(host, [&]() -> LiberaResult {
    const auto native = findSpawnableHost(host);
    if (!native) return LIBERA_INVALID_HANDLE;
    const auto pause = native->scopePause(scope);
    *outPause = {pause.start, pause.picture, pause.can ? 1u : 0u, 0u};
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_notify_end_request(
    LiberaSpawnableHostHandle host, uint32_t scopeKind,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    const uint8_t userSignalNodeId[16]) {
  auto scope = liberafx::SpawnableScope{};
  if (!userSignalNodeId ||
      !readSpawnableScope(scopeKind, containerId, instance, scope))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(
      host,
      [&]() -> LiberaResult {
        auto native = static_cast<liberafx::SpawnableHost *>(nullptr);
        auto result = ownedSpawnableHost(host, native);
        return result == LIBERA_OK ? toLiberaResult(native->notifyEndRequest(
                                        scope, userSignalNodeId))
                                  : result;
      },
      true);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_root_value(
    LiberaSpawnableHostHandle host, const uint8_t nodeId[16],
    LiberaValue *outValue) {
  if (!nodeId || !outValue)
    return LIBERA_INVALID_ARGUMENT;
  *outValue = {};
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto values = std::array<double, 4>{};
    auto width = std::uint8_t{};
    const auto result = native->rootValue(nodeId, values.data(), width);
    if (result == liberafx::Result::Ok)
      *outValue = {values[0], values[1], values[2], values[3], width, 0};
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_child_value(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const uint8_t nodeId[16],
    LiberaValue *outValue) {
  if (!containerId || !nodeId || !outValue)
    return LIBERA_INVALID_ARGUMENT;
  *outValue = {};
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto values = std::array<double, 4>{};
    auto width = std::uint8_t{};
    const auto result =
        native->childValue(containerId, instance, nodeId, values.data(), width);
    if (result == liberafx::Result::Ok)
      *outValue = {values[0], values[1], values[2], values[3], width, 0};
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scope_emission_end(
    LiberaSpawnableHostHandle host, uint32_t scopeKind,
    const uint8_t containerId[16], LiberaGeneratorInstance instance,
    double *outEndTime) {
  if (!outEndTime)
    return LIBERA_INVALID_ARGUMENT;
  *outEndTime = 0;
  auto scope = liberafx::SpawnableScope{};
  if (!readSpawnableScope(scopeKind, containerId, instance, scope))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto endTime = 0.0;
    const auto result = native->scopeEmissionEnd(scope, endTime);
    if (result == liberafx::Result::Ok)
      *outEndTime = endTime;
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_next_event(
    LiberaSpawnableHostHandle host, LiberaSpawnableHostEvent *outEvent,
    uint32_t *hasEvent) {
  if (!outEvent || !hasEvent)
    return LIBERA_INVALID_ARGUMENT;
  *outEvent = {};
  *hasEvent = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto event = liberafx::SpawnableHostEvent{};
    if (!native->popEvent(event))
      return LIBERA_OK;
    *outEvent = toLiberaEvent(event);
    *hasEvent = 1;
    return LIBERA_OK;
  });
}

auto liberafx::interop_detail::hostPlan(LiberaSpawnableHostHandle handle, std::shared_ptr<const liberafx::host::EffectPlan> &out) noexcept -> LiberaResult {
  return guardedSpawnable(handle, [&]() -> LiberaResult {
    const auto native = findSpawnableHost(handle);
    if (!native) return LIBERA_INVALID_HANDLE;
    out = native->plan();
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_hold(const uint8_t *bytes, uint64_t byteCount, LiberaEffectPlanHandle *outPlan) {
  if (!outPlan) return LIBERA_INVALID_ARGUMENT;
  *outPlan = nullptr;
  if (!bytes || byteCount == 0 || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
  try {
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    const auto result = liberafx::host::processEffectPlans().get(bytes, static_cast<std::size_t>(byteCount), plan);
    if (result != liberafx::Result::Ok) return toLiberaResult(result);
    return heldPlan(std::move(plan), outPlan);
  } catch (...) {
    return LIBERA_OUT_OF_MEMORY;
  }
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_hold_imported(const uint8_t *bytes, uint64_t byteCount, const char *name,
    LiberaEffectPlanHandle *outPlan, char *text, uint32_t capacity, uint32_t *outBytes) {
  if (outBytes) *outBytes = 0;
  if (text && capacity) text[0] = '\0';
  if (!outPlan) return LIBERA_INVALID_ARGUMENT;
  *outPlan = nullptr;
  if (!bytes || byteCount == 0 || byteCount > SIZE_MAX || (!text && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
  try {
    auto problem = std::string{};
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    const auto result = liberafx::host::processEffectPlans().getImported(bytes, static_cast<std::size_t>(byteCount), plan, {name ? name : "", &problem});
    if (result != liberafx::Result::Ok) {
      if (outBytes) *outBytes = static_cast<uint32_t>(problem.size());
      if (capacity) text[problem.copy(text, capacity - 1)] = '\0';
      return toLiberaResult(result);
    }
    return heldPlan(std::move(plan), outPlan);
  } catch (...) {
    return LIBERA_OUT_OF_MEMORY;
  }
}

void LIBERA_INTEROP_CALL libera_effect_plan_release(LiberaEffectPlanHandle plan) { delete plan; }

LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_bind(LiberaEffectPlanHandle plan, const LiberaBoundLibrary *libraries, uint32_t count,
    LiberaEffectPlanHandle *outPlan, uint32_t *outSlot) {
  if (outSlot) *outSlot = 0;
  if (!outPlan) return LIBERA_INVALID_ARGUMENT;
  *outPlan = nullptr;
  if (!plan) return LIBERA_INVALID_HANDLE;
  if (!libraries && count != 0) return LIBERA_INVALID_ARGUMENT;
  try {
    auto given = std::vector<liberafx::BoundLibrary>(count);
    for (auto index = 0u; index < count; ++index) {
      if (libraries[index].byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
      given[index].bytes = libraries[index].bytes;
      given[index].size = static_cast<std::size_t>(libraries[index].byteCount);
      std::memcpy(given[index].key.data(), libraries[index].key, given[index].key.size());
    }
    auto bound = std::shared_ptr<const liberafx::host::EffectPlan>{};
    auto slot = std::size_t{};
    const auto result = liberafx::host::processEffectPlans().bind(plan->plan, given.data(), given.size(), bound, &slot);
    if (outSlot) *outSlot = static_cast<uint32_t>(slot);
    if (result != liberafx::Result::Ok) return toLiberaResult(result);
    return heldPlan(std::move(bound), outPlan);
  } catch (...) {
    return LIBERA_OUT_OF_MEMORY;
  }
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_copy_bytes(LiberaEffectPlanHandle plan, uint8_t *destination, uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount) return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if (!plan) return LIBERA_INVALID_HANDLE;
  try {
    const auto bytes = liberafx::host::processEffectPlans().bytes(*plan->plan);
    *outByteCount = bytes.size();
    if (!destination) return LIBERA_OK;
    if (capacity < bytes.size()) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(destination, bytes.data(), bytes.size());
    return LIBERA_OK;
  } catch (...) {
    return LIBERA_OUT_OF_MEMORY;
  }
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_read_ahead(LiberaEffectPlanHandle plan, uint32_t featureLevel, uint32_t includePreview) {
  if (!plan) return LIBERA_INVALID_HANDLE;
  if (featureLevel > liberafx::levels::kLbMaxFeatureLevel) return LIBERA_INVALID_ARGUMENT;
  plan->plan->readAhead(featureLevel, includePreview != 0);
  return LIBERA_OK;
}

struct LiberaEffectAtLoad final {
  std::shared_ptr<const void> reading;
};

LiberaResult LIBERA_INTEROP_CALL libera_effect_read_at_load(const uint8_t *bytes, uint64_t byteCount, const char *name, uint32_t imported, uint32_t pictures,
    uint32_t includePreview, const char *renderer, const LiberaThreads *threads, LiberaEffectAtLoadHandle *outHandle) {
  if (!outHandle) return LIBERA_INVALID_ARGUMENT;
  *outHandle = nullptr;
  if (!bytes || byteCount == 0 || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
  auto converted = liberafx::Threads{};
  auto nodes = std::vector<liberafx::CustomNodeDescriptor>{};
  const auto asked = guarded([&]() -> LiberaResult {
    const auto registry = customNodeRegistry();
    nodes.assign(registry.descriptors, registry.descriptors + registry.count);
    return toThreads(threads, converted);
  });
  if (asked != LIBERA_OK) return asked;
  try { // not under the lock of the handles: without threads the whole reading is here
    auto handle = std::make_unique<LiberaEffectAtLoad>();
    handle->reading = liberafx::host::processEffectPlans().readAtLoad(bytes, static_cast<std::size_t>(byteCount),
        {name ? name : "", imported != 0, pictures != 0, includePreview != 0, renderer ? renderer : "", nodes.data(), nodes.size()}, converted);
    if (!handle->reading) return LIBERA_OUT_OF_MEMORY;
    *outHandle = handle.release();
    return LIBERA_OK;
  } catch (...) {
    return LIBERA_OUT_OF_MEMORY;
  }
}

void LIBERA_INTEROP_CALL libera_effect_at_load_release(LiberaEffectAtLoadHandle handle) { delete handle; }

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_deliveries(
    LiberaSpawnableHostHandle host, uint32_t *outMarks) {
  if (!outMarks)
    return LIBERA_INVALID_ARGUMENT;
  *outMarks = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    *outMarks = native->deliveries();
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_next_game_io_event(
    LiberaSpawnableHostHandle host, LiberaGameIoEvent *outEvent,
    uint32_t *hasEvent) {
  if (!outEvent || !hasEvent)
    return LIBERA_INVALID_ARGUMENT;
  *outEvent = {};
  *hasEvent = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto event = liberafx::NamedIoEvent{};
    if (!native->popGameIoEvent(event))
      return LIBERA_OK;
    *outEvent = toLiberaEvent(event);
    *hasEvent = 1;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_io_event_property(
    LiberaSpawnableHostHandle host, const LiberaGameIoEvent *event, const char *name, double values[16],
    uint32_t *outWidth) {
  if (!event || !name || !values || !outWidth)
    return LIBERA_INVALID_ARGUMENT;
  *outWidth = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    auto sent = liberafx::NamedIoEvent{};
    sent.kind = static_cast<liberafx::NamedIoKind>(event->kind);
    sent.properties = event->properties;
    auto width = std::uint8_t{};
    const auto result = native->eventProperty(sent, name, values, width);
    *outWidth = width;
    return toLiberaResult(result);
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_output_signal_names(
    LiberaSpawnableHostHandle host, uint8_t *destination, uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount)
    return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if (!destination && capacity != 0)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    const auto names = native->outputSignalNames();
    *outByteCount = names.size();
    if (!destination)
      return LIBERA_OK;
    if (capacity < names.size())
      return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, names.data(), names.size());
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_no_graphics_warning(
    LiberaSpawnableHostHandle host, uint8_t *destination, uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount)
    return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if (!destination && capacity != 0)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    const auto values = native->noGraphicsWarning();
    *outByteCount = values.size();
    if (!destination)
      return LIBERA_OK;
    if (capacity < values.size())
      return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, values.data(), values.size());
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_game_io_port_name(
    LiberaSpawnableHostHandle host, uint32_t index, uint8_t *destination,
    uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount)
    return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if (!destination && capacity != 0)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    const auto &ports = native->package().gameIoPorts;
    if (index >= ports.size())
      return LIBERA_INVALID_ARGUMENT;
    const auto &name = ports[index].name;
    *outByteCount = name.size();
    if (!destination)
      return LIBERA_OK;
    if (capacity < name.size())
      return LIBERA_INSUFFICIENT_WORK;
    if (!name.empty())
      std::memcpy(destination, name.data(), name.size());
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_active_count(
    LiberaSpawnableHostHandle host, uint64_t *outCount) {
  if (!outCount)
    return LIBERA_INVALID_ARGUMENT;
  *outCount = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    *outCount = native->activeCount();
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_root_finished(
    LiberaSpawnableHostHandle host, uint32_t *outFinished) {
  if (!outFinished)
    return LIBERA_INVALID_ARGUMENT;
  *outFinished = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    *outFinished = native->rootFinished() ? 1 : 0;
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_template_count(
    LiberaSpawnableHostHandle host, uint64_t *outCount) {
  if (!outCount)
    return LIBERA_INVALID_ARGUMENT;
  *outCount = 0;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    *outCount = native->package().templates.size();
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_template_id(
    LiberaSpawnableHostHandle host, uint64_t index, uint8_t outContainerId[16]) {
  if (!outContainerId)
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    const auto &templates = native->package().templates;
    if (index >= templates.size())
      return LIBERA_INVALID_ARGUMENT;
    const auto &id = templates[static_cast<std::size_t>(index)].containerId;
    std::copy(id.begin(), id.end(), outContainerId);
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_template_payload(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint32_t kind,
    uint8_t *destination, uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount)
    return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if (!containerId || (!destination && capacity != 0) ||
      (kind != LIBERA_SPAWNABLE_RENDER_CONFIGURATION &&
       kind != LIBERA_SPAWNABLE_GPU))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    const auto &templates = native->package().templates;
    auto found = std::find_if(
        templates.begin(), templates.end(), [&](const auto &value) {
          return std::memcmp(value.containerId.data(), containerId, 16) == 0;
        });
    if (found == templates.end())
      return LIBERA_NODE_NOT_FOUND;
    const auto &payload = kind == LIBERA_SPAWNABLE_RENDER_CONFIGURATION
                              ? found->renderConfiguration
                              : found->gpuBlock;
    *outByteCount = payload.size();
    if (!destination)
      return LIBERA_OK;
    if (capacity < payload.size())
      return LIBERA_INSUFFICIENT_WORK;
    if (!payload.empty())
      std::memcpy(destination, payload.data(), payload.size());
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_vertex_animation(
    LiberaSpawnableHostHandle host, const uint8_t key[16],
    LiberaVertexAnimation **outAnimation) {
  if (!key || !outAnimation)
    return LIBERA_INVALID_ARGUMENT;
  *outAnimation = nullptr;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    for (const auto &entry : native->package().vertexAnimations)
      if (std::memcmp(entry.key.data(), key, 16) == 0) {
        *outAnimation = liberafx::vertex_animation::handleOf(entry.animation);
        return LIBERA_OK;
      }
    return LIBERA_NODE_NOT_FOUND;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_root_payload(
    LiberaSpawnableHostHandle host, uint32_t kind, uint8_t *destination,
    uint64_t capacity, uint64_t *outByteCount) {
  if (!outByteCount)
    return LIBERA_INVALID_ARGUMENT;
  *outByteCount = 0;
  if ((!destination && capacity != 0) ||
      (kind != LIBERA_SPAWNABLE_RENDER_CONFIGURATION &&
       kind != LIBERA_SPAWNABLE_GPU))
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    const auto &payload = kind == LIBERA_SPAWNABLE_RENDER_CONFIGURATION
                              ? native->package().rootRenderConfiguration
                              : native->package().rootGpuBlock;
    *outByteCount = payload.size();
    if (!destination)
      return LIBERA_OK;
    if (capacity < payload.size())
      return LIBERA_INSUFFICIENT_WORK;
    if (!payload.empty())
      std::memcpy(destination, payload.data(), payload.size());
    return LIBERA_OK;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_node_parameter(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    const uint8_t nodeId[16], uint32_t inputSlot, uint32_t component,
    uint8_t isInt32, int32_t intValue, double floatValue) {
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    return toLiberaResult(native->setNodeParameter(
        containerId, nodeId, inputSlot, component, isInt32 != 0, intValue,
        floatValue));
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_apply_parameter_delta(
    LiberaSpawnableHostHandle host, const char *jsonUtf8, uint64_t length) {
  if (!jsonUtf8 || length == 0 ||
      length > std::numeric_limits<std::size_t>::max())
    return LIBERA_INVALID_ARGUMENT;
  return guardedSpawnable(host, [&]() -> LiberaResult {
    auto native = findSpawnableHost(host);
    if (!native)
      return LIBERA_INVALID_HANDLE;
    return toLiberaResult(liberafx::host::applyParameterDeltaJson(
        *native, jsonUtf8, static_cast<std::size_t>(length)));
  });
}
