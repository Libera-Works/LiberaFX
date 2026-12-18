#include "LbSpawnableHostInternal.h"
#include "LbPhaseTimers.h"
#include "liberafx/LbEffectWorld.h"
#include "liberafx/detail/LbJson.h"
#include "liberafx/LbTicks.h"
#include "LbWorldFieldFluids.h"
#include "liberafx/host/LbPackagePreviewContract.h"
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

void SpawnableHost::captureWorldFields(world_field::Frame &frame) const {
  phase_timers::Scope capturePhase{phase_timers::Phase::FieldCapture};
  const auto &host = *impl_;
  const auto instance = reinterpret_cast<std::uintptr_t>(this);
  // #144 stage 5: everything this effect adds crosses into the frame's Field space with O - F (double).
  const auto offset = host.fieldOffset(frame);
  if (host.cpuParticles && !host.rootFinished && host.cpuParticles->usesWorldFields())
    host.cpuParticles->captureWorldFields(frame, instance, host.rootAge, nullptr, offset.data());
  // Local Fields (#120): a child's scope ages, nearest first up to the root, by the parent instance chain
  // (a child's ownerTag is its parent instance's scopeTag).
  // The scratch vectors are reserved at pool preparation, so this does not allocate per frame.
  const auto usesFields = std::any_of(host.templates.begin(), host.templates.end(), [](const auto &state) {
    return std::any_of(state->instances.begin(), state->instances.end(), [](const auto &child) {
      return child.cpuParticles && child.cpuParticles->usesWorldFields();
    });
  });
  if (usesFields) {
    auto &owners = host.captureOwners;
    owners.clear();
    for (const auto &state : host.templates)
      for (const auto &child : state->instances)
        if (child.scopeTag != 0) {
          // Sorted insert (no temporary buffer); after equal tags, so the first instance wins as a map's emplace.
          const auto at = std::upper_bound(owners.begin(), owners.end(), child.scopeTag,
                                           [](std::uint64_t value, const auto &item) { return value < item.first; });
          owners.emplace(at, child.scopeTag, &child);
        }
    const auto findOwner = [&](std::uint64_t tag) -> const Impl::InstanceInfo * {
      const auto found = std::lower_bound(owners.begin(), owners.end(), tag,
                                          [](const auto &item, std::uint64_t value) { return item.first < value; });
      return found != owners.end() && found->first == tag ? found->second : nullptr;
    };
    auto &scopeTimes = host.captureScopeTimes;
    for (const auto &state : host.templates)
      for (const auto &child : state->instances)
        if (child.cpuParticles && child.cpuParticles->usesWorldFields()) {
          scopeTimes.assign(1, ticks::elapsedSeconds(host.rootAge, child.start));
          auto owner = findOwner(child.ownerTag);
          for (std::size_t depth = 0; owner && depth < Impl::kLbMaxScopeDepth; ++depth) {
            scopeTimes.push_back(ticks::elapsedSeconds(host.rootAge, owner->start));
            owner = findOwner(owner->ownerTag);
          }
          scopeTimes.push_back(host.rootAge);
          child.cpuParticles->captureWorldFields(frame, instance, ticks::elapsedSeconds(host.rootAge, child.start), &scopeTimes,
                                                 offset.data());
        }
  }
  if (host.rootFinished) return;
  for (const auto &gpu : host.gpuFieldSources) {
    gpu->collected = false;
    // #153: transformed straight into the frame's recycled source buffers (no per-host staging copy).
    auto &source = frame.beginSource(instance, reinterpret_cast<std::uintptr_t>(gpu.get()), gpu->tags, &gpu->collected);
    auto &points = source.points;
    points.assign(gpu->points.size(), 0.0);
    const auto placement = world_field::multiply(offset, gpu->drawMatrix);
    for (std::size_t i = 0; i + 2 < gpu->points.size(); i += 3)
      world_field::transformPoint(placement, &gpu->points[i], &points[i]);
    source.ids.assign(gpu->ids.begin(), gpu->ids.end());
    source.colors.assign(points.size() / 3, 0xFFFFFFFFu);
  }
  for (const auto &item : host.fluidFieldSources) {
    item->collected = false;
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
    item->fluid->instance = instance;
    item->fluid->collected = &item->collected;
    frame.addFluid(item->fluid);
  }
  for (const auto &item : host.particleFieldSources) {
    item->collected = false;
    item->grid->instance = instance;
    item->grid->collected = &item->collected;
    frame.addParticleGrid(item->grid);
  }
}

