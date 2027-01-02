#include "LbSpawnableHostInternal.h"
#include "LbPhaseTimers.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "LbTicks.h"
#include "../Fields/LbWorldFieldFluids.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

namespace liberafx {
using namespace spawnable_host_detail;

void SpawnableHost::handOverWarmWind(world_field::LingerGrid &grid, const world_field::Frame &frame) {
  auto &host = *impl_;
  if (!host.warmWind) return;
  host.warmWind = false;
  const auto offset = host.fieldOffset(frame);
  grid.add(*host.selfLinger, {offset[3], offset[7], offset[11]});
  host.selfLinger->clear();
}

void SpawnableHost::Impl::gatherFieldOwners() const {
  captureOwners.clear();
  for (const auto &state : templates)
    for (const auto &child : state->instances)
      if (child.scopeTag != 0) {
        // Sorted insert (no temporary buffer); after equal tags, so the first instance wins as a map's emplace.
        const auto at = std::upper_bound(captureOwners.begin(), captureOwners.end(), child.scopeTag,
                                         [](std::uint64_t value, const auto &item) { return value < item.first; });
        captureOwners.emplace(at, child.scopeTag, &child);
      }
}

auto SpawnableHost::Impl::findFieldOwner(std::uint64_t tag) const noexcept -> const InstanceInfo * {
  const auto found = std::lower_bound(captureOwners.begin(), captureOwners.end(), tag,
                                      [](const auto &item, std::uint64_t value) { return item.first < value; });
  return found != captureOwners.end() && found->first == tag ? found->second : nullptr;
}

void SpawnableHost::Impl::readFieldNumbers() const {
  const auto has = [](const auto &world) { return world && world->hasFieldNumbers(); };
  if (has(cpuParticles) && !rootScope.finished) {
    cpuParticles->readFieldNumbers({&*rootInstance, [](const void *scope, const std::uint8_t node[16], double out[4], std::uint8_t &width) noexcept {
      return static_cast<const Instance *>(scope)->valueComponents(node, out, width);
    }, &rootNotePlace}, true, rootScope.age, rootScope.age);
  }
  struct Child final {
    GeneratorPool *pool;
    GeneratorInstanceId id;
  };
  for (const auto &state : templates)
    for (const auto &child : state->instances) {
      if (!has(child.cpuParticles)) continue;
      auto scope = Child{state->pool.get(), child.id};
      const auto placed = child.fieldEffect != 0;
      child.cpuParticles->readFieldNumbers({&scope, [](const void *of, const std::uint8_t node[16], double out[4], std::uint8_t &width) noexcept {
        const auto &from = *static_cast<const Child *>(of);
        return from.pool->value(from.id, node, out, width);
      }, &state->notePlace}, placed && child.fieldEffect == child.scopeTag, ticks::elapsedSeconds(rootScope.age, child.start),
          placed ? ticks::elapsedSeconds(rootScope.age, child.fieldStart) : contentTime(child.scopeTag, rootScope.age));
    }
  for (const auto &state : templates)
    for (const auto &child : state->instances) {
      if (!has(child.cpuParticles)) continue;
      // The owners nearest first, up to the root of the effect, whose World Fields they are. A scope above that has another table.
      auto tag = child.scopeTag;
      const auto *at = &child;
      for (auto depth = std::size_t{1}; depth <= kLbMaxScopeDepth && (child.fieldEffect == 0 || tag != child.fieldEffect); ++depth) {
        const auto *owner = findFieldOwner(at->ownerTag);
        tag = owner ? owner->scopeTag : 0;
        const auto *world = owner ? owner->cpuParticles.get() : cpuParticles.get();
        if (has(world)) {
          child.cpuParticles->takeFieldNumbers(*world, false, depth);
          if (tag == child.fieldEffect) child.cpuParticles->takeFieldNumbers(*world, true, 0);
        }
        if (!owner) break;
        at = owner;
      }
    }
}

void SpawnableHost::captureWorldFields(world_field::Frame &frame, bool keepCollected, bool alone) const {
  phase_timers::Scope capturePhase{phase_timers::Phase::FieldCapture};
  const auto &host = *impl_;
  frame.setAlone(alone || host.warmupLeft());
  const auto usesFields = std::any_of(host.templates.begin(), host.templates.end(), [](const auto &state) {
    return std::any_of(state->instances.begin(), state->instances.end(), [](const auto &child) {
      return child.cpuParticles && child.cpuParticles->usesWorldFields();
    });
  });
  if (usesFields) host.gatherFieldOwners();
  host.readFieldNumbers();
  const auto instance = reinterpret_cast<std::uintptr_t>(this);
  // #144 stage 5: everything this effect adds crosses into the frame's Field space with O - F (double).
  const auto offset = host.fieldOffset(frame);
  const auto ownPlace = host.fieldPlaceIn(frame);
  if (host.cpuParticles && !host.rootScope.finished && host.cpuParticles->usesWorldFields())
    host.cpuParticles->captureWorldFields(frame, instance, host.rootScope.age, nullptr, offset.data(), ownPlace.data());
  // Local Fields (#120): a child's scope ages, nearest first up to the root, by the parent instance chain
  // (a child's ownerTag is its parent instance's scopeTag).
  // The scratch vectors are reserved at pool preparation, so this does not allocate per frame.
  if (usesFields) {
    auto &scopeTimes = host.captureScopeTimes;
    for (const auto &state : host.templates)
      for (const auto &child : state->instances)
        if (child.cpuParticles && child.trailEnd < 0 && child.cpuParticles->usesWorldFields()) { // #654: a Trail blows no wind
          const auto age = ticks::elapsedSeconds(host.rootScope.age, child.start);
          if (child.fieldEffect != 0 && child.fieldEffect == child.scopeTag) {
            // #377: the root of a placed effect publishes that effect's Fields, as the host's root does its own.
            const auto place = Impl::fieldPlaceIn(frame, child);
            child.cpuParticles->captureWorldFields(frame, {instance, child.fieldEffect}, age, nullptr, offset.data(), place.data());
            continue;
          }
          scopeTimes.assign(1, age);
          const auto now = host.contentTime(child.scopeTag, host.rootScope.age); // #515: behind the host's after a pause
          auto owner = host.findFieldOwner(child.ownerTag);
          for (std::size_t depth = 0; owner && depth < Impl::kLbMaxScopeDepth; ++depth) {
            scopeTimes.push_back(ticks::elapsedSeconds(now, host.contentTime(owner->scopeTag, owner->start)));
            owner = host.findFieldOwner(owner->ownerTag);
          }
          scopeTimes.push_back(now);
          if (child.fieldEffect == 0) {
            child.cpuParticles->captureWorldFields(frame, instance, age, &scopeTimes, offset.data(), ownPlace.data());
          } else {
            const auto place = Impl::fieldPlaceIn(frame, child);
            child.cpuParticles->captureWorldFields(frame, {instance, child.fieldEffect}, age, &scopeTimes, offset.data(), place.data());
          }
        }
  }
  if (host.rootScope.finished) return;
  for (const auto &gpu : host.gpuFieldSources) {
    gpu->collected = gpu->collected && keepCollected;
    host.checkFieldSourceScope(gpu->scope);
    // #153: transformed straight into the frame's recycled source buffers (no per-host staging copy).
    auto &source = frame.beginSource({instance, gpu->scope.effect}, reinterpret_cast<std::uintptr_t>(gpu.get()), gpu->tags, &gpu->collected);
    auto &points = source.points;
    points.assign(gpu->points.size(), 0.0);
    const auto placement = world_field::multiply(offset, gpu->drawMatrix);
    for (std::size_t i = 0; i + 2 < gpu->points.size(); i += 3)
      world_field::transformPoint(placement, &gpu->points[i], &points[i]);
    source.ids.assign(gpu->ids.begin(), gpu->ids.end());
    source.colors.assign(points.size() / 3, 0xFFFFFFFFu);
  }
  for (const auto &item : host.fluidFieldSources) {
    if (!keepCollected) item->readers = 0;
    const auto shift = std::array<double, 3>{offset[3], offset[7], offset[11]};
    if (shift != item->shiftedBy) {
      // A binding of an earlier frame may still hold the grid: shift a copy, never the shared data.
      try {
        auto shifted = std::make_shared<world_field::Fluid>(*item->fluid);
        const world_field::Matrix back{1, 0, 0, -shift[0], 0, 1, 0, -shift[1], 0, 0, 1, -shift[2], 0, 0, 0, 1};
        shifted->worldToGrid = world_field::multiply(item->effectToGrid, back);
        item->fluid = std::move(shifted);
        item->shiftedBy = shift;
      } catch (const std::bad_alloc &) {
        continue;
      }
    }
    host.checkFieldSourceScope(item->scope);
    item->fluid->instance = {instance, item->scope.effect};
    item->fluid->scope = item->scope.instance;
    item->fluid->readers = &item->readers;
    item->fluid->grid = item->grid;
    item->fluid->gpuDims = item->gridDims;
    item->fluid->shift = shift;
    frame.addFluid(item->fluid);
  }
  for (const auto &item : host.particleFieldSources) {
    item->collected = item->collected && keepCollected;
    host.checkFieldSourceScope(item->scope);
    item->grid->instance = {instance, item->scope.effect};
    item->grid->collected = &item->collected;
    frame.addParticleGrid(item->grid);
  }
}

namespace spawnable_host_api_detail {
// The numbers of the tags of a call by text.
struct TagNumbers final {
  std::array<NameId, 64> ids;
  std::size_t count = 0;
  bool read(const char *const *tags, std::size_t size) noexcept {
    if (size > ids.size() || (size && !tags)) return false;
    for (count = 0; count < size; ++count) {
      if (!tags[count]) return false;
      ids[count] = sharedName(tags[count]);
    }
    return true;
  }
  SharedNames names() const noexcept { return {ids.data(), count}; }
};
} // namespace spawnable_host_api_detail

auto SpawnableHost::setFluidFieldSource(std::uint32_t source, const char *const *tags, std::size_t tagCount,
                                        const double *domainToEffect, const double *boxMin, const double *boxSize,
                                        const std::uint32_t *dims, const float *cells) -> Result {
  auto numbers = spawnable_host_api_detail::TagNumbers{};
  if (!numbers.read(tags, tagCount)) return Result::InvalidArgument;
  return setFluidFieldSource(source, numbers.names(), domainToEffect, boxMin, boxSize, dims, cells);
}

auto SpawnableHost::setFluidFieldSource(std::uint32_t source, SharedNames tags,
                                        const double *domainToEffect, const double *boxMin, const double *boxSize,
                                        const std::uint32_t *dims, const float *cells) -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  auto found = std::find_if(host.fluidFieldSources.begin(), host.fluidFieldSources.end(),
                            [&](const auto &item) { return item->source == source; });
  if (tags.count == 0) {
    if (found != host.fluidFieldSources.end()) host.fluidFieldSources.erase(found);
    return Result::Ok;
  }
  if (!tags.data || tags.count > 64 || !domainToEffect || !boxMin || !boxSize || !dims) return Result::InvalidArgument;
  try {
    auto fluid = std::make_shared<world_field::Fluid>();
    if (found != host.fluidFieldSources.end()) fluid->tags = (*found)->fluid->tags;
    if (!fluid->tags.set(tags)) return Result::InvalidArgument;
    auto matrix = world_field::Matrix{};
    std::copy(domainToEffect, domainToEffect + 16, matrix.begin());
    if (!world_field::detail::makeFluid(matrix, boxMin, boxSize, dims, cells, *fluid)) return Result::InvalidArgument;
    if (found == host.fluidFieldSources.end()) {
      host.fluidFieldSources.push_back(std::make_unique<Impl::FluidFieldSource>());
      found = std::prev(host.fluidFieldSources.end());
      (*found)->source = source;
    }
    // A binding of the last frame may still hold the previous grid: replace the pointer, never the data.
    (*found)->effectToGrid = fluid->worldToGrid;
    (*found)->shiftedBy = {};
    (*found)->fluid = std::move(fluid);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

std::uint32_t SpawnableHost::fluidFieldSourceReaders(std::uint32_t source) const noexcept {
  for (const auto &item : impl_->fluidFieldSources)
    if (item->source == source) return item->readers;
  return 0;
}

// The id is the process's: a reader in another host finds the grid by it. It is never used again.
auto SpawnableHost::setFluidGrid(std::uint32_t source, const std::uint32_t *dims, std::uint32_t &grid) -> Result {
  grid = 0;
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  if (!dims) return Result::InvalidArgument;
  for (auto axis = 0; axis < 3; ++axis)
    if (dims[axis] < 1 || dims[axis] > gpu::kLbFluidFieldGpuLimit.axisCells) return Result::InvalidArgument;
  if (dims[0] * dims[1] * dims[2] > gpu::kLbFluidFieldGpuLimit.cells) return Result::InvalidArgument;
  static std::atomic<std::uint32_t> last{0};
  for (const auto &item : host.fluidFieldSources)
    if (item->source == source) {
      if (item->grid == 0) item->grid = ++last;
      std::copy_n(dims, 3, item->gridDims.begin());
      grid = item->grid;
      return Result::Ok;
    }
  return Result::NotReady; // not registered yet (setFluidFieldSource first)
}

auto SpawnableHost::setGpuFieldSource(std::uint32_t source, const char *const *tags, std::size_t tagCount,
                                      const double *points, const std::uint64_t *ids, std::size_t count) -> Result {
  auto numbers = spawnable_host_api_detail::TagNumbers{};
  if (!numbers.read(tags, tagCount)) return Result::InvalidArgument;
  return setGpuFieldSource(source, numbers.names(), points, ids, count);
}

auto SpawnableHost::setGpuFieldSource(std::uint32_t source, SharedNames tags, const double *points,
                                      const std::uint64_t *ids, std::size_t count) -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  if ((tags.count && !tags.data) || (count && (!points || !ids)) || tags.count > 64 || count > (1u << 20)) return Result::InvalidArgument;
  for (std::size_t i = 0; i < count * 3; ++i)
    if (!std::isfinite(points[i])) return Result::InvalidArgument;
  auto found = std::find_if(host.gpuFieldSources.begin(), host.gpuFieldSources.end(),
                            [&](const auto &item) { return item->source == source; });
  if (tags.count == 0) {
    if (found != host.gpuFieldSources.end()) host.gpuFieldSources.erase(found);
    return Result::Ok;
  }
  try {
    auto list = world_field::TagList{};
    if ((found == host.gpuFieldSources.end() || !(*found)->tags.same(tags)) && !list.set(tags)) return Result::InvalidArgument;
    if (found == host.gpuFieldSources.end()) {
      host.gpuFieldSources.push_back(std::make_unique<Impl::GpuFieldSource>());
      found = std::prev(host.gpuFieldSources.end());
      (*found)->source = source;
    }
    auto &entry = **found;
    if (!list.empty()) entry.tags = std::move(list);
    entry.points.assign(points, points + count * 3);
    entry.ids.assign(ids, ids + count);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

auto SpawnableHost::setGpuFieldSourceDrawMatrix(std::uint32_t source, const double *values) -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  auto matrix = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  if (values) {
    for (std::size_t i = 0; i < 16; ++i)
      if (!std::isfinite(values[i])) return Result::InvalidArgument;
    std::copy(values, values + 16, matrix.begin());
  }
  for (auto &item : host.gpuFieldSources)
    if (item->source == source) {
      item->drawMatrix = matrix;
      return Result::Ok;
    }
  return Result::NotReady; // not registered yet (setGpuFieldSource first)
}

bool SpawnableHost::gpuFieldSourceCollected(std::uint32_t source) const noexcept {
  for (const auto &item : impl_->gpuFieldSources)
    if (item->source == source) return item->collected;
  return false;
}

auto SpawnableHost::usesWorldFields() const noexcept -> bool {
  const auto &host = *impl_;
  if (host.cpuParticles && host.cpuParticles->usesWorldFields()) return true;
  if (!host.gpuFieldSources.empty() || !host.fluidFieldSources.empty() || !host.particleFieldSources.empty()) return true;
  for (const auto &state : host.templates)
    for (const auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesWorldFields()) return true;
  return false;
}

auto SpawnableHost::usesSceneDepth() const noexcept -> bool {
  const auto &host = *impl_;
  if (host.cpuParticles && host.cpuParticles->usesSceneDepth()) return true;
  for (const auto &state : host.templates)
    for (const auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesSceneDepth()) return true;
  return false;
}

void SpawnableHost::bindWorldFields(world_field::Frame *frame) {
  phase_timers::Scope bindPhase{frame ? phase_timers::Phase::FieldBind : phase_timers::Phase::FieldUnbind};
  auto &host = *impl_;
  const auto instance = reinterpret_cast<std::uintptr_t>(this);
  // Field memory (W4) is kept in effect time. #144 stage 5: bindings resolve in the frame's Field space, reached
  // with O - F.
  const auto offset = frame ? host.fieldOffset(*frame) : world_field::kLbIdentity;
  const auto ownPlace = frame ? host.fieldPlaceIn(*frame) : world_field::kLbIdentity;
  if (host.cpuParticles && host.cpuParticles->usesWorldFields())
    host.cpuParticles->bindWorldFields(frame, instance, host.rootScope.age, offset.data(), ownPlace.data());
  // #455: a Field of a scope that reads a fluid takes the one of its own instance, so the readers name their scopes.
  const auto fluids = frame && !host.fluidFieldSources.empty();
  if (fluids) host.gatherFieldOwners();
  auto &scopes = host.bindScopes;
  for (auto &state : host.templates)
    for (auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesWorldFields())
      {
        if (fluids) {
          scopes.assign(1, child.scopeTag);
          auto owner = host.findFieldOwner(child.ownerTag);
          for (std::size_t depth = 0; owner && depth < Impl::kLbMaxScopeDepth; ++depth) {
            scopes.push_back(owner->scopeTag);
            owner = host.findFieldOwner(owner->ownerTag);
          }
          scopes.push_back(0);
        }
        const auto *scopeTags = fluids ? &scopes : nullptr;
        if (child.fieldEffect == 0 || !frame) {
          child.cpuParticles->bindWorldFields(frame, instance, host.contentTime(child.scopeTag, host.rootScope.age), offset.data(), ownPlace.data(), scopeTags);
        } else {
          const auto place = Impl::fieldPlaceIn(*frame, child);
          child.cpuParticles->bindWorldFields(frame, {instance, child.fieldEffect},
                                              ticks::elapsedSeconds(host.rootScope.age, child.fieldStart), offset.data(), place.data(), scopeTags);
        }
      }
}

auto SpawnableHost::setCoordinateBasis(const CoordinateBasis& basis) -> Result {
  if (impl_->operationActive || impl_->started) return Result::Busy;
  if (!validCoordinateBasis(basis)) return Result::InvalidArgument;
  impl_->coordinateBasis = basis;
  return Result::Ok;
}
auto SpawnableHost::coordinateBasis() const noexcept -> CoordinateBasis { return impl_->coordinateBasis; }
auto SpawnableHost::hostQuality() const noexcept -> HostQualitySnapshot { return impl_->quality; }
auto SpawnableHost::topologyBackend() const noexcept -> TopologyBackend { return impl_->options.topologyBackend; }
auto SpawnableHost::setGameSpatialProperty(NameId name, SpatialValueKind kind,
    const double* values, std::size_t width) -> Result {
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, kind, false, values, width, converted.data());
  return result == Result::Ok ? setGamePropertyImpl(name, converted.data(), width) : result;
}

auto SpawnableHost::stop() -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return stopImpl();
}
auto SpawnableHost::stopImpl() -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  const auto operation = GraphOperation{host};
  if (host.rootScope.stopped) {
    return Result::Ok; // #290: nothing to do
  }
  if (host.started && !host.rootScope.finished) {
    const auto result = host.lifecycle->stop();
    if (result != Result::Ok) {
      return result;
    }
  }
  // From here on nothing can keep the effect: no graph runs, so nothing starts and no end Signal fires.
  (void)host.runCpuGroup();
  host.dropInstances(host.started ? host.rootScope.age : 0);
  if (host.gameIo) host.gameIo->discardEvents();
  host.pendingPump = false;
  host.scheduledRoutes.clear();
  host.discardChildGameEvents({});
  if (host.cpuParticles)
  {
    host.cpuParticles->clear();
  }
  host.rootScope.stopped = true;
  return Result::Ok;
}

