#include "LbSpawnableHostInternal.h"
#include "../Vm/LbValueNoteTexts.h"
#include "LbSpawnableHostCpuStep.h"
#include "LbPhaseTimers.h"
#include "LbNamedIoInternal.h"
#include "LbTicks.h"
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
  const auto result = readCaptures(*inputs, ownerTag);
  if (result != Result::Ok) {
    return result;
  }
  auto &captures = captureScratch;
  return live ? state.pool->setLive(id, captures.data(), captures.size())
              : state.pool->setCaptured(id, captures.data(), captures.size());
}

// The values of a template's capture bindings, read from the owner into captureScratch.
auto SpawnableHost::Impl::readCaptures(const std::vector<SpawnablePackageCapture> &inputs,
                                       std::uint64_t ownerTag) -> Result {
  auto &captures = captureScratch;
  captures.clear();
  if (captures.capacity() < 256) captures.reserve(256); // the most one call appends (appendCapture)
  for (const auto &binding : inputs) {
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
  result = enterRoot(0, initialFrameDelta);
  if (result != Result::Ok) {
    return result;
  }
  // #101: Emission graphs read Point Set counts already at the start burst.
  result = cpuParticles->publishPointSets(*rootInstance, 0);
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
  if (startsAlone) {
    result = startsAlone->captureAlone(initialFrameDelta);
    if (result != Result::Ok) {
      return result;
    }
  }
  started = true;
  rootScope.age = 0;
  time = 0;
  rootScope.ending = sample.expired;
  rootScope.emissionEnd = rootScope.deadline = rootScope.idleSince = std::numeric_limits<double>::infinity();
  rootScope.signalDue = 0;
  rootScope.trailEnd = -1;
  rootScope.closeEmission(0);
  rootScope.life = std::numeric_limits<double>::infinity();
  if (packageData.rootLifeNodeId) { // #369
    double values[4]{};
    auto width = std::uint8_t{};
    result = readRoot(packageData.rootLifeNodeId->data(), values, width);
    if (result == Result::Ok) {
      result = readLife(values[0], width, 0, rootNotePlace, packageData.rootLifeNodeId->data(), rootScope.life);
    }
    if (result != Result::Ok) {
      return result;
    }
  }
  auto step = cpuStep(rootRef(), 0, initialFrameDelta);
  step.advance = true;
  result = stepWorld(rootRef(), step);
  if (result == Result::Ok) result = rehearseGroups(nullptr, 0, 0);
  if (result != Result::Ok) {
    return result;
  }
  result = pump(0);
  if (result == Result::Ok) {
    result = dispatchScheduled(0);
  }
  return result == Result::Ok ? endBoundary(0) : result;
}

// #581
auto SpawnableHost::Impl::notBelowZero(double seconds, const ValueNotePlace &place, const std::uint8_t *node,
                                      const ValueNoteText &note) noexcept -> double {
  if (std::isfinite(seconds) && seconds >= 0) {
    return seconds;
  }
  std::uint8_t nodes[1][16];
  std::copy_n(node, 16, nodes[0]);
  tellValue(place, nodes, 1, note);
  return 0;
}

// #144 stage 5: an authored Life Time becomes a tick duration, so its expiry lands on the tick grid.
auto SpawnableHost::Impl::readLife(double seconds, std::uint8_t width, double start, const ValueNotePlace &place,
                                  const std::uint8_t *node, double &life) -> Result {
  if (width != 1 || !std::isfinite(start)) {
    return Result::InvalidArgument;
  }
  life = ticks::snapDuration(notBelowZero(seconds, place, node,
      value_notes::kLbLifeTime));
  return Result::Ok;
}

// What the root's graph reads of the host: seed, quality and time. An instance gets the same from its pool.
auto SpawnableHost::Impl::enterRoot(double at, double delta) -> Result {
  rootInstance->setInstanceSeed(rootSeed, drawnSeeds); // #213: Effect Graph and Emission Random nodes
  const auto result = rootInstance->setHostQuality(quality);
  return result == Result::Ok
             ? rootInstance->setTimeContext(at, delta, realTimeAt(at), realTimeAt(at), realFrameDelta)
             : result;
}

auto SpawnableHost::Impl::evaluateParent(double at) -> Result {
  if (!std::isfinite(at) || at < rootScope.age) {
    return Result::InvalidArgument;
  }
  if (at == rootScope.age) {
    return Result::Ok;
  }
  updateFinishState(at);
  auto result = enterRoot(at, frameDelta);
  if (result != Result::Ok) {
    return result;
  }
  if (rootScope.ending) {
    result = lifecycle->drain(at);
    if (result == Result::Ok) {
      rootScope.age = at;
    }
    return result;
  }
  auto sample = LifetimeSample{};
  result = lifecycle->advance(at, sample);
  if (result == Result::Ok) {
    rootScope.age = sample.age;
    rootScope.ending = sample.expired;
    rootScope.closeEmission(rootScope.age);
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
  if (dropping) { // #581
    tellDropped(target, captured.route->targetContainerId.data());
    return Result::Ok;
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
  if (const auto room = makeRoom(*target, 1); room != Result::Ok) {
    return room;
  }
  auto id = GeneratorInstanceId{};
  auto spawnResult = target->pool->spawnTagged(at, captures.data(), captures.size(),
                                               captured.ownerTag, id);
  if (spawnResult != Result::Ok) return spawnResult;

  return Result::Ok;
}

// #579: the groups in the graph of this owner (null: the effect's root), once each. What a Signal would bring keeps its default.
auto SpawnableHost::Impl::rehearseGroups(const std::uint8_t *owner, std::uint64_t ownerTag, double at) -> Result {
  if (!options.rehearsal) {
    return Result::Ok;
  }
  for (auto &state : templates) {
    const auto &parent = state->data->parentContainerId;
    if (state->rehearsed || state->qualityStopped || (owner ? !parent || !sameId(parent->data(), owner) : parent.has_value())) {
      continue;
    }
    state->rehearsed = true;
    auto id = GeneratorInstanceId{};
    if (const auto result = state->pool->spawnTagged(at, nullptr, 0, ownerTag, id); result != Result::Ok) {
      return result;
    }
  }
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
    return Result::Ok; // its owner was ended with Force or Stop: nobody hears it
  }
  return runInstanceSignal(*parentState, *parent, nodeId, at);
}

// A Signal in an instance's own graph. An instance that is over but still there (its groups or particles are not) acts on
// it as the effect's root does while it ends: its graph runs on from here, and what the Signal starts is waited for. Once
// its Destroy is out nothing hears it any more. Neither is an error of the effect.
auto SpawnableHost::Impl::runInstanceSignal(TemplateState &state, InstanceInfo &instance,
                                            const std::uint8_t nodeId[16], double at) -> Result {
  if (instance.endSent) {
    return Result::Ok;
  }
  if (const auto flushed = flushCpuStep(instance); flushed != Result::Ok) { // #264
    return flushed;
  }
  if (pauses) pauses->noteChange(instance.scopeTag); // #515
  auto ownerContext = OwnerTagOperation(currentOwnerTag, instance.scopeTag);
  auto cpuContext = CpuWorldOperation(activeCpuParticles, instance.cpuParticles.get());
  if (!instance.frozen && !state.pool->over(instance.id)) {
    return state.pool->dispatchSignal(instance.id, nodeId, at, options.instructionBudget);
  }
  instance.frozen = false;
  instance.runsOn = true; // its end may still wait in the pool's queue
  return state.pool->runAfterEnd(instance.id, nodeId, timesOf(instance, at), options.instructionBudget);
}

void SpawnableHost::Impl::seedInstance(const TemplateState &state, InstanceInfo &instance, std::uint64_t spawnSeed) {
  auto parentState = static_cast<TemplateState *>(nullptr);
  auto parent = static_cast<InstanceInfo *>(nullptr);
  const auto found = findScope(instance.ownerTag, parentState, parent);
  const auto &own = state.data->seed;
  if (own.source == math::SystemSeedSource::Fixed) {
    instance.seed = instance.seedBelow = own.number;
    return;
  }
  instance.seedBelow = math::receivedSeed(own.source, found && parent ? parent->seedBelow : rootSeed, drawnSeeds);
  instance.seed = math::spawnedInstanceSeed(spawnSeed, instance.seedBelow);
}

void SpawnableHost::Impl::setSeeds(std::uint32_t seed, const math::DrawnSeeds &drawn) noexcept {
  rootSeed = seed;
  drawnSeeds = drawn;
  if (cpuParticles) seedParticles(*cpuParticles, seed);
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
        {{event.startTime, std::numeric_limits<double>::infinity(), parentTag, scopeTag}, event.instanceId});
    auto instance = findInstance(state, event.instanceId);
    if (!instance) {
      return Result::InvalidHandle;
    }
    instance->realStart = realTimeAt(event.startTime);
    if (pauses) addPause(state, *instance); // #515
    seedInstance(state, *instance, event.seed); // before its first particle is born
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
            result = CpuParticleWorld::create(*state.cpuDescriptorWorld, made);
            instance->cpuParticles = std::move(made);
            if (result == Result::Ok) attachWorld(*instance->cpuParticles, state.data->containerId.data());
            if (result == Result::Ok && options.recycleInstanceWorlds && ++state.madeCpuWorlds > state.idleCpuWorlds.capacity())
            {
                // #257: room in the bank for every world made, now (this spawn allocates anyway), so returning one
                // when its hit ends never allocates.
                try { state.idleCpuWorlds.reserve(std::max(state.madeCpuWorlds, state.idleCpuWorlds.capacity() * 2)); }
                catch (...) {}
            }
            if (result == Result::Ok) result = configureCpuStops(*instance->cpuParticles, state.data->containerId.data()); // #231
        }
      if (result != Result::Ok) {
        state.instances.pop_back();
        return result;
      }
      seedParticles(*instance->cpuParticles, instance->seed);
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
    // An edit wins over the value the instance was spawned with, also for an input of its own (#384).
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
          status = instance.followInput(handle, item.isInt32 ? static_cast<double>(item.intValue) : item.floatValue);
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
    if (parentTag) {
      auto parentState = static_cast<TemplateState *>(nullptr);
      auto parent = static_cast<InstanceInfo *>(nullptr);
      if (findScope(parentTag, parentState, parent)) {
        ++parent->children; // removeInstance takes it back
        instance->fieldEffect = parent->fieldEffect;
        instance->fieldStart = parent->fieldStart;
        instance->fieldPlace = parent->fieldPlace;
      }
    }
    result = state.pool->setInstanceSeed(event.instanceId, instance->seed, drawnSeeds); // #213
    if (result != Result::Ok) {
      return result;
    }
    const auto times = timesOf(*instance, event.startTime);
    result = state.pool->setTimeContext(event.instanceId, times.effectTime,
        frameDelta, times.realEffectTime, 0, realFrameDelta);
    auto spawnCapturesPhase = phase_timers::Scope{phase_timers::Phase::SpawnCaptures};
    if (result == Result::Ok) {
      result = applyCaptures(state, event.instanceId,
                             state.data->capturedInputs, false, parentTag);
    }
    if (result == Result::Ok) {
      result =
          applyCaptures(state, event.instanceId, state.data->liveInputs, true,
                        parentTag);
    }
    spawnCapturesPhase.stop();
    if (result == Result::Ok && state.data->ownFields) {
      // #377: from here on "this effect" is the placed one, and its Fields stay where the node's Matrix is now.
      instance->fieldEffect = scopeTag;
      instance->fieldStart = event.startTime;
      instance->fieldPlace = {};
    }
    if (result == Result::Ok && instance->cpuParticles && instance->cpuParticles->hasPointSets()) {
      // #377: the Emission graphs read Point Set counts already at the start burst, as at the root (startRoot).
      struct Start { CpuParticleWorld *world; double time; };
      auto start = Start{instance->cpuParticles.get(), times.effectTime};
      result = state.pool->withInstance(event.instanceId, [](void *context, Instance &graph) noexcept -> Result {
        const auto &at = *static_cast<const Start *>(context);
        return at.world->publishPointSets(graph, at.time);
      }, &start);
    }
    if (result == Result::Ok) {
      auto ownerContext = OwnerTagOperation(currentOwnerTag, scopeTag);
      auto cpuContext =
          CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
      result = state.pool->start(event.instanceId);
    }
    if (result == Result::Ok && state.data->fieldsAtMatrix) {
      // #377: the graph has its values only now; no particle and no inner group has been made yet.
      auto matrix = std::array<double, 16>{};
      result = instanceMatrix(state.data->containerId.data(), event.instanceId, matrix.data());
      instance->fieldPlace = {matrix[3], matrix[7], matrix[11]};
    }
    if (result != Result::Ok) {
        const auto recycled = recycleCpuWorld(state, *instance);
        if (recycled != Result::Ok)
        {
            return recycled;
        }
      removeInstance(state, event.instanceId);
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
      result = readLife(values[0], width, event.startTime, state.notePlace, state.data->lifecycle->lifeNodeId->data(), life);
      if (result != Result::Ok) {
        return result;
      }
    }
    instance->life = life;
    if (result == Result::Ok && instance->cpuParticles) {
      auto ownerContext = OwnerTagOperation(currentOwnerTag, scopeTag);
      auto cpuContext =
          CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
      auto step = cpuStep(instanceRef(state, *instance), event.startTime, frameDelta);
      step.emitting = life > 0;
      step.prepare = step.deliverSignals = step.advance = true;
      result = stepWorld(instanceRef(state, *instance), step);
      if (result != Result::Ok) {
        return result;
      }
    }
    result = rehearseGroups(state.data->containerId.data(), scopeTag, event.startTime);
    if (result != Result::Ok) {
      return result;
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
                       event.instanceId, event.startTime, instance->seed, nullptr,
                       owner ? owner->id : 0);
  }
  if (event.kind == GeneratorEventKind::Destroy) {
    auto instance = findInstance(state, event.instanceId);
    if (!instance) {
      return Result::InvalidHandle;
    }
    // The pool's Destroy is an internal deadline notification. Keep the
    // public render scope alive until its descendants and CPU world drain.
    if (state.ownsTemplates || instance->cpuParticles || state.data->gpuLifetime || state.data->onDestroyNodeId ||
        state.pool->pendingSignalEventCount() != 0) {
      instance->ending = true;
      instance->frozen = !instance->runsOn;
      instance->retirementSeed = event.seed;
      return evaluateParent(at);
    }

    // Legacy leaves can still publish Destroy and queue Stop immediately,
    // before the next pool starts any routed sibling.
    auto expiry = instance->lifeEnd();
    if (packageData.hasChildDeferredSignals) {
      auto elapsed = double{};
      auto result = state.pool->elapsed(event.instanceId, elapsed);
      if (result != Result::Ok) {
        return result;
      }
      expiry = ticks::add(instance->start, elapsed);
    }
    expiry = std::max(expiry, rootScope.age); // #376: earlier when the frame was not cut at its end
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
    removeInstance(state, instanceId);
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
    // #654: an engine takes the instance away at this event, so with a Trail it comes when that is gone (endTrail).
    auto result = state.data->trailSeconds > 0 ? Result::Ok
        : appendEvent(SpawnableHostEventKind::Destroy, containerId, instance.id, at, seed);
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
        if (width != 1) {
          return Result::InvalidArgument;
        }
        values[0] = notBelowZero(values[0], rootNotePlace, route.delayNodeId->data(),
            value_notes::kLbDelay);
        if (!nextToken) {
          return Result::InsufficientWork;
        }
        const auto token = nextToken++;
        const auto due = ticks::add(at, ticks::snapDuration(values[0])); // on the grid, as every Delay
        result = lifecycle->schedule(due, token);
        if (result != Result::Ok) {
          return result;
        }
        scheduledRoutes.push_back(
            {token, std::move(frozen), instance.id, ownerTag, due});
      } else {
        result = spawnRoute(frozen, at);
        if (result != Result::Ok) {
          return result;
        }
      }
    }
    return Result::Ok;
}

