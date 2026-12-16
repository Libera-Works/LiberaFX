#include "LbSpawnableHostInternal.h"
#include "LbNamedIoInternal.h"
#include "liberafx/LbTicks.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace liberafx::spawnable_host_detail {
void pendingCpuWorldTouched() noexcept {
  std::fputs("LIBERA FX: a Spawnable instance's CPU world was used while its advance was pending (#264: a missed "
             "flushCpuStep)\n", stderr);
  std::abort();
}

struct CpuStep final {
  CpuParticleWorld *world = nullptr;
  double time = 0;
  double frameDelta = 0;
  std::size_t instructionBudget = 0;
  bool emitting = false;
  bool prepare = false;
  bool deliverSignals = false;
  bool advance = true;
  HostQualitySnapshot quality{};
  Result *journalFailure = nullptr;
};

auto runCpuStep(void *context, Instance &instance) noexcept -> Result {
  auto &step = *static_cast<CpuStep *>(context);
  if (!step.world) {
    return Result::Ok;
  }
  auto result = Result::Ok;
  if (step.prepare) {
    result = step.world->prepare(instance);
  }
  if (result == Result::Ok && step.deliverSignals) {
    result = step.world->deliverSignals(instance, step.time,
                                         step.instructionBudget);
  }
  if (result == Result::Ok && step.advance) {
    result = step.world->advance(instance, step.time, step.emitting,
                                 step.quality, step.frameDelta);
  }
  if (result != Result::Ok && step.journalFailure) {
    // QueueRejected from CPU simulation is not the host event-ring
    // backpressure case: the world may have invalidated its journal.
    *step.journalFailure = result;
  }
  return result;
}
} // namespace liberafx::spawnable_host_detail

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::Impl::applyCaptures(
    TemplateState &state, GeneratorInstanceId id,
    const std::optional<std::vector<SpawnablePackageCapture>> &inputs,
    bool live, std::uint64_t ownerTag) -> Result {
  if (!inputs || inputs->empty()) {
    return Result::Ok;
  }
  auto &captures = captureScratch;
  captures.clear();
  if (captures.capacity() < 256) captures.reserve(256); // the most one call appends (appendCapture)
  for (const auto &binding : *inputs) {
    auto values = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto result = readOwner(ownerTag,
                            binding.sourceContainerId
                                ? binding.sourceContainerId->data()
                                : nullptr,
                            binding.sourceNodeId.data(), values.data(), width,
                            sourcePort(binding));
    if (result != Result::Ok) {
      return result;
    }
    result = appendCapture(captures, binding, values.data(), width);
    if (result != Result::Ok) {
      return result;
    }
  }
  return live ? state.pool->setLive(id, captures.data(), captures.size())
              : state.pool->setCaptured(id, captures.data(), captures.size());
}