auto SpawnableHost::notifyEndRequest(const SpawnableScope &scope,
                                     const std::uint8_t nodeId[16]) -> Result {
  return notifyEndRequestImpl(scope, nodeId);
}

auto SpawnableHost::notifyEndRequestImpl(const SpawnableScope &scope,
                                         const std::uint8_t nodeId[16]) -> Result {
  auto &host = *impl_;
  if (!validScope(scope) || !nodeId || !isNonzero(nodeId)) {
    return Result::InvalidArgument;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  // The existing root signal API owns its own guard and routes actual work.
  if (scope.kind == SpawnableScopeKind::Effect) {
    return dispatchSignalImpl(nodeId);
  }
  const auto operation = GraphOperation{host};
  if (!host.started || host.rootScope.ended()) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto state = host.findTemplate(scope.containerId);
  auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) {
    return Result::InvalidHandle;
  }
  if (instance->frozen) {
    return Result::NotReady; // it is over: the game can start nothing in it
  }
  auto result = host.runInstanceSignal(*state, *instance, nodeId, host.rootScope.age);
  if (result == Result::NodeNotFound) {
    return result; // #290: the instance has no such signal; nothing ran
  }
  if (result == Result::Ok) {
    result = host.pump(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.beginAutoEnd(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.notifyOwnerDestroy(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  if (result == Result::QueueRejected) {
    host.pendingPump = true;
  } else if (result != Result::Ok && result != Result::InvalidHandle &&
             result != Result::InvalidArgument && result != Result::NotReady) {
    host.failure = result;
  }
  return result;
}

auto SpawnableHost::forceTerminate(const SpawnableScope &scope) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return forceTerminateImpl(scope);
}
auto SpawnableHost::forceTerminateImpl(const SpawnableScope &scope) -> Result {
  auto &host = *impl_;
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  const auto operation = GraphOperation{host};
  try {
    return host.forceTerminate(scope);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  } catch (...) {
    return Result::NotReady;
  }
}

auto SpawnableHost::debugGeneration() const noexcept -> std::uint64_t {
  return impl_->debugGeneration;
}
auto SpawnableHost::debugTarget(const SpawnableScope &scope,
                                SpawnableDebugTarget &out) noexcept -> Result {
  out = {};
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  if (scope.kind == SpawnableScopeKind::Effect) {
    if (!impl_->rootInstance || impl_->rootScope.finished || impl_->rootScope.forced) {
      return Result::NotReady;
    }
  } else {
    auto state = impl_->findTemplate(scope.containerId);
    if (!state || !impl_->findInstance(*state, scope.instanceId)) {
      return Result::InvalidHandle;
    }
  }
  out = {impl_->debugGeneration, scope};
  return Result::Ok;
}

auto SpawnableHost::setDebugHooks(const SpawnableDebugTarget &target,
                                  const ExecutionDebugHooks &hooks) noexcept
    -> Result {
  if (!target.hostGeneration ||
      target.hostGeneration != impl_->debugGeneration) {
    return Result::InvalidHandle;
  }
  if (!validScope(target.scope)) {
    return Result::InvalidArgument;
  }
  if (target.scope.kind == SpawnableScopeKind::Effect) {
    if (!impl_->rootInstance ||
        (hooks.beforeNode && (impl_->rootScope.finished || impl_->rootScope.forced))) {
      return Result::NotReady;
    }
    const auto result = impl_->rootInstance->setDebugHooks(hooks);
    if (result == Result::Ok) { impl_->executionDebugAttached = hooks.beforeNode != nullptr; }
    return result;
  }
  auto state = impl_->findTemplate(target.scope.containerId);
  if (!state || !impl_->findInstance(*state, target.scope.instanceId)) {
    return Result::InvalidHandle;
  }
  const auto result = state->pool->setDebugHooks(target.scope.instanceId, hooks);
  if (result == Result::Ok)
  {
      impl_->findInstance(*state, target.scope.instanceId)->executionDebugAttached = hooks.beforeNode != nullptr;
      impl_->instanceDebugAttached = impl_->instanceDebugAttached || hooks.beforeNode != nullptr;
  }
  return result;
}

auto SpawnableHost::rootValue(const std::uint8_t nodeId[16], double out[4],
                              std::uint8_t &width) const -> Result {
  if (!nodeId || !out) {
    return Result::InvalidArgument;
  }
  if (impl_->rootScope.forced) {
    return Result::NotReady;
  }
  const auto result = impl_->readRoot(nodeId, out, width);
  // #283: a Draw Matrix row that follows the owner is drawn at the owner's present pose.
  if (result != Result::Ok || !impl_->ownerCorrectionActive) return result;
  return impl_->correctOwnerDrawRow(nodeId, out, width, [&](const std::uint8_t *id, double *values, std::uint8_t &w) {
    return impl_->readRoot(id, values, w);
  });
}

auto SpawnableHost::childValue(const std::uint8_t containerId[16],
                               GeneratorInstanceId instanceId,
                               const std::uint8_t nodeId[16], double out[4],
                               std::uint8_t &width) const -> Result {
  if (!containerId || !nodeId || !out) {
    return Result::InvalidArgument;
  }
  auto state = impl_->findTemplate(containerId);
  if (!state || !impl_->findInstance(*state, instanceId)) {
    return Result::InvalidHandle;
  }
  const auto result = impl_->readChild(*state, instanceId, nodeId, out, width);
  // #515: what stands still does not follow the owner either.
  if (result != Result::Ok || !impl_->ownerCorrectionActive || impl_->isHeld(*impl_->findInstance(*state, instanceId))) return result;
  return impl_->correctOwnerDrawRow(nodeId, out, width, [&](const std::uint8_t *id, double *values, std::uint8_t &w) {
    return impl_->readChild(*state, instanceId, id, values, w);
  });
}

auto SpawnableHost::scopeEmissionEnd(const SpawnableScope &scope,
                                     double &endTime) const -> Result {
  endTime = 0;
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  auto &host = *impl_;
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (scope.kind == SpawnableScopeKind::Effect) {
    endTime = host.rootScope.emitsUntilNow();
    return Result::Ok;
  }
  auto state = host.findTemplate(scope.containerId);
  auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) {
    return Result::InvalidHandle;
  }
  // Mirrors the CPU predicate: a child emits only while at < start + life.
  // A child is not stopped by its owner's Finish; that is authored.
  auto childEnd = instance->emitsUntil(host.rootScope.age);
  // Only a stopped/finished root closes child windows (CPU children keep
  // emitting through a root Finish until their own Life Time).
  if (host.rootScope.ended()) {
    childEnd = spawnable_host_detail::ScopeRecord::closedAt(childEnd, host.rootScope.age);
  }
  endTime = childEnd;
  return Result::Ok;
}

auto SpawnableHost::scopeClock(const SpawnableScope &scope, ScopeClock &clock) const noexcept -> Result {
  clock = {};
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  auto &host = *impl_;
  if (scope.kind == SpawnableScopeKind::Effect) {
    clock = {host.rootScope.age, host.rootScope.age, host.realElapsed, host.realElapsed, host.frameDelta, 0};
    const auto life = host.rootScope.life; // the effect's own: nothing changes it
    if (std::isfinite(life)) clock.normalizedAge = clock.age < life ? clock.age / life : 1;
    return Result::Ok;
  }
  const auto state = host.findTemplate(scope.containerId);
  const auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) {
    return Result::InvalidHandle;
  }
  clock = {std::max(0.0, ticks::elapsedSeconds(host.rootScope.age, instance->start)), host.rootScope.age, host.realElapsed,
           std::max(0.0, ticks::elapsedSeconds(host.realElapsed, instance->realStart)), host.frameDelta, 0};
  if (const auto *const pause = host.pauseOf(scope)) { // #515
    const auto now = host.timesOf(*instance, host.rootScope.age);
    clock.effectAge = now.effectTime;
    clock.realEffectAge = now.realEffectTime;
    if (pause->held) clock.frameDelta = 0;
  }
  // Not the record's life: an instance without a Life Time that ends by itself gets one then (endScope).
  auto life = LifetimeSample{};
  if (state->pool->lifetime(instance->id, life) == Result::Ok) clock.normalizedAge = life.normalizedAge;
  return Result::Ok;
}

auto SpawnableHost::plan() const noexcept -> const std::shared_ptr<const host::EffectPlan> & { return impl_->plan; }

auto SpawnableHost::deliveries() const noexcept -> std::uint32_t {
  const auto &host = *impl_;
  auto marks = std::uint32_t{};
  if (host.eventCount || host.pendingForceEventHead < host.pendingForceEvents.size()) marks |= kLbDeliveryEvents;
  // An open step of Signal properties is closed by the read (popGameIoEvent), also when no event waits.
  const auto *properties = host.signalProperties();
  if ((host.gameIo && host.gameIo->queuedEvents()) || !host.childGameEvents.empty() || (properties && properties->isOpen()))
    marks |= kLbDeliveryGameIo;
  if (hasWaitingGlobalSignals()) marks |= kLbDeliveryGlobals;
  return marks;
}

auto SpawnableHost::popEvent(SpawnableHostEvent &out) noexcept -> bool {
  auto &host = *impl_;
  if (host.eventCount) host.readSinceAsked = true;
  if (!host.eventCount) {
    if (host.pendingForceEventHead >= host.pendingForceEvents.size()) {
      return false;
    }
    out = host.pendingForceEvents[host.pendingForceEventHead++];
    if (host.pendingForceEventHead == host.pendingForceEvents.size()) {
      host.pendingForceEvents.clear();
      host.pendingForceEventHead = 0;
    }
    return true;
  }
  out = host.events[host.eventHead];
  host.eventHead = (host.eventHead + 1) % host.events.size();
  --host.eventCount;
  if (host.eventCount < host.events.size() &&
      host.pendingForceEventHead < host.pendingForceEvents.size()) {
    host.events[(host.eventHead + host.eventCount++) % host.events.size()] =
        host.pendingForceEvents[host.pendingForceEventHead++];
    if (host.pendingForceEventHead == host.pendingForceEvents.size()) {
      host.pendingForceEvents.clear();
      host.pendingForceEventHead = 0;
    }
  }
  return true;
}

auto SpawnableHost::popGameIoEvent(NamedIoEvent &out) noexcept -> bool {
  if (const auto *properties = impl_->signalProperties(); properties && properties->isOpen() && !impl_->operationActive) {
    (void)impl_->closeSignalStep(); // a global Signal was heard, and no step came after it
  }
  if (impl_->gameIo && impl_->gameIo->popEvent(out)) {
    out.effect = impl_->play.id;
    impl_->readSinceAsked = true;
    return true;
  }
  if (impl_->childGameEvents.empty()) {
    return false;
  }
  impl_->readSinceAsked = true;
  impl_->childGameEvents.front(out);
  impl_->childGameEvents.pop();
  out.effect = impl_->play.id;
  return true;
}

auto SpawnableHost::activeCount() const noexcept -> std::size_t {
  return impl_->activeCount();
}

auto SpawnableHost::rootEnding() const noexcept -> bool {
  return impl_->rootScope.ending && !impl_->rootScope.ended();
}
auto SpawnableHost::rootFinished() const noexcept -> bool {
  return impl_->rootScope.finished;
}

auto SpawnableHost::package() const noexcept -> const SpawnablePackage & {
  return impl_->packageData;
}

auto SpawnableHost::frameInputPorts() const noexcept -> const host::FrameInputPorts & { return impl_->frameInputPorts; }

SpawnableHost::SpawnableHost(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}
SpawnableHost::~SpawnableHost()
{
  if (impl_) endPlay(impl_->endReason());
  if (impl_) impl_->disconnectGpuSources();
  // #289: a destroyed host leaves the effect world that kept it for game-tag operations.
  if (impl_ && impl_->effectWorld) impl_->effectWorld->forgetInstance(this);
  if (impl_ && !impl_->packageData.globals.empty()) (void)setGlobalGameIo(nullptr); // #290: while the ports live
}

auto SpawnableHost::create(SpawnablePackage package,
                           const SpawnableHostOptions &options,
                           std::unique_ptr<SpawnableHost> &out) -> Result {
  return create(std::move(package), options, nullptr, 0, out);
}

auto SpawnableHost::create(SpawnablePackage package,
                           const SpawnableHostOptions &options,
                           const CustomNodeDescriptor *registry,
                           std::size_t registryCount,
                           std::unique_ptr<SpawnableHost> &out) -> Result {
  out.reset();
  try {
    return create(std::make_shared<const SpawnablePackage>(std::move(package)), options, registry, registryCount,
                  out);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}

auto SpawnableHost::create(std::shared_ptr<const SpawnablePackage> package,
                           const SpawnableHostOptions &options,
                           const CustomNodeDescriptor *registry,
                           std::size_t registryCount,
                           std::unique_ptr<SpawnableHost> &out) -> Result {
  out.reset();
  if (!package) return Result::InvalidArgument;
  try {
    return create(std::make_shared<const host::EffectPlan>(std::move(package)), options, registry, registryCount, out);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}

auto SpawnableHost::create(std::shared_ptr<const host::EffectPlan> plan,
                           const SpawnableHostOptions &options,
                           const CustomNodeDescriptor *registry,
                           std::size_t registryCount,
                           std::unique_ptr<SpawnableHost> &out) -> Result {
  out.reset();
  if ((registryCount != 0 && registry == nullptr) || !plan) {
    return Result::InvalidArgument;
  }
  try {
    const auto facts = std::static_pointer_cast<const Impl::RenderFacts>(plan->hostFacts());
    auto impl = std::make_unique<Impl>(std::move(plan), options);
    if (registryCount != 0) {
      if (registryCount > impl->projectDescriptors.max_size()) {
        return Result::InvalidArgument;
      }
      impl->projectDescriptors.assign(registry, registry + registryCount);
    }
    auto result = nextHostGeneration(impl->debugGeneration);
    if (result != Result::Ok) return result;
    result = impl->initialize();
    if (result != Result::Ok) {
      return result;
    }
    impl->configureExecutionSafety();
    impl->frameInputPorts = host::FrameInputPorts::of(impl->packageData);
    impl->findPointSetCurveSlots();
    result = impl->useFacts(*facts);
    if (result == Result::Ok) impl->readRadialBlurs(); // #556
    if (result != Result::Ok) return result;
    out.reset(new SpawnableHost(std::move(impl)));
    return Result::Ok;
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}
} // namespace liberafx