auto SpawnableHost::setFluidFieldSource(std::uint32_t source, const char *const *tags, std::size_t tagCount,
                                        const double *domainToEffect, const double *boxMin, const double *boxSize,
                                        const std::uint32_t *dims, const float *cells) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) return Result::Busy;
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  auto found = std::find_if(host.fluidFieldSources.begin(), host.fluidFieldSources.end(),
                            [&](const auto &item) { return item->source == source; });
  if (tagCount == 0) {
    if (found != host.fluidFieldSources.end()) host.fluidFieldSources.erase(found);
    return Result::Ok;
  }
  if (!tags || tagCount > 64 || !domainToEffect || !boxMin || !boxSize || !dims) return Result::InvalidArgument;
  try {
    auto fluid = std::make_shared<world_field::Fluid>();
    for (std::size_t i = 0; i < tagCount; ++i) {
      if (!tags[i]) return Result::InvalidArgument;
      fluid->tags.emplace_back(tags[i]);
    }
    std::sort(fluid->tags.begin(), fluid->tags.end());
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

bool SpawnableHost::fluidFieldSourceCollected(std::uint32_t source) const noexcept {
  for (const auto &item : impl_->fluidFieldSources)
    if (item->source == source) return item->collected;
  return false;
}

auto SpawnableHost::setGpuFieldSource(std::uint32_t source, const char *const *tags, std::size_t tagCount,
                                      const double *points, const std::uint64_t *ids, std::size_t count) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) return Result::Busy;
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  if ((tagCount && !tags) || (count && (!points || !ids)) || tagCount > 64 || count > (1u << 20)) return Result::InvalidArgument;
  for (std::size_t i = 0; i < count * 3; ++i)
    if (!std::isfinite(points[i])) return Result::InvalidArgument;
  auto found = std::find_if(host.gpuFieldSources.begin(), host.gpuFieldSources.end(),
                            [&](const auto &item) { return item->source == source; });
  if (tagCount == 0) {
    if (found != host.gpuFieldSources.end()) host.gpuFieldSources.erase(found);
    return Result::Ok;
  }
  try {
    if (found == host.gpuFieldSources.end()) {
      host.gpuFieldSources.push_back(std::make_unique<Impl::GpuFieldSource>());
      found = std::prev(host.gpuFieldSources.end());
      (*found)->source = source;
    }
    auto &entry = **found;
    entry.tags.clear();
    for (std::size_t i = 0; i < tagCount; ++i) {
      if (!tags[i]) return Result::InvalidArgument;
      entry.tags.emplace_back(tags[i]);
    }
    std::sort(entry.tags.begin(), entry.tags.end());
    entry.points.assign(points, points + count * 3);
    entry.ids.assign(ids, ids + count);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

auto SpawnableHost::setGpuFieldSourceDrawMatrix(std::uint32_t source, const double *values) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) return Result::Busy;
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
  if (host.cpuParticles && host.cpuParticles->usesWorldFields())
    host.cpuParticles->bindWorldFields(frame, instance, host.rootAge, offset.data());
  for (auto &state : host.templates)
    for (auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesWorldFields())
        child.cpuParticles->bindWorldFields(frame, instance, host.rootAge, offset.data());
}

auto SpawnableHost::setCoordinateBasis(const CoordinateBasis& basis) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->operationActive || impl_->started) return Result::Busy;
  if (!validCoordinateBasis(basis)) return Result::InvalidArgument;
  impl_->coordinateBasis = basis;
  return Result::Ok;
}
auto SpawnableHost::coordinateBasis() const noexcept -> CoordinateBasis { return impl_->coordinateBasis; }
auto SpawnableHost::hostQuality() const noexcept -> HostQualitySnapshot { return impl_->quality; }
auto SpawnableHost::topologyBackend() const noexcept -> TopologyBackend { return impl_->options.topologyBackend; }
auto SpawnableHost::setGameSpatialProperty(const char* name, SpatialValueKind kind,
    const double* values, std::size_t width) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, kind, false, values, width, converted.data());
  return result == Result::Ok ? setGamePropertyImpl(name, converted.data(), width) : result;
}

