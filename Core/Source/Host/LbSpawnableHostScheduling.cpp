#include "LbSpawnableHostInternal.h"
#include "LbTicks.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

namespace liberafx {
using namespace spawnable_host_detail;
auto SpawnableHost::Impl::nextDeferredTime(double &out) -> Result {
  out = std::numeric_limits<double>::infinity();
  if (!started) {
    return Result::Ok;
  }
  auto pending = false;
  auto result = lifecycle->nextDeferredSignal(out, pending);
  if (result != Result::Ok) {
    return result;
  }
  if (!pending) {
    out = std::numeric_limits<double>::infinity();
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::nextChildDeferredTime(double &out) -> Result {
  out = std::numeric_limits<double>::infinity();
  for (const auto &statePointer : templates) {
    const auto &state = *statePointer;
    if (!state.pool->hasDeferredSignals()) continue; // #257: none of its instances waits on a Delay
    for (const auto &instance : state.instances) {
      auto due = double{};
      auto pending = false;
      auto result = state.pool->nextDeferredSignal(instance.id, due, pending);
      if (result != Result::Ok) {
        return result;
      }
      if (pending) {
        out = std::min(out, due);
      }
    }
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::nextScheduledTime(double &out) -> Result {
  out = std::numeric_limits<double>::infinity();
  auto result = Result::Ok;
  if (started) {
    auto scheduled = ScheduledEvent{};
    auto hasScheduled = false;
    result = lifecycle->nextScheduled(scheduled, hasScheduled);
    if (result != Result::Ok) {
      return result;
    }
    if (hasScheduled) {
      out = scheduled.time;
    }
  }
  auto due = double{};
  result = nextDeferredTime(due);
  if (result != Result::Ok) {
    return result;
  }
  out = std::min(out, due);
  result = nextChildDeferredTime(due);
  if (result != Result::Ok) {
    return result;
  }
  out = std::min(out, due);
  return Result::Ok;
}

// #376: what waits for a time before `at` waits for `at`. Nothing in the effect runs work that is late.
auto SpawnableHost::Impl::postponeLateWork(double at) -> Result {
  auto result = lifecycle->postponePending(at);
  for (auto &state : templates) {
    if (result == Result::Ok && state->pool->hasDeferredSignals()) {
      result = state->pool->postponeDeferredSignals(at);
    }
  }
  return result;
}

auto SpawnableHost::Impl::dispatchScheduled(double at) -> Result {
  // A round runs one piece of waiting work.
  for (auto round = std::size_t{}; round < kLbMaxScheduledRounds; ++round) {
    if (rootScope.forced) {
      return Result::Ok;
    }
    auto scheduled = ScheduledEvent{};
    auto hasScheduled = false;
    auto result = lifecycle->takeScheduled(scheduled, hasScheduled);
    if (result != Result::Ok) {
      return result;
    }
    if (hasScheduled) {
      if (scheduled.time != at) {
        return Result::InvalidArgument;
      }
      auto found = std::find_if(
          scheduledRoutes.begin(), scheduledRoutes.end(),
          [&](const auto &item) { return item.token == scheduled.token; });
      if (found == scheduledRoutes.end()) {
        return Result::InvalidBinary;
      }
      auto continuation = std::move(found->continuation);
      scheduledRoutes.erase(found);
      result = spawnRoute(continuation, at);
      if (result != Result::Ok) {
        return result;
      }
    } else {
      auto due = double{};
      auto hasSignal = false;
      result = lifecycle->nextDeferredSignal(due, hasSignal);
      if (result != Result::Ok) {
        return result;
      }
      if (hasSignal && due == at) {
        result =
            lifecycle->dispatchDeferredSignal(at, options.instructionBudget);
        if (result != Result::Ok) {
          return result;
        }
      } else {
        auto childDue = double{};
        result = nextChildDeferredTime(childDue);
        if (result != Result::Ok) {
          return result;
        }
        if (childDue > at) {
          return Result::Ok;
        }
        if (childDue < at) {
          // #376: the frame went past the end of an instance, whose last evaluation then sent a Signal through a Delay.
          result = postponeLateWork(at);
          if (result != Result::Ok) {
            return result;
          }
        }
        for (auto &statePointer : templates) {
          auto &state = *statePointer;
          auto ids = std::vector<GeneratorInstanceId>{};
          for (const auto &instance : state.instances) {
            ids.push_back(instance.id);
          }
          for (auto id : ids) {
            auto dueTime = double{};
            auto pending = false;
            result = state.pool->nextDeferredSignal(id, dueTime, pending);
            if (result != Result::Ok) {
              return result;
            }
            if (!pending || dueTime != at) {
              continue;
            }
            auto instance = findInstance(state, id);
            if (!instance) {
              return Result::InvalidHandle;
            }
            result = flushCpuStep(*instance); // #264
            if (result != Result::Ok) {
              return result;
            }
            auto ownerContext =
                OwnerTagOperation(currentOwnerTag, instance->scopeTag);
            auto cpuContext = CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
            auto age = double{};
            result = state.pool->elapsed(id, age);
            if (result == Result::Ok && ticks::add(instance->start, age) < at) {
              result = state.pool->evaluate(id, at); // #376: until now it stands at its end, which the frame went past
              if (result == Result::Ok) {
                result = state.pool->nextDeferredSignal(id, dueTime, pending);
              }
              if (result == Result::Ok && (!pending || dueTime != at)) {
                continue; // a Force in it took the Signal back
              }
            }
            if (result == Result::Ok) {
              result = state.pool->dispatchDeferredSignal(id, at, options.instructionBudget);
            }
            if (result != Result::Ok) {
              return result;
            }
          }
        }
      }
    }
    result = pump(at);
    if (result != Result::Ok) {
      return result;
    }
  }
  auto next = double{};
  auto result = nextScheduledTime(next);
  if (result != Result::Ok) {
    return result;
  }
  return next == at ? Result::InstructionBudgetExceeded : Result::Ok;
}

// The children to tell when many owners end at once, in the same order: owner by owner, then as the lists have them. One
// walk over the instances instead of one for each owner (#376).
void SpawnableHost::Impl::pendingOfManyOwners(const std::vector<std::uint64_t> &owners, std::vector<OwnerNotice> &pending) const {
  auto places = std::vector<std::pair<std::uint64_t, std::size_t>>{};
  places.reserve(owners.size());
  for (const auto tag : owners) {
    places.emplace_back(tag, places.size());
  }
  std::sort(places.begin(), places.end());
  auto found = std::vector<std::pair<std::size_t, OwnerNotice>>{};
  for (const auto &state : templates) {
    for (const auto &instance : state->instances) {
      if (instance.ending || instance.ownerNoticed) {
        continue;
      }
      const auto at = std::lower_bound(places.begin(), places.end(), std::pair{instance.ownerTag, std::size_t{}});
      if (at != places.end() && at->first == instance.ownerTag) {
        found.push_back({at->second, {state->data->containerId, instance.id}});
      }
    }
  }
  std::stable_sort(found.begin(), found.end(), [](const auto &left, const auto &right) { return left.first < right.first; });
  for (const auto &item : found) {
    pending.push_back(item.second);
  }
}

auto SpawnableHost::Impl::notifyOwnerDestroy(double at) -> Result {
  if ((!rootScope.ending && std::none_of(
                          templates.begin(), templates.end(),
                          [](const auto &state) {
                            return std::any_of(
                                state->instances.begin(), state->instances.end(),
                                [](const auto &instance) {
                                  return instance.ending;
                                });
                          })) ||
      rootScope.forced) {
    return Result::Ok;
  }
  auto pendingLease = ScratchLease<OwnerNotice>(scratchPending);
  auto tagsLease = ScratchLease<std::uint64_t>(scratchOwnerTags);
  for (auto round = std::size_t{}; round < kLbMaxScheduledRounds; ++round) {
    auto &pending = pendingLease.value;
    auto &ownerTags = tagsLease.value;
    pending.clear();
    ownerTags.clear();
    if (rootScope.ending) {
      ownerTags.push_back(0);
    }
    for (const auto &statePointer : templates) {
      const auto &state = *statePointer;
      for (const auto &instance : state.instances) {
        if (instance.ending && instance.children != 0) {
          ownerTags.push_back(instance.scopeTag);
        }
      }
    }
    if (ownerTags.size() <= 4) {
      for (const auto ownerTag : ownerTags) {
        for (const auto &statePointer : templates) {
          for (const auto &instance : statePointer->instances) {
            if (instance.ownerTag == ownerTag && !instance.ending && !instance.ownerNoticed) {
              pending.push_back({statePointer->data->containerId, instance.id});
            }
          }
        }
      }
    } else {
      pendingOfManyOwners(ownerTags, pending);
    }
    if (pending.empty()) {
      return Result::Ok;
    }
    for (const auto &item : pending) {
      auto state = findTemplate(item.containerId.data());
      if (!state) {
        return Result::InvalidBinary;
      }
      auto instance = findInstance(*state, item.instanceId);
      if (!instance) {
        continue;
      }
      if (state->data->lifecycle &&
          state->data->lifecycle->ownerDestroyNodeId) {
        if (const auto flushed = flushCpuStep(*instance); flushed != Result::Ok) { // #264
          return flushed;
        }
        auto ownerContext =
            OwnerTagOperation(currentOwnerTag, instance->scopeTag);
        auto cpuContext = CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
        auto result = state->pool->ownerDestroy(
            item.instanceId, state->data->lifecycle->ownerDestroyNodeId->data(),
            at, options.instructionBudget);
        if (result != Result::Ok) {
          return result;
        }
      }
      if (auto *const told = findInstance(*state, item.instanceId)) {
        told->ownerNoticed = true;
      }
    }
    auto result = pump(at);
    if (result == Result::Ok) {
      result = dispatchScheduled(at);
    }
    if (result != Result::Ok) {
      return result;
    }
  }
  return Result::InstructionBudgetExceeded;
}

auto SpawnableHost::Impl::beginAutoEnd(double at) -> Result {
  auto began = false;
  const auto result = endScopeIfDone(rootRef(), at, began);
  if (result != Result::Ok || !began) {
    return result;
  }
  return finishIfQuiescent();
}

auto SpawnableHost::Impl::finishIfQuiescent() -> Result {
  // AutoEnd can request one inner finish, after setting rootScope.ending. An inner
  // finish cannot start auto-end again. Keep both call frames as values.
  auto frames = std::array<FinishCursor, 2>{};
  auto depth = std::size_t{};
  for (;;) {
    auto nestedFinish = false;
    const auto result = finishIfQuiescent(frames[depth], nestedFinish);
    if (result != Result::Ok) {
      return result;
    }
    if (nestedFinish) {
      if (depth + 1 >= frames.size()) {
        return Result::InstructionBudgetExceeded;
      }
      ++depth;
      frames[depth] = {};
      continue;
    }
    if (depth == 0) {
      return Result::Ok;
    }
    --depth;
  }
}

// Used by the synchronous scheduler. A phase returning an error may already
// have side effects; the cursor is not a failure-retry or suspension token.
auto SpawnableHost::Impl::finishIfQuiescent(FinishCursor &cursor, bool &nestedFinish) -> Result {
  nestedFinish = false;
  using Phase = FinishCursor::Phase;
  while (cursor.phase != Phase::Done) {
    switch (cursor.phase) {
    case Phase::Retire: {
      auto result = finishRetiredInstances(cursor.retirement);
      auto began = false;
      if (result == Result::Ok) {
        result = endIdleInstances(rootScope.age, began);
      }
      if (result == Result::Ok && began) {
        result = notifyOwnerDestroy(rootScope.age);
      }
      if (result != Result::Ok) {
        return result;
      }
      if (began && ++cursor.rounds == kLbMaxScheduledRounds) {
        return Result::InstructionBudgetExceeded;
      }
      cursor.retirement = {}; // what ended may be over already, and its Destroy may have ended another
      cursor.phase = began ? Phase::Retire : Phase::AutoEnd;
      break;
    }
    case Phase::AutoEnd: {
      auto began = false;
      if (!rootScope.ending) {
        const auto result = endScopeIfDone(rootRef(), rootScope.age, began);
        if (result != Result::Ok) {
          return result;
        }
      }
      cursor.phase = Phase::CheckIdle;
      if (began) {
        nestedFinish = true;
        return Result::Ok;
      }
      break;
    }
    case Phase::CheckIdle:
      if (rootScope.timeOver() && !rootScope.finished) {
        const auto result = dropRemainingWork();
        if (result != Result::Ok) {
          return result;
        }
        cursor.phase = rootScope.forced ? Phase::Done : Phase::ReadDue;
        break;
      }
      cursor.phase = !rootScope.ending || rootScope.finished || drainCount() != 0 ||
                             !scheduledRoutes.empty() ||
                             waitsForGpu(rootGpuLifetime(), rootScope.emittedUntil()) ||
                             (cpuParticles && cpuParticles->hasPendingRoutes())
                         ? Phase::Done : Phase::ReadDue;
      break;
    case Phase::ReadDue: {
      const auto result = nextDeferredTime(cursor.due);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = std::isfinite(cursor.due) ? Phase::Done : Phase::Destroy;
      break;
    }
    case Phase::Destroy:
      if (!rootScope.endSent && packageData.onDestroyNodeId) {
        const auto result = lifecycle->destroy(packageData.onDestroyNodeId->data(),
                                               options.instructionBudget);
        if (result != Result::Ok) {
          return result;
        }
        rootScope.endSent = true;
        cursor.phase = Phase::Pump;
      } else {
        cursor.phase = Phase::FinishLifecycle;
      }
      break;
    case Phase::Pump: {
      const auto result = pump(rootScope.age);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = Phase::Dispatch;
      break;
    }
    case Phase::Dispatch: {
      const auto result = dispatchScheduled(rootScope.age);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = Phase::Notify;
      break;
    }
    case Phase::Notify: {
      const auto result = notifyOwnerDestroy(rootScope.age);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = Phase::CheckAfterDestroy;
      break;
    }
    case Phase::CheckAfterDestroy:
      if (rootScope.timeOver()) { // what On Destroy started has no time left either
        const auto result = dropRemainingWork();
        if (result != Result::Ok) {
          return result;
        }
        cursor.phase = rootScope.forced ? Phase::Done : Phase::FinishLifecycle;
        break;
      }
      cursor.phase = drainCount() != 0 || !scheduledRoutes.empty()
                         ? Phase::Done : Phase::ReadDueAfterDestroy;
      break;
    case Phase::ReadDueAfterDestroy: {
      const auto result = nextDeferredTime(cursor.due);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = std::isfinite(cursor.due) ? Phase::Done : Phase::FinishLifecycle;
      break;
    }
    case Phase::FinishLifecycle: {
      const auto result = lifecycle->finish();
      if (result != Result::Ok) {
        return result;
      }
      rootScope.finished = true;
      cursor.phase = Phase::Done;
      break;
    }
    default:
      return Result::InvalidArgument;
    }
  }
  return Result::Ok;
}
// A single scan item, including its existing side effects. This separation
// does not make the item transactional or resumable: publication and route
// dispatch can still precede a failure. The enclosing scan owns its order.
auto SpawnableHost::Impl::finishRetiredInstance(
    TemplateState &state, const InstanceInfo &instance, RetirementCursor &cursor) -> Result {
  if (!instance.ending) {
    return Result::Ok;
  }
  const auto costScope = cost_timing::Scope{cost_timing::Section::Children}; // #271
  const auto hasContinuations = std::any_of(
      scheduledRoutes.begin(), scheduledRoutes.end(),
      [&](const auto &route) { return route.ownerTag == instance.scopeTag; });
  if (instance.children != 0 || hasContinuations ||
      waitsForGpu(state.data->gpuLifetime, std::min(instance.idleSince, instance.lifeEnd())) ||
      (instance.cpuParticles &&
       (instance.cpuParticles->drainCount() != 0 ||
        instance.cpuParticles->hasPendingRoutes()))) {
    return Result::Ok;
  }
  if (state.pool->hasDeferredSignals()) { // a Delay of its own graph
    auto due = double{};
    auto waiting = false;
    const auto status = state.pool->nextDeferredSignal(instance.id, due, waiting);
    if (status != Result::Ok || waiting) {
      return status;
    }
  }
  auto mutableInstance = findInstance(state, instance.id);
  if (!mutableInstance) {
    return Result::InvalidHandle;
  }
  auto result = preserveCpuEvents(state, *mutableInstance);
  if (result != Result::Ok) {
    return result;
  }
  if (state.data->onDestroyNodeId && !mutableInstance->onDestroySent) {
    // As at the root: nothing of the instance is left, now its own graph hears it. What that starts is waited for.
    auto ownerContext = OwnerTagOperation(currentOwnerTag, mutableInstance->scopeTag);
    auto cpuContext = CpuWorldOperation(activeCpuParticles, mutableInstance->cpuParticles.get());
    result = state.pool->runAfterEnd(instance.id, state.data->onDestroyNodeId->data(),
                                   timesOf(*mutableInstance, rootScope.age), options.instructionBudget);
    mutableInstance->onDestroySent = true;
    mutableInstance->frozen = false;
    cursor.finalized = cursor.notify = true;
    return result;
  }
  if (!mutableInstance->frozen) {
    result = state.pool->endNow(instance.id, mutableInstance->retirementSeed);
    if (result != Result::Ok) {
      return result;
    }
    mutableInstance->frozen = true;
  }
  if (!mutableInstance->endSent) {
    result = publishNaturalDestroy(state, *mutableInstance, rootScope.age,
                                   mutableInstance->retirementSeed);
    if (result != Result::Ok) {
      return result;
    }
    mutableInstance->endSent = true;
  }
  result = state.pool->finalize(instance.id);
  if (result == Result::QueueRejected) {
    return Result::Ok;
  }
  if (result != Result::Ok) {
    return result;
  }
  cursor.finalized = true;
  return Result::Ok;
}

// This fixed-size cursor drives the existing synchronous path. A non-Ok
// phase may already have consumed events or published Destroy; its saved
// position is not a transaction and must not be resumed after failure.
auto SpawnableHost::Impl::finishRetiredInstances(RetirementCursor &cursor) -> Result {
  using Phase = RetirementCursor::Phase;
  while (cursor.phase != Phase::Done) {
    switch (cursor.phase) {
    case Phase::BeginTemplate:
      if (cursor.templateIndex == templates.size()) {
        cursor.phase = cursor.finalized ? Phase::Pump : Phase::Done;
        break;
      }
      if (cursor.templateIndex > templates.size()) {
        return Result::InvalidHandle;
      }
      cursor.instanceIndex = 0;
      cursor.instanceCount = templates[cursor.templateIndex]->instances.size();
      cursor.instanceId = 0;
      cursor.phase = Phase::VisitInstance;
      break;
    case Phase::VisitInstance: {
      if (cursor.templateIndex >= templates.size()) {
        return Result::InvalidHandle;
      }
      auto &state = *templates[cursor.templateIndex];
      if (cursor.instanceIndex == cursor.instanceCount) {
        ++cursor.templateIndex;
        cursor.phase = Phase::BeginTemplate;
        break;
      }
      if (cursor.instanceIndex >= cursor.instanceCount ||
          cursor.instanceIndex >= state.instances.size()) {
        return Result::InvalidHandle;
      }
      if (!cursor.instanceId) { // #376: only what is over has work here; every Signal comes by
        const auto *const first = state.instances.begin();
        const auto *at = first + cursor.instanceIndex;
        while (at != first + cursor.instanceCount && !at->ending) {
          ++at;
        }
        cursor.instanceIndex = static_cast<std::size_t>(at - first);
        if (cursor.instanceIndex == cursor.instanceCount) {
          break;
        }
      }
      auto &instance = state.instances[cursor.instanceIndex];
      if (!cursor.instanceId) {
        cursor.instanceId = instance.id;
      }
      if (!cursor.instanceId || cursor.instanceId != instance.id) {
        return Result::InvalidHandle;
      }
      const auto result = finishRetiredInstance(state, instance, cursor);
      if (result != Result::Ok) {
        return result;
      }
      cursor.instanceId = 0;
      ++cursor.instanceIndex;
      break;
    }
    case Phase::Pump: {
      const auto result = pump(rootScope.age);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = Phase::ReadDue;
      break;
    }
    case Phase::ReadDue: {
      const auto result = nextScheduledTime(cursor.due);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = cursor.due == rootScope.age ? Phase::DispatchDue : Phase::NextRound;
      break;
    }
    case Phase::DispatchDue: {
      const auto result = dispatchScheduled(rootScope.age);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = Phase::NextRound;
      break;
    }
    case Phase::NextRound:
      if (cursor.notify) {
        cursor.notify = false;
        const auto result = notifyOwnerDestroy(rootScope.age);
        if (result != Result::Ok) {
          return result;
        }
      }
      if (cursor.round + 1 == kLbMaxScheduledRounds) {
        return Result::InstructionBudgetExceeded;
      }
      ++cursor.round;
      cursor.templateIndex = 0;
      cursor.instanceIndex = 0;
      cursor.instanceCount = 0;
      cursor.instanceId = 0;
      cursor.finalized = false;
      cursor.phase = Phase::BeginTemplate;
      break;
    default:
      return Result::InvalidArgument;
    }
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::preserveCpuEvents(TemplateState &state,
                                            InstanceInfo &instance) -> Result {
  if (!instance.cpuParticles) {
    return Result::Ok;
  }
  if (const auto flushed = flushCpuStep(instance); flushed != Result::Ok) { // #264
    return flushed;
  }
  const auto pending = instance.cpuParticles->pendingEventCount();
  if (pending > retiredCpuEvents.max_size() - retiredCpuEvents.size()) {
    return Result::InsufficientWork;
  }
  try {
    retiredCpuEvents.reserve(retiredCpuEvents.size() + pending);
    auto event = CpuParticleEvent{};
    while (instance.cpuParticles->popEvent(event)) {
      retiredCpuEvents.push_back(
          {state.data->containerId, instance.id, event});
    }
    return Result::Ok;
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}

auto SpawnableHost::Impl::applyAuthoredForce() -> Result {
  if (rootScope.forced) {
    return Result::Ok;
  }
  auto forceScope = std::uint8_t{};
  auto result =
      rootInstance ? rootInstance->pendingForceRequest(forceScope) : Result::Ok;
  if (result != Result::Ok) {
    return result;
  }
  if (forceScope != 0) {
    return forceTerminate({});
  }
  for (auto &state : templates) {
    // #257: one pass under the pool's lock finds the next instance with a request (a launcher keeps hundreds of
    // instances and pumps once per firing); in id order, which is the order of state->instances.
    for (auto after = GeneratorInstanceId{};;) {
      auto id = GeneratorInstanceId{};
      result = state->pool->nextForceRequest(after, id, forceScope);
      if (result != Result::Ok) {
        return result;
      }
      if (!id) {
        break;
      }
      after = id;
      // Reset retires slots before queued Stop events clear host bookkeeping: only the host's instances count.
      if (!findInstance(*state, id)) {
        continue;
      }
      if (forceScope == 2) {
        return forceTerminate({});
      }
      auto scope = SpawnableScope{};
      scope.kind = SpawnableScopeKind::Instance;
      std::memcpy(scope.containerId, state->data->containerId.data(), 16);
      scope.instanceId = id;
      result = forceTerminate(scope);
      if (result != Result::Ok) {
        return result;
      }
    }
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::forceTerminate(const SpawnableScope &scope)
    -> Result {
  auto &host = *this;
  // #264: the worlds whose advance waits for their template's group advance first, as they did before.
  if (const auto flushed = host.runCpuGroup(); flushed != Result::Ok) {
    return flushed;
  }
  auto at = host.started ? host.rootScope.age : 0;
  if (scope.kind == SpawnableScopeKind::Effect) {
    if (host.rootScope.forced) {
      return Result::Ok;
    }
    // No asynchronous pool job can exist here: pools are private and all
    // evaluations complete inline inside guarded owner operations.
    if (host.started && !host.rootScope.ended()) {
      auto result = host.lifecycle->stop();
      if (result != Result::Ok) {
        return result;
      }
    }
    for (auto &state : host.templates) {
      auto result = state->pool->forceTerminateAll();
      if (result != Result::Ok) {
        return result;
      }
      for (auto &instance : state->instances)
      {
          const auto recycled = host.recycleCpuWorld(*state, instance);
          if (recycled != Result::Ok)
          {
              return recycled;
          }
      }
      state->instances.clear();
    }
    host.scheduledRoutes.clear();
    host.retiredCpuEvents.clear();
    if (host.gameIo) host.gameIo->discardEvents();
    if (auto *properties = host.signalProperties()) { // of Signals that are taken back; there is nothing left to read them from
      properties->closeStep();
      host.clearOrigins();
    }
    // Release facades before the instance and its caller-owned storage.
    // Even a failed first start can have initialized custom/deferred state.
    host.lifecycle.reset();
    if (host.retainForPool) {
      // Cleanup instance state immediately, retaining the preallocated facade
      // and slabs. Pool reset will rebind its handles before the next lease.
      if (host.gameIo) (void)host.rootInstance->setSignalObserver(nullptr,nullptr);
      const auto reset=host.rootInstance->deinitialize();
      if (reset!=Result::Ok) return reset;
    } else {
      host.gameIo.reset();
      host.rootInstance.reset();
      host.rootDefaults.release();
      host.rootWork.release();
    }

    host.eventHead = host.eventCount = 0;
    host.pendingForceEvents.clear();
    host.pendingForceEventHead = 0;
    host.discardChildGameEvents(scope);
    host.pendingPump = false;
    if (host.cpuParticles)
    {
      host.cpuParticles->clear();
    }
    host.rootScope.stopped = host.rootScope.finished = host.rootScope.forced = true;
    return host.appendEvent(SpawnableHostEventKind::ForceTerminated, nullptr, 0,
                            at, 0);
  }

  auto state = host.findTemplate(scope.containerId);
  if (!state) {
    return Result::InvalidHandle;
  }
  struct SubtreeItem final {
    TemplateState *state = nullptr;
    GeneratorInstanceId id = 0;
    std::uint64_t scopeTag = 0;
  };
  auto subtree = std::vector<SubtreeItem>{{state, scope.instanceId, 0}};
  if (auto instance = host.findInstance(*state, scope.instanceId)) {
    subtree[0].scopeTag = instance->scopeTag;
    for (auto cursor = std::size_t{}; cursor < subtree.size(); ++cursor) {
      const auto ownerTag = subtree[cursor].scopeTag;
      for (auto &candidate : host.templates) {
        for (const auto &child : candidate->instances) {
          if (child.ownerTag == ownerTag) {
            subtree.push_back({candidate.get(), child.id, child.scopeTag});
          }
        }
      }
      if (subtree.size() >
          host.pendingForceEvents.max_size() - host.pendingForceEvents.size()) {
        return Result::InsufficientWork;
      }
      host.pendingForceEvents.reserve(host.pendingForceEvents.size() + subtree.size());
    }
  }
  auto hasPending = false;
  auto sourceInSubtree = [&](const Impl::ScheduledRoute &item) {
    return std::any_of(subtree.begin(), subtree.end(), [&](const auto &owned) {
      return item.sourceInstanceId == owned.id &&
             item.continuation.route &&
             sameId(item.continuation.route->sourceContainerId.data(),
                    owned.state->data->containerId.data());
    });
  };
  auto ownerInSubtree = [&](std::uint64_t ownerTag) {
    return std::any_of(subtree.begin(), subtree.end(), [&](const auto &owned) {
      return ownerTag == owned.scopeTag && owned.scopeTag != 0;
    });
  };
  auto routeAffected = [&](const Impl::ScheduledRoute &item) {
    return sourceInSubtree(item) || ownerInSubtree(item.ownerTag);
  };
  hasPending = std::any_of(host.scheduledRoutes.begin(),
                           host.scheduledRoutes.end(), routeAffected);
  auto matches = [&](const SpawnableHostEvent &event) {
    return event.kind != SpawnableHostEventKind::ForceTerminated &&
           std::any_of(subtree.begin(), subtree.end(), [&](const auto &owned) {
             return event.instanceId == owned.id &&
                    sameId(event.containerId,
                           owned.state->data->containerId.data());
           });
  };
  auto removed = std::size_t{};
  for (auto index = std::size_t{}; index < host.eventCount; ++index) {
    if (matches(host.events[(host.eventHead + index) % host.events.size()])) {
      ++removed;
    }
  }
  const auto wasActive = std::any_of(
      subtree.begin(), subtree.end(), [&](const auto &owned) {
        return host.findInstance(*owned.state, owned.id) != nullptr;
      });

  for (auto &candidate : host.templates) {
    for (const auto &owned : subtree) {
      if (!owned.scopeTag) {
        continue;
      }
      auto result = candidate->pool->cancelSpawnsOwned(owned.scopeTag);
      if (result != Result::Ok) {
        return result;
      }
    }
  }
  for (const auto &item : host.scheduledRoutes) {
    if (!routeAffected(item)) {
      continue;
    }
    if (host.lifecycle) {
      const auto result = host.lifecycle->cancelScheduled(item.token);
      if (result != Result::Ok) {
        return result;
      }
    }
  }
  host.scheduledRoutes.erase(
      std::remove_if(host.scheduledRoutes.begin(), host.scheduledRoutes.end(),
                     routeAffected),
      host.scheduledRoutes.end());

  for (auto index = subtree.size(); index > 0; --index) {
    const auto &owned = subtree[index - 1];
    if (auto *instance = host.findInstance(*owned.state, owned.id)) { // #264
      if (const auto flushed = host.flushCpuStep(*instance); flushed != Result::Ok) return flushed;
    }
    const auto result = owned.state->pool->forceTerminate(owned.id);
    if (result != Result::Ok) {
      return result;
    }
  }
  for (const auto &owned : subtree) {
    auto childScope = SpawnableScope{};
    childScope.kind = SpawnableScopeKind::Instance;
    std::memcpy(childScope.containerId, owned.state->data->containerId.data(), 16);
    childScope.instanceId = owned.id;
    host.discardChildGameEvents(childScope);
    if (auto *instance = host.findInstance(*owned.state, owned.id))
    {
        const auto recycled = host.recycleCpuWorld(*owned.state, *instance);
        if (recycled != Result::Ok)
        {
            return recycled;
        }
    }
    host.removeInstance(*owned.state, owned.id);
  }
  host.retiredCpuEvents.erase(
      std::remove_if(host.retiredCpuEvents.begin(), host.retiredCpuEvents.end(),
                     [&](const auto &item) {
                       return std::any_of(
                           subtree.begin(), subtree.end(), [&](const auto &owned) {
                             return item.instanceId == owned.id &&
                                    sameId(item.containerId.data(),
                                           owned.state->data->containerId.data());
                           });
                     }),
      host.retiredCpuEvents.end());
  auto kept = std::size_t{};
  for (auto index = std::size_t{}; index < host.eventCount; ++index) {
    const auto &event =
        host.events[(host.eventHead + index) % host.events.size()];
    if (matches(event)) {
      continue;
    }
    if (kept != index) {
      host.events[(host.eventHead + kept) % host.events.size()] = event;
    }
    ++kept;
  }
  host.eventCount = kept;
  // Do not pump: that could execute unrelated natural routes while cancelling.
  // Cleanup notices are retained independently of the bounded lifecycle ring.
  if (!wasActive && !removed && !hasPending) {
    return Result::Ok;
  }
  for (auto index = subtree.size(); index > 0; --index) {
    const auto &owned = subtree[index - 1];
    const auto result = host.appendForceEvent(
        owned.state->data->containerId.data(), owned.id, at);
    if (result != Result::Ok) {
      return result;
    }
  }
  return Result::Ok;
}
} // namespace liberafx