void SpawnableHost::Impl::tellDropped(const TemplateState *state, const std::uint8_t node[16]) const noexcept {
  std::uint8_t nodes[1][16];
  std::copy_n(node, 16, nodes[0]);
  tellValue(state ? state->notePlace : rootNotePlace, nodes, 1, value_notes::kLbEndless);
}

auto SpawnableHost::Impl::pump(double at) -> Result {
  const auto fail = [&](Result result) {
    if (result == Result::QueueRejected) {
      pendingPump = true;
    }
    return result;
  };
  for (auto round = std::size_t{}; goesOn(round); ++round) {
    auto controlResult = applyAuthoredForce();
    if (controlResult != Result::Ok || rootScope.forced) {
      return fail(controlResult);
    }
    auto progress = false;
    for (auto &statePointer : templates) {
      auto &state = *statePointer;
      auto processed = std::size_t{};
      auto result = Result::Ok;
      if (dropping) { // #581
        processed = state.pool->dropSpawns();
        if (processed != 0) tellDropped(&state, state.data->containerId.data());
      } else {
        result = makeRoom(state, state.pool->waitingSpawns());
        if (result == Result::Ok) {
          result = state.pool->processSpawns(128, processed);
        }
      }
      if (result != Result::Ok) {
        return fail(result);
      }
      progress = progress || processed != 0;
      for (;;) {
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
        if (controlResult != Result::Ok || rootScope.forced) {
          return fail(controlResult);
        }
      }
      for (;;) {
        auto signal = GeneratorSignalEvent{};
        if (!state.pool->popSignalEvent(signal, valueRoutes ? signalValueLanes() : nullptr)) {
          break;
        }
        if (dropping) { // #581
          tellDropped(&state, signal.nodeId);
          progress = true;
          continue;
        }
        auto ownerTag = std::uint64_t{};
        result = state.pool->ownerTag(signal.instanceId, ownerTag);
        if (result != Result::Ok) {
          return fail(result);
        }
        progress = true;
        const auto *const from = findInstance(state, signal.instanceId);
        const auto sender = signal.sender ? signal.sender : from ? from->scopeTag : 0; // #352: the innermost instance
        for (auto index = std::size_t{};
             !quiet() && index < state.program.gameIoPortCount(); ++index) {
          auto port = ProgramGameIoPort{};
          if (!state.program.gameIoPort(index, port) ||
              port.kind !=
                  static_cast<std::uint8_t>(NamedIoKind::OutputSignal) ||
              !sameId(port.nodeId, signal.nodeId)) {
            continue;
          }
          if (!childGameEvents.makeRoom(1)) {
            return fail(Result::InsufficientWork);
          }
          auto event = NamedIoEvent{};
          std::memcpy(event.identity.containerId, signal.containerId, 16);
          event.identity.instanceId = signal.instanceId;
          event.portIndex = static_cast<std::uint32_t>(index);
          event.kind = NamedIoKind::OutputSignal;
          for (auto axis = 0u; axis < 3; ++axis) event.position[axis] = ownerMatrix[axis * 4 + 3];
          // #196: an Instance Output Signal with a value carries what its Value pin had in the latest evaluation.
          auto value = ProgramGameIoPort{};
          if (state.program.gameIoPort(index + 1, value) && value.signalValue) {
            readChildSignalValue(state, signal.instanceId, value, event);
          }
          if (signalProperties()) event.properties = openInstanceProperties(state, signal.instanceId);
          event.instance = sender;
          childGameEvents.push(event);
          ++state.sentSignals[index];
          result = markSender(sender);
          if (result != Result::Ok) {
            return fail(result);
          }
          break;
        }
        result = quiet() ? Result::Ok
                           : appendEvent(SpawnableHostEventKind::Signal, signal.containerId,
                                         signal.instanceId, signal.time, signal.seed,
                                         signal.nodeId);
        if (result != Result::Ok) {
          return fail(result);
        }
        auto ownerContext = OwnerTagOperation(currentOwnerTag, ownerTag);
        struct Sender final { // #352: what the owner's graph sends to the game now comes from the instance
          Impl *host;
          TemplateState *owner = nullptr;
          ~Sender() { if (host) host->passSender(owner, 0); }
        } passed{this};
        auto *ownerInstance = static_cast<InstanceInfo *>(nullptr);
        if (findScope(ownerTag, passed.owner, ownerInstance)) {
          passSender(passed.owner, sender);
        } else {
          passed.host = nullptr; // nobody hears the Signal
        }
        struct Values final { // #369: what the Signal carries is there while the owner's graph runs it
          Impl *host;
          ~Values() { if (host) host->endSignalValues(); }
        } carried{valueRoutes ? this : nullptr};
        if (valueRoutes) {
          if (signalProperties()) result = passOrigin(state, signal, ownerTag);
          if (result == Result::Ok) result = passSignalValues(state, signal, ownerTag);
          if (result != Result::Ok) {
            return fail(result);
          }
        }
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
        if (gameIo && gameIo->impl_->instanceSent) {
          result = markSender(sender);
          if (result != Result::Ok) {
            return fail(result);
          }
        }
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
  if (!readChildPort(state, instanceId, value, lanes)) return;
  std::copy_n(lanes.data(), value.width, event.values);
  event.width = value.width;
  event.isColor = value.isColor != 0;
}

auto SpawnableHost::Impl::readChildPort(TemplateState &state, GeneratorInstanceId instanceId, const ProgramGameIoPort &port,
                                        std::array<double, 16> &out) noexcept -> bool {
  const auto rows = port.width == 16 ? 4u : 1u;
  for (auto row = 0u; row < rows; ++row) {
    auto rowWidth = std::uint8_t{};
    const auto *id = row ? port.additionalNodeIds[row - 1] : port.nodeId;
    if (state.pool->value(instanceId, id, out.data() + row * 4, rowWidth) != Result::Ok ||
        rowWidth != (port.width == 16 ? 4 : port.width)) {
      return false;
    }
  }
  if (port.isWorld) named_io_detail::shiftWorld(out.data(), port.width, origin.data(), 1.0);
  return true;
}
} // namespace liberafx