auto SpawnableHost::requestNaturalEnd() -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return requestNaturalEndImpl();
}
auto SpawnableHost::requestNaturalEndImpl() -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (!host.started || host.rootStopped) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.rootEnding || host.rootFinished) {
    return Result::Ok;
  }
  auto result = host.lifecycle->requestNaturalEnd();
  if (result == Result::Ok) {
    host.rootEnding = true;
    host.markRootEmissionEnd(host.rootAge);
    result = host.notifyOwnerDestroy(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  if (result != Result::Ok) {
    host.failure = result;
  }
  return result;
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
  auto operation = OwnerOperation(host.operationActive);
  if (host.topologyContinuation) {
    host.topologyContinuation->cancel();
  }
  host.invalidateTopologyEpoch();
  host.clearTopologyCapture();
  host.clearTopologyCoordinators();
  if (host.rootStopped) {
    return Result::NotReady;
  }
  for (const auto &state : host.templates) {
    auto result = state->pool->reset();
    if (result != Result::Ok) {
      if (host.options.cpuTopologyJournal) {
        host.failure = result;
      }
      return result;
    }
  }
  auto result = host.pump(host.started ? host.rootAge : 0);
  if (result != Result::Ok) {
    if (host.options.cpuTopologyJournal) {
      host.failure = result;
    }
    return result;
  }
  if (host.started && !host.rootFinished) {
    result = host.lifecycle->stop();
    if (result != Result::Ok) {
      if (host.options.cpuTopologyJournal) {
        host.failure = result;
      }
      return result;
    }
  }
  host.scheduledRoutes.clear();
  host.ownerNotices.clear();
  host.discardChildGameEvents({});
  if (host.cpuParticles)
  {
    host.cpuParticles->clear();
  }
  host.rootStopped = true;
  return Result::Ok;
}

auto SpawnableHost::notifyEndRequest(const SpawnableScope &scope,
                                     const std::uint8_t nodeId[16]) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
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
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (!host.started || host.rootStopped || host.rootFinished) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto state = host.findTemplate(scope.containerId);
  if (!state || !host.findInstance(*state, scope.instanceId)) {
    return Result::InvalidHandle;
  }
  auto result = state->pool->dispatchSignal(
      scope.instanceId, nodeId, host.rootAge, host.options.instructionBudget);
  if (result == Result::NodeNotFound) {
    return result; // #290: the instance has no such signal; nothing ran
  }
  if (result == Result::Ok) {
    result = host.pump(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.beginAutoEnd(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.notifyOwnerDestroy(host.rootAge);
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
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (host.topologyCaptureToken) {
    if (scope.kind != SpawnableScopeKind::Effect && host.failure == Result::Ok) {
      // The unacknowledged batch may belong to a different surviving scope.
      host.failure = Result::NotReady;
    }
    host.clearTopologyCapture();
  }
  try {
    auto result = host.forceTerminate(scope);
    host.reclaimRetiredTopologyCoordinators();
    if (result != Result::Ok && host.options.cpuTopologyJournal) {
      host.failure = result;
    }
    return result;
  } catch (const std::bad_alloc &) {
    host.reclaimRetiredTopologyCoordinators();
    if (host.options.cpuTopologyJournal) {
      host.failure = Result::InsufficientWork;
    }
    return Result::InsufficientWork;
  } catch (...) {
    host.reclaimRetiredTopologyCoordinators();
    if (host.options.cpuTopologyJournal) {
      host.failure = Result::NotReady;
    }
    return Result::NotReady;
  }
}

auto SpawnableHost::debugGeneration() const noexcept -> std::uint64_t {
  return impl_->debugGeneration;
}
auto SpawnableHost::cpuTopologyStreams(SpawnableCpuTopologyStream *output,
    std::size_t capacity, std::size_t &written, std::size_t &required) const noexcept -> Result {
  written = 0;
  required = 0;
  if (&written == &required || (capacity && !output)) {
    return Result::InvalidArgument;
  }
  const auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.topologyCaptureToken) {
    return Result::Busy;
  }
  if (!host.options.cpuTopologyJournal || !host.options.cpuTopologyRequireCoordinator || host.pendingPump) {
    return Result::NotReady;
  }
  if (host.rootStopped || host.rootForced) {
    return Result::Ok;
  }
  auto countWorld = [&](const CpuParticleWorld *world) -> Result {
    if (!world) {
      return Result::Ok;
    }
    const auto status = world->lifecycleJournalsStatus();
    if (status != Result::Ok) {
      return status;
    }
    const auto count = world->systemCount();
    if (count > (std::numeric_limits<std::size_t>::max)() - required) {
      return Result::ArithmeticOverflow;
    }
    required += count;
    return Result::Ok;
  };
  if (!host.rootFinished) {
    const auto status = countWorld(host.cpuParticles.get());
    if (status != Result::Ok) {
      required = 0;
      return status;
    }
  }
  for (const auto &state : host.templates) {
    for (const auto &instance : state->instances) {
      const auto status = countWorld(instance.cpuParticles.get());
      if (status != Result::Ok) {
        required = 0;
        return status;
      }
    }
  }
  if (capacity < required) {
    return Result::InsufficientWork;
  }
  auto cursor = std::size_t{};
  auto copyWorld = [&](const CpuParticleWorld *world, const SpawnableScope &scope) {
    if (!world) {
      return;
    }
    for (auto index = std::size_t{}; index < world->systemCount(); ++index) {
      auto &stream = output[cursor++];
      stream = {};
      stream.target = {host.debugGeneration, scope};
      (void)world->systemIdAt(index, stream.systemId);
    }
  };
  if (!host.rootFinished) {
    copyWorld(host.cpuParticles.get(), {});
  }
  for (const auto &state : host.templates) {
    for (const auto &instance : state->instances) {
      auto scope = SpawnableScope{};
      scope.kind = SpawnableScopeKind::Instance;
      std::copy_n(state->data->containerId.data(), 16, scope.containerId);
      scope.instanceId = instance.id;
      copyWorld(instance.cpuParticles.get(), scope);
    }
  }
  written = cursor;
  return Result::Ok;
}

auto SpawnableHost::debugTarget(const SpawnableScope &scope,
                                SpawnableDebugTarget &out) noexcept -> Result {
  out = {};
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  if (scope.kind == SpawnableScopeKind::Effect) {
    if (!impl_->rootInstance || impl_->rootFinished || impl_->rootForced) {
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
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (!target.hostGeneration ||
      target.hostGeneration != impl_->debugGeneration) {
    return Result::InvalidHandle;
  }
  if (!validScope(target.scope)) {
    return Result::InvalidArgument;
  }
  if (target.scope.kind == SpawnableScopeKind::Effect) {
    if (!impl_->rootInstance ||
        (hooks.beforeNode && (impl_->rootFinished || impl_->rootForced))) {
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
  }
  return result;
}

auto SpawnableHost::rootValue(const std::uint8_t nodeId[16], double out[4],
                              std::uint8_t &width) const -> Result {
  if (!nodeId || !out) {
    return Result::InvalidArgument;
  }
  const auto outputStatus = impl_->topologyOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  if (impl_->rootForced) {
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
  const auto outputStatus = impl_->topologyOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  auto state = impl_->findTemplate(containerId);
  if (!state || !impl_->findInstance(*state, instanceId)) {
    return Result::InvalidHandle;
  }
  const auto result = impl_->readChild(*state, instanceId, nodeId, out, width);
  if (result != Result::Ok || !impl_->ownerCorrectionActive) return result;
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
  const auto outputStatus = host.topologyOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto rootEnd = host.rootEmissionEnd;
  if ((host.rootFinished || host.rootStopped) && !(rootEnd <= host.rootAge)) {
    rootEnd = host.rootAge;
  }
  if (scope.kind == SpawnableScopeKind::Effect) {
    endTime = rootEnd;
    return Result::Ok;
  }
  auto state = host.findTemplate(scope.containerId);
  auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) {
    return Result::InvalidHandle;
  }
  // Mirrors the CPU predicate: a child emits only while at < start + life.
  // A child is not stopped by its owner's natural end; that is authored.
  auto childEnd = ticks::add(instance->start, instance->life);
  if (instance->retiring && !(childEnd <= host.rootAge)) {
    childEnd = host.rootAge;
  }
  // Only a stopped/finished root closes child windows (CPU children keep
  // emitting through a root natural end until their own Life Time).
  if ((host.rootFinished || host.rootStopped) && !(childEnd <= host.rootAge)) {
    childEnd = host.rootAge;
  }
  endTime = childEnd;
  return Result::Ok;
}

auto SpawnableHost::popEvent(SpawnableHostEvent &out) noexcept -> bool {
  auto &host = *impl_;
  // Strict host execution must not let a reentrant callback consume events
  // belonging to an operation that has not completed yet.
  if (host.options.cpuTopologyRequireCoordinator &&
      (host.operationActive || host.failure != Result::Ok)) {
    return false;
  }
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
  if (impl_->options.cpuTopologyRequireCoordinator &&
      (impl_->operationActive || impl_->failure != Result::Ok)) {
    return false;
  }
  if (impl_->gameIo && impl_->gameIo->popEvent(out)) {
    return true;
  }
  if (!impl_->childGameCount) {
    return false;
  }
  out = impl_->childGameEvents[impl_->childGameHead];
  impl_->childGameHead =
      (impl_->childGameHead + 1) % impl_->childGameEvents.size();
  --impl_->childGameCount;
  return true;
}

auto SpawnableHost::activeCount() const noexcept -> std::size_t {
  return impl_->activeCount();
}

auto SpawnableHost::rootFinished() const noexcept -> bool {
  return impl_->rootFinished;
}

auto SpawnableHost::hasCpuParticleEvents() const noexcept -> bool {
  if (impl_->topologyOutputStatus() != Result::Ok) {
    return false;
  }
  if (impl_->cpuParticles && impl_->cpuParticles->pendingEventCount() != 0) {
    return true;
  }
  for (const auto &state : impl_->templates) {
    for (const auto &instance : state->instances) {
      if (instance.cpuParticles &&
          instance.cpuParticles->pendingEventCount() != 0) {
        return true;
      }
    }
  }
  return !impl_->retiredCpuEvents.empty();
}

auto SpawnableHost::package() const noexcept -> const SpawnablePackage & {
  return impl_->packageData;
}

SpawnableHost::SpawnableHost(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}
SpawnableHost::~SpawnableHost()
{
  // #289: a destroyed host leaves the effect world that kept it for game-tag operations.
  if (impl_ && impl_->effectWorld) impl_->effectWorld->forgetInstance(this);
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
  if ((registryCount != 0 && registry == nullptr) || !package) {
    return Result::InvalidArgument;
  }
  try {
    auto impl = std::make_unique<Impl>(std::move(package), options);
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
    // #283: the Draw Matrix rows that follow the owner, from every scope's render configuration.
    result = impl->loadOwnerDrawRows(impl->packageData.rootRenderConfiguration);
    for (const auto &template_ : impl->packageData.templates)
      if (result == Result::Ok) result = impl->loadOwnerDrawRows(template_.renderConfiguration);
    if (result != Result::Ok) return result;
    // #146: the project's default tier, applied until the game provides one.
    if (const auto& render = impl->packageData.rootRenderConfiguration; !render.empty())
    {
      auto root = json::Value{};
      if (json::parse(std::string_view(reinterpret_cast<const char*>(render.data()), render.size()), root) &&
          root.isObject() && root.has("defaultQualityTier"))
      {
        const auto tier = root["defaultQualityTier"].integer(-1);
        if (tier < 0 || tier > static_cast<std::int64_t>(HostQualityTier::Cinematic)) return Result::InvalidBinary;
        impl->packageDefaultTier = static_cast<HostQualityTier>(tier);
        // Instances created before the game sets a tier start at it (they take impl->quality).
        impl->quality = HostQualitySnapshot{HostQualityAvailability::Known, *impl->packageDefaultTier,
            HostQualitySource::PlatformPolicy, 0};
      }
      // #231: the rows set to Stop.
      if (root.isObject())
        if (const auto stops = impl->loadQualityStops(root); stops != Result::Ok) return stops;
      // #233: the effect's budget group, priority and When over budget.
      if (root.isObject())
        if (const auto budget = impl->loadBudget(root); budget != Result::Ok) return budget;
      // #289: the effect's game tags (the team's rules; never the effect tags of World Fields).
      if (const auto tags = impl->loadGameTags(root); tags != Result::Ok) return tags;
    }
    out.reset(new SpawnableHost(std::move(impl)));
    return Result::Ok;
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}
} // namespace liberafx