// Phase progress is local to the current call. A failed phase can have
// consumed events and must not be replayed as a continuation.
auto SpawnableHost::Impl::startRootBoundary(StartBoundaryPhase &phase) -> Result {
  while (phase != StartBoundaryPhase::Done) {
    auto result = Result::Ok;
    auto next = StartBoundaryPhase::Done;
    switch (phase) {
    case StartBoundaryPhase::Pump:
      result = pump(0);
      next = StartBoundaryPhase::Dispatch;
      break;
    case StartBoundaryPhase::Dispatch:
      result = dispatchScheduled(0);
      next = StartBoundaryPhase::AutoEnd;
      break;
    case StartBoundaryPhase::AutoEnd: {
      if (topologyContinuation) {
        auto began = false;
        result = tryBeginAutoEnd(0, began);
        next = began ? StartBoundaryPhase::AutoEndFinish : StartBoundaryPhase::Notify;
      } else {
        result = beginAutoEnd(0);
        next = StartBoundaryPhase::Notify;
      }
      break;
    }
    case StartBoundaryPhase::AutoEndFinish:
      result = finishIfQuiescent();
      next = StartBoundaryPhase::Notify;
      break;
    case StartBoundaryPhase::Notify:
      result = notifyOwnerDestroy(0);
      next = StartBoundaryPhase::Finish;
      break;
    case StartBoundaryPhase::Finish:
      result = finishIfQuiescent();
      next = StartBoundaryPhase::Done;
      break;
    default:
      return Result::InvalidArgument;
    }
    if (result != Result::Ok) {
      return result;
    }
    phase = next;
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::startRoot(double initialFrameDelta) -> Result {
  if (started) {
    return Result::Ok;
  }
  auto result = fixOrigin();
  if (result != Result::Ok) {
    return result;
  }
  rootInstance->setInstanceSeed(rootInstanceSeed()); // #213: Effect Graph and Emission Random nodes
  result = rootInstance->setHostQuality(quality);
  if (result != Result::Ok) {
    return result;
  }
  result = rootInstance->setTimeContext(0, initialFrameDelta, realTimeAt(0), realTimeAt(0), realFrameDelta);
  if (result != Result::Ok) {
    return result;
  }
  // #101: Emission graphs read Point Set counts already at the start burst.
  result = cpuParticles->publishPointSetCounts(*rootInstance);
  if (result != Result::Ok) {
    return result;
  }
  auto sample = LifetimeSample{};
  const auto *startNode =
      packageData.onStartNodeId ? packageData.onStartNodeId->data() : nullptr;
  result = lifecycle->start(Lifetime::infinite(), startNode,
                            options.instructionBudget, sample);
  if (result != Result::Ok) {
    return result;
  }
  started = true;
  rootAge = 0;
  time = 0;
  rootEnding = sample.expired;
  rootEmissionEnd = std::numeric_limits<double>::infinity();
  markRootEmissionEnd(0);
  result = cpuParticles->advance(*rootInstance, 0, !rootEnding, quality, initialFrameDelta);
  if (result != Result::Ok)
  {
    failure = result;
    return result;
  }
  auto localPhase = StartBoundaryPhase::Pump;
  auto &phase = topologyContinuation ? topologyContinuation->scheduler().start : localPhase;
  phase = StartBoundaryPhase::Pump;
  return startRootBoundary(phase);
}

auto SpawnableHost::Impl::evaluateParent(double at) -> Result {
  if (!std::isfinite(at) || at < rootAge) {
    return Result::InvalidArgument;
  }
  if (at == rootAge) {
    return Result::Ok;
  }
  rootInstance->setInstanceSeed(rootInstanceSeed()); // #213
  auto result = rootInstance->setHostQuality(quality);
  if (result != Result::Ok) {
    return result;
  }
  result = rootInstance->setTimeContext(at, frameDelta, realTimeAt(at), realTimeAt(at), realFrameDelta);
  if (result != Result::Ok) {
    return result;
  }
  if (rootEnding) {
    result = lifecycle->drain(at);
    if (result == Result::Ok) {
      rootAge = at;
    }
    return result;
  }
  auto sample = LifetimeSample{};
  result = lifecycle->advance(at, sample);
  if (result == Result::Ok) {
    rootAge = sample.age;
    rootEnding = sample.expired;
    markRootEmissionEnd(rootAge);
  }
  return result;
}

auto SpawnableHost::Impl::evaluateFrame(double at) -> Result {
  auto cpuResult = cpuParticles->prepare(*rootInstance);
  if (cpuResult != Result::Ok)
  {
    failure = cpuResult;
    return cpuResult;
  }
  auto result = evaluateParent(at);
  if (result != Result::Ok) {
    return result;
  }
  result = applyAuthoredForce();
  if (result != Result::Ok || rootForced) {
    return result;
  }
  result = cpuParticles->deliverSignals(*rootInstance, at, options.instructionBudget);
  if (result == Result::Ok)
  {
    result = cpuParticles->advance(*rootInstance, at, !rootEnding, quality, frameDelta);
  }
  if (result != Result::Ok)
  {
    failure = result;
    return result;
  }
  return advanceInstances(at);
}

// The Spawnable instances, depth by depth and template by template. #264: each instance's CPU particle world advance
// is recorded where it ran (deferCpuStep) and the template's recorded ones run after its last instance
// (runCpuGroup), so they can go to the game's threads together; whatever needs one of those worlds sooner advances it
// first (flushCpuStep). Every way out runs what is recorded, so the frame ends with every world advanced.
auto SpawnableHost::Impl::advanceInstances(double at) -> Result {
  auto result = advanceInstanceLoop(at);
  const auto grouped = runCpuGroup();
  return result != Result::Ok ? result : grouped;
}

auto SpawnableHost::Impl::advanceInstanceLoop(double at) -> Result {
  auto result = Result::Ok;
  auto idsLease = ScratchLease<GeneratorInstanceId>(scratchInstanceIds);
  const auto pass = ++evaluationPass;
  for (auto round = 0u; round < 128; ++round) {
    auto foundPending = false;
    for (auto depth = std::uint8_t{1}; depth <= 12; ++depth) {
      for (auto &statePointer : templates) {
      auto &state = *statePointer;
      if (state.depth != depth) {
        continue;
      }
      auto &instanceIds = idsLease.value;
      instanceIds.clear();
      instanceIds.reserve(state.instances.size());
      for (const auto &instance : state.instances) {
        instanceIds.push_back(instance.id);
      }
      for (auto id : instanceIds) {
        auto instance = findInstance(state, id);
        if (!instance || instance->evaluatedPass == pass) {
          continue;
        }
        foundPending = true;
        instance->evaluatedPass = pass;
        auto ownerContext = OwnerTagOperation(currentOwnerTag,
                                              instance->scopeTag);
        auto cpuContext =
            CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
        if (instance->retiring) {
          if (instance->cpuParticles) {
            auto step = CpuStep{instance->cpuParticles.get(), at, frameDelta,
                                options.instructionBudget, false, true, true,
                                false, quality, options.cpuTopologyJournal ? &failure : nullptr};
            result = state.pool->withInstance(id, runCpuStep, &step);
            if (result == Result::Ok) {
              result = deferCpuStep(state, *instance, at, frameDelta, false, quality);
            }
            if (result != Result::Ok) {
              return result;
            }
          }
          continue;
        }
        result = state.pool->setHostQuality(id, quality);
        if (result != Result::Ok) {
          return result;
        }
        result = state.pool->setTimeContext(id, at, frameDelta, realTimeAt(at),
            std::max(0.0, ticks::elapsedSeconds(realTimeAt(at), instance->realStart)), realFrameDelta);
        if (result == Result::Ok) {
          result = applyCaptures(state, id, state.data->liveInputs, true,
                                 instance->ownerTag);
        }
        if (result == Result::Ok && instance->cpuParticles) {
          auto step = CpuStep{instance->cpuParticles.get(), at, frameDelta,
                              options.instructionBudget,
                              at < ticks::add(instance->start, instance->life),
                              true, false, false, quality, options.cpuTopologyJournal ? &failure : nullptr};
          result = state.pool->withInstance(id, runCpuStep, &step);
        }
        if (result == Result::Ok && state.data->endWhenIdle) {
          result = endInstanceIfIdle(state, *instance, at);
        }
        if (result == Result::Ok) {
          result = state.pool->evaluate(id, at);
        }
        if (result == Result::Ok && instance->cpuParticles) {
          auto step = CpuStep{instance->cpuParticles.get(), at, frameDelta,
                              options.instructionBudget,
                              at < ticks::add(instance->start, instance->life),
                              false, true, false, quality, options.cpuTopologyJournal ? &failure : nullptr};
          result = state.pool->withInstance(id, runCpuStep, &step);
          if (result == Result::Ok) {
            result = deferCpuStep(state, *instance, at, frameDelta, at < ticks::add(instance->start, instance->life),
                                  quality);
          }
        }
        if (result == Result::Ok) {
          result = pump(at);
        }
        if (result != Result::Ok) {
          return result;
        }
        if (rootForced) {
          return Result::Ok;
        }
      }
      result = runCpuGroup();
      if (result != Result::Ok) {
        return result;
      }
    }
    }
    if (!foundPending) {
      return Result::Ok;
    }
  }
  return Result::InstructionBudgetExceeded;
}

auto SpawnableHost::Impl::lifetimeless(const CpuParticleWorld *cpu, const std::array<std::uint8_t, 16> *container,
                                       const std::vector<std::uint8_t> &gpuContainersJson) const -> bool {
  if (!cpu || !cpu->lifetimeless()) {
    return false;
  }
  // The compiler writes the scope's GPU containers as a JSON array; "[]" (or nothing) means none.
  const auto gpu = std::count_if(gpuContainersJson.begin(), gpuContainersJson.end(), [](std::uint8_t byte) {
    return byte != '[' && byte != ']' && byte != ' ' && byte != '\t' && byte != '\r' && byte != '\n';
  });
  if (gpu != 0) {
    return false;
  }
  return std::none_of(templates.begin(), templates.end(), [container](const auto &state) {
    const auto &parent = state->data->parentContainerId;
    return container ? parent && *parent == *container : !parent;
  });
}

// #180: an Effect node plays a whole effect as a template. Like the effect root with End automatically when idle, an
// instance ends naturally once it cannot emit, holds no waiting Signals and owns no running child instances: its
// remaining particles finish their lives while it retires, and Destroy (natural) fires on the node afterwards.
auto SpawnableHost::Impl::endInstanceIfIdle(TemplateState &state, InstanceInfo &instance, double at) -> Result {
  if (instance.retiring || state.data->dynamicEmissionKeepAlive || std::isfinite(instance.life)) {
    return Result::Ok;
  }
  if (lifetimeless(instance.cpuParticles.get(), &state.data->containerId, state.data->gpuContainersJson)) {
    return Result::Ok;
  }
  if (instance.cpuParticles && (instance.cpuParticles->canEmit() || instance.cpuParticles->holdsIdle() ||
      instance.cpuParticles->hasPendingRoutes() || instance.cpuParticles->publishesFields(at))) {
    return Result::Ok;
  }
  for (const auto &child : templates) {
    for (const auto &item : child->instances) {
      if (item.ownerTag == instance.scopeTag && !item.retiring) {
        return Result::Ok;
      }
    }
  }
  auto due = double{};
  auto hasSignal = false;
  auto result = state.pool->nextDeferredSignal(instance.id, due, hasSignal);
  if (result != Result::Ok || hasSignal) {
    return result;
  }
  result = state.pool->endNow(instance.id, at);
  if (result == Result::Ok) {
    instance.life = std::max(0.0, ticks::elapsedSeconds(at, instance.start));
  }
  return result;
}

auto SpawnableHost::Impl::spawnRoute(const CapturedRoute &captured, double at)
    -> Result {
  const auto costScope = cost_timing::Scope{cost_timing::Section::Children}; // #271
  if (!captured.route) {
    return Result::InvalidBinary;
  }
  auto target = findTemplate(captured.route->targetContainerId.data());
  if (!target) {
    return Result::InvalidBinary;
  }
  if (target->qualityStopped) { // #231: stopped at this tier, the spawn is dropped
    ++target->qualitySkippedSpawns;
    return Result::Ok;
  }
  auto captures = captured.captures;
  for (const auto &binding : captured.route->captures) {
    if (binding.sourceContainerId) {
      continue;
    }
    auto result = appendParentCapture(captures, binding, captured.ownerTag);
    if (result != Result::Ok) {
      return result;
    }
  }
  auto id = GeneratorInstanceId{};
  auto spawnResult = target->pool->spawnTagged(at, captures.data(), captures.size(),
                                               captured.ownerTag, id);
  if (spawnResult != Result::Ok) return spawnResult;

  return Result::Ok;
}

auto SpawnableHost::Impl::dispatchOwnerSignal(std::uint64_t ownerTag,
                                               const std::uint8_t nodeId[16],
                                               double at) -> Result {
  if (!ownerTag) {
    auto result = evaluateParent(at);
    if (result == Result::Ok) {
      result = rootInstance->setTimeContext(at, frameDelta, realTimeAt(at), realTimeAt(at), realFrameDelta);
    }
    if (result == Result::Ok) {
      result = lifecycle->validateSignalTime(at);
    }
    if (result == Result::Ok) {
      result = rootInstance->dispatchSignal(nodeId, at,
                                            options.instructionBudget);
    }
    return result;
  }
  auto parentState = static_cast<TemplateState *>(nullptr);
  auto parent = static_cast<InstanceInfo *>(nullptr);
  if (!findScope(ownerTag, parentState, parent) || !parentState || !parent) {
    return Result::InvalidHandle;
  }
  if (const auto flushed = flushCpuStep(*parent); flushed != Result::Ok) { // #264
    return flushed;
  }
  return parentState->pool->dispatchSignal(
      parent->id, nodeId, at, options.instructionBudget);
}

auto SpawnableHost::Impl::processPoolEvent(TemplateState &state,
                                           const GeneratorEvent &event,
                                           double at) -> Result {
  if (event.kind == GeneratorEventKind::Spawn) {
    auto parentTag = std::uint64_t{};
    auto result = state.pool->ownerTag(event.instanceId, parentTag);
    if (result != Result::Ok) {
      return result;
    }
    if (!nextScopeTag || nextScopeTag == std::numeric_limits<std::uint64_t>::max()) {
      return Result::CounterOverflow;
    }
    const auto scopeTag = nextScopeTag++;
    state.instances.push_back(
        {event.instanceId, event.startTime,
         std::numeric_limits<double>::infinity(), parentTag, scopeTag});
    auto instance = findInstance(state, event.instanceId);
    if (!instance) {
      return Result::InvalidHandle;
    }
    instance->realStart = realTimeAt(event.startTime);
    if (!state.data->cpuPrograms.empty()) {
        if (retainForPool)
        {
            // #153: preparation made only a few; grow the bank in steps (allocates on this spawn only).
            if (state.idleCpuWorlds.empty())
            {
                result = prepareIdleCpuWorlds(
                    state, std::min(options.maxActivePerTemplate, state.preparedCpuWorlds + kLbIdleWorldGrowth));
                if (result == Result::Ok && state.idleCpuWorlds.empty()) result = Result::InsufficientWork;
            }
            if (result != Result::Ok || state.idleCpuWorlds.empty())
            {
                state.instances.pop_back();
                return result != Result::Ok ? result : Result::InsufficientWork;
            }
            instance->cpuParticles = std::move(state.idleCpuWorlds.back());
            state.idleCpuWorlds.pop_back();
            result = Result::Ok;
        }
        else if (!state.idleCpuWorlds.empty())
        {
            // #257: a world an ended instance of this template left (recycleCpuWorld), reset like a new one.
            instance->cpuParticles = std::move(state.idleCpuWorlds.back());
            state.idleCpuWorlds.pop_back();
        }
        else
        {
            auto made = std::unique_ptr<CpuParticleWorld>{};
            result = CpuParticleWorld::create(state.data->cpuPrograms.data(), state.data->cpuPrograms.size(),
                                              projectDescriptors.data(), projectDescriptors.size(),
                                              made, options.cpuParticleBatching);
            instance->cpuParticles = std::move(made);
            if (result == Result::Ok) instance->cpuParticles->usePointSetMeshes(&pointSetMeshes);
            if (result == Result::Ok && options.recycleInstanceWorlds && ++state.madeCpuWorlds > state.idleCpuWorlds.capacity())
            {
                // #257: room in the bank for every world made, now (this spawn allocates anyway), so returning one
                // when its hit ends never allocates.
                try { state.idleCpuWorlds.reserve(std::max(state.madeCpuWorlds, state.idleCpuWorlds.capacity() * 2)); }
                catch (...) {}
            }
            if (result == Result::Ok) result = configureCpuStops(*instance->cpuParticles, state.data->containerId.data()); // #231
            if (result == Result::Ok && options.cpuTopologyJournal)
            {
                result = instance->cpuParticles->enableAllLifecycleJournals(options.cpuTopologyJournalCapacityPerSystem);
            }
        }
      if (result != Result::Ok) {
        state.instances.pop_back();
        return result;
      }
      // #213: this instance's seed, before its first particle is born.
      instance->cpuParticles->setInstanceSeed(spawnInstanceSeed(event.seed));
    }
    if (!state.curveOverrides.views.empty()) {
      auto *views = &state.curveOverrides.views;
      result = state.pool->withInstance(event.instanceId, [](void *context, Instance &instance) noexcept -> Result {
        const auto *overrides = static_cast<const std::vector<CurveOverrideView> *>(context);
        return instance.setCurveOverrides(overrides->data(), overrides->size());
      }, views);
      if (result != Result::Ok) {
        auto recycled = recycleCpuWorld(state, *instance);
        state.instances.pop_back();
        return recycled == Result::Ok ? result : recycled;
      }
    }
    if (!state.parameterOverrides.empty()) {
      auto *overrides = &state.parameterOverrides;
      result = state.pool->withInstance(event.instanceId, [](void *context, Instance &instance) noexcept -> Result {
        const auto *list = static_cast<const std::vector<Impl::TemplateState::ParameterOverride> *>(context);
        for (const auto &item : *list) {
          auto handle = ParameterHandle{};
          auto status = instance.bindParameter(item.nodeId.data(), static_cast<std::uint8_t>(item.inputSlot),
                                               static_cast<std::uint8_t>(item.component), handle);
          if (status != Result::Ok) {
            return status;
          }
          status = item.isInt32 ? instance.setParameterInt32(handle, item.intValue)
                                : instance.setParameter(handle, item.floatValue);
          if (status != Result::Ok) {
            return status;
          }
        }
        return Result::Ok;
      }, overrides);
      if (result != Result::Ok) {
        auto recycled = recycleCpuWorld(state, *instance);
        state.instances.pop_back();
        return recycled == Result::Ok ? result : recycled;
      }
    }
    result = state.pool->setHostQuality(event.instanceId, quality);
    if (result != Result::Ok) {
      return result;
    }
    result = state.pool->setInstanceSeed(event.instanceId, spawnInstanceSeed(event.seed)); // #213
    if (result != Result::Ok) {
      return result;
    }
    result = state.pool->setTimeContext(event.instanceId, event.startTime,
        frameDelta, realTimeAt(event.startTime), 0, realFrameDelta);
    if (result == Result::Ok) {
      result = applyCaptures(state, event.instanceId,
                             state.data->capturedInputs, false, parentTag);
    }
    if (result == Result::Ok) {
      result =
          applyCaptures(state, event.instanceId, state.data->liveInputs, true,
                        parentTag);
    }
    if (result == Result::Ok) {
      auto ownerContext = OwnerTagOperation(currentOwnerTag, scopeTag);
      auto cpuContext =
          CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
      result = state.pool->start(event.instanceId);
    }
    if (result != Result::Ok) {
        const auto recycled = recycleCpuWorld(state, *instance);
        if (recycled != Result::Ok)
        {
            return recycled;
        }
      state.instances.erase(
          std::remove_if(state.instances.begin(), state.instances.end(),
                         [&](const auto &item) { return item.id == event.instanceId; }),
          state.instances.end());
      return result;
    }
    auto life = std::numeric_limits<double>::infinity();
    if (state.data->lifecycle && state.data->lifecycle->lifeNodeId) {
      auto values = std::array<double, 4>{};
      auto width = std::uint8_t{};
      result = readChild(state, event.instanceId,
                         state.data->lifecycle->lifeNodeId->data(),
                         values.data(), width);
      if (result != Result::Ok) {
        return result;
      }
      if (width != 1 || !std::isfinite(values[0]) || values[0] < 0 ||
          !std::isfinite(event.startTime + values[0])) {
        return Result::InvalidArgument;
      }
      // #144 stage 5: an authored Life Time becomes a tick duration, so its expiry lands on the tick grid.
      life = ticks::snapDuration(values[0]);
    }
    instance->life = life;
    if (result == Result::Ok && instance->cpuParticles) {
      auto ownerContext = OwnerTagOperation(currentOwnerTag, scopeTag);
      auto cpuContext =
          CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
      auto step = CpuStep{instance->cpuParticles.get(), event.startTime,
                          frameDelta,
                          options.instructionBudget, life > 0, true, true,
                          true, quality, options.cpuTopologyJournal ? &failure : nullptr};
      result = state.pool->withInstance(event.instanceId, runCpuStep, &step);
      if (result != Result::Ok) {
        return result;
      }
    }
    // The owner tag names the spawning scope; its instance id lets the host
    // reach the parent instance (0 = the effect root).
    auto ownerState = static_cast<TemplateState *>(nullptr);
    auto owner = static_cast<InstanceInfo *>(nullptr);
    if (!findScope(instance->ownerTag, ownerState, owner)) {
      return Result::InvalidHandle;
    }
    // #213: the published seed is the instance seed (32 bits), as this instance's CPU systems use it; the engine
    // gives it to the instance's GPU programs (EmitterSeed).
    return appendEvent(SpawnableHostEventKind::Spawn, event.containerId,
                       event.instanceId, event.startTime, spawnInstanceSeed(event.seed), nullptr,
                       owner ? owner->id : 0);
  }
  if (event.kind == GeneratorEventKind::Destroy) {
    auto instance = findInstance(state, event.instanceId);
    if (!instance) {
      return Result::InvalidHandle;
    }
    // The pool's Destroy is an internal deadline notification. Keep the
    // public render scope alive until its descendants and CPU world drain.
    const auto ownsTemplates = std::any_of(
        templates.begin(), templates.end(), [&](const auto &candidate) {
          const auto &parent = candidate->data->parentContainerId;
          return parent && *parent == state.data->containerId;
        });
    if (ownsTemplates || instance->cpuParticles ||
        state.pool->pendingSignalEventCount() != 0) {
      instance->retiring = true;
      instance->retirementSeed = event.seed;
      return evaluateParent(at);
    }

    // Legacy leaves can still publish Destroy and queue Stop immediately,
    // before the next pool starts any routed sibling.
    auto expiry = ticks::add(instance->start, instance->life);
    if (packageData.hasChildDeferredSignals) {
      auto elapsed = double{};
      auto result = state.pool->elapsed(event.instanceId, elapsed);
      if (result != Result::Ok) {
        return result;
      }
      expiry = ticks::add(instance->start, elapsed);
    }
    auto result = publishNaturalDestroy(state, *instance, expiry, event.seed);
    if (result == Result::Ok) {
      result = state.pool->finalize(event.instanceId);
    }
    if (result != Result::Ok) {
      return result;
    }
    return evaluateParent(at);
  }
  if (event.kind == GeneratorEventKind::Stop) {
    const auto instanceId = event.instanceId;
    auto *retiring = findInstance(state, instanceId);
    if (retiring)
    {
        const auto recycled = recycleCpuWorld(state, *retiring);
        if (recycled != Result::Ok)
        {
            return recycled;
        }
    }
    state.instances.erase(
        std::remove_if(state.instances.begin(), state.instances.end(),
                       [&](const auto &item) { return item.id == instanceId; }),
        state.instances.end());
    ownerNotices.erase(std::remove_if(ownerNotices.begin(), ownerNotices.end(),
                                      [&](const auto &item) {
                                        return item.instanceId == instanceId &&
                                               sameId(item.containerId.data(),
                                                      event.containerId);
                                      }),
                       ownerNotices.end());
    return appendEvent(SpawnableHostEventKind::Stop, event.containerId,
                       instanceId, at, event.seed);
  }
  return Result::InvalidBinary;
}

auto SpawnableHost::Impl::publishNaturalDestroy(TemplateState &state,
                                                const InstanceInfo &instance,
                                                double at, std::uint64_t seed)
    -> Result {
    const auto *containerId = state.data->containerId.data();
    const auto ownerTag = instance.ownerTag;
    auto result = appendEvent(SpawnableHostEventKind::Destroy, containerId,
                              instance.id, at, seed);
    if (result != Result::Ok) {
      return result;
    }
    result = evaluateParent(at);
    if (result != Result::Ok) {
      return result;
    }
    for (const auto &route : packageData.destroyRoutes) {
      if (!sameId(route.sourceContainerId.data(), containerId)) {
        continue;
      }
      auto frozen = CapturedRoute{};
      frozen.route = &route;
      frozen.ownerTag = ownerTag;
      for (const auto &binding : route.captures) {
        if (!binding.sourceContainerId) {
          continue;
        }
        if (!sameId(binding.sourceContainerId->data(), containerId)) {
          return Result::InvalidBinary;
        }
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        result = readChild(state, instance.id, binding.sourceNodeId.data(),
                           values.data(), width, sourcePort(binding));
        if (result != Result::Ok) {
          return result;
        }
        result = appendCapture(frozen.captures, binding, values.data(), width);
        if (result != Result::Ok) {
          return result;
        }
      }
      if (route.delayNodeId) {
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        result = readOwner(ownerTag, nullptr, route.delayNodeId->data(),
                          values.data(), width);
        if (result != Result::Ok) {
          return result;
        }
        if (width != 1 || !std::isfinite(values[0]) || values[0] < 0 ||
            !std::isfinite(at + values[0])) {
          return Result::InvalidArgument;
        }
        if (!nextToken) {
          return Result::InsufficientWork;
        }
        const auto token = nextToken++;
        const auto due = at + values[0];
        result = lifecycle->schedule(due, token);
        if (result != Result::Ok) {
          return result;
        }
        scheduledRoutes.push_back(
            {token, std::move(frozen), instance.id, ownerTag});
      } else {
        result = spawnRoute(frozen, at);
        if (result != Result::Ok) {
          return result;
        }
      }
    }
    return Result::Ok;
}

auto SpawnableHost::Impl::pump(double at) -> Result {
  const auto fail = [&](Result result) {
    if (result == Result::QueueRejected) {
      pendingPump = true;
    }
    return result;
  };
  for (auto round = 0u; round < 128; ++round) {
    auto controlResult = applyAuthoredForce();
    if (controlResult != Result::Ok || rootForced) {
      return fail(controlResult);
    }
    auto progress = false;
    for (auto &statePointer : templates) {
      auto &state = *statePointer;
      auto processed = std::size_t{};
      auto result = state.pool->processSpawns(128, processed);
      if (result != Result::Ok) {
        return fail(result);
      }
      progress = progress || processed != 0;
      if (eventCount == events.size() &&
          (state.pool->pendingEventCount() ||
           state.pool->pendingSignalEventCount())) {
        return fail(Result::QueueRejected);
      }
      while (eventCount < events.size()) {
        auto event = GeneratorEvent{};
        if (!state.pool->popEvent(event)) {
          break;
        }
        progress = true;
        result = processPoolEvent(state, event, at);
        if (result != Result::Ok) {
          return fail(result);
        }
        controlResult = applyAuthoredForce();
        if (controlResult != Result::Ok || rootForced) {
          return fail(controlResult);
        }
      }
      // #153: a host whose templates raise no output signal has no child game event ring.
      const auto childGameFull = [&] {
        return !childGameEvents.empty() && childGameCount == childGameEvents.size();
      };
      while (eventCount < events.size() && !childGameFull()) {
        auto signal = GeneratorSignalEvent{};
        if (!state.pool->popSignalEvent(signal)) {
          break;
        }
        auto ownerTag = std::uint64_t{};
        result = state.pool->ownerTag(signal.instanceId, ownerTag);
        if (result != Result::Ok) {
          return fail(result);
        }
        progress = true;
        for (auto index = std::size_t{};
             index < state.program.gameIoPortCount(); ++index) {
          auto port = ProgramGameIoPort{};
          if (!state.program.gameIoPort(index, port) ||
              port.kind !=
                  static_cast<std::uint8_t>(NamedIoKind::OutputSignal) ||
              !sameId(port.nodeId, signal.nodeId)) {
            continue;
          }
          auto &event = childGameEvents[(childGameHead + childGameCount++) %
                                        childGameEvents.size()];
          event = {};
          std::memcpy(event.identity.containerId, signal.containerId, 16);
          event.identity.instanceId = signal.instanceId;
          event.portIndex = static_cast<std::uint32_t>(index);
          event.kind = NamedIoKind::OutputSignal;
          // #196: an Instance Output Signal with a value carries what its Value pin had in the latest evaluation.
          auto value = ProgramGameIoPort{};
          if (state.program.gameIoPort(index + 1, value) && value.signalValue) {
            readChildSignalValue(state, signal.instanceId, value, event);
          }
          break;
        }
        result = appendEvent(SpawnableHostEventKind::Signal, signal.containerId,
                             signal.instanceId, signal.time, signal.seed,
                             signal.nodeId);
        if (result != Result::Ok) {
          return fail(result);
        }
        auto ownerContext = OwnerTagOperation(currentOwnerTag, ownerTag);
        for (const auto &route : packageData.signalRoutes) {
          if (!sameId(route.sourceContainerId.data(), signal.containerId) ||
              !sameId(route.sourceNodeId.data(), signal.nodeId)) {
            continue;
          }
          result = dispatchOwnerSignal(ownerTag, route.targetNodeId.data(),
                                       signal.time);
          if (result != Result::Ok) {
            return fail(result);
          }
        }
      }
      if ((eventCount == events.size() || childGameFull()) &&
          (state.pool->pendingEventCount() ||
           state.pool->pendingSignalEventCount())) {
        return fail(Result::QueueRejected);
      }
    }
    if (!progress) {
      pendingPump = false;
      return Result::Ok;
    }
  }
  return fail(Result::InstructionBudgetExceeded);
}

void SpawnableHost::Impl::readChildSignalValue(TemplateState &state, GeneratorInstanceId instanceId,
                                               const ProgramGameIoPort &value, NamedIoEvent &event) noexcept {
  auto lanes = std::array<double, 16>{};
  const auto rows = value.width == 16 ? 4u : 1u;
  for (auto row = 0u; row < rows; ++row) {
    auto rowWidth = std::uint8_t{};
    const auto *id = row ? value.additionalNodeIds[row - 1] : value.nodeId;
    if (state.pool->value(instanceId, id, lanes.data() + row * 4, rowWidth) != Result::Ok ||
        rowWidth != (value.width == 16 ? 4 : value.width)) {
      return;
    }
  }
  if (value.isWorld) named_io_detail::shiftWorld(lanes.data(), value.width, origin.data(), 1.0);
  std::copy_n(lanes.data(), value.width, event.values);
  event.width = value.width;
  event.isColor = value.isColor != 0;
}
} // namespace liberafx
