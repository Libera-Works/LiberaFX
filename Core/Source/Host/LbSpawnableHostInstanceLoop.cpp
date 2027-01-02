// The Spawnable instance loop of a frame (SpawnableHost::Impl::advanceInstances): every live instance, depth by depth and
// template by template, takes the step of a scope (advanceScope, LbSpawnableHostScope.cpp) and is pumped; its CPU
// world's advance is recorded and run with its template's others (#264, LbSpawnableHostCpuGroups.cpp). #276: the pump
// after it runs only when something could be waiting for it (pumpNeeded).
#include "LbSpawnableHostInternal.h"
#include "LbPhaseTimers.h"

#include <algorithm>

namespace liberafx {
using namespace spawnable_host_detail;

// The Spawnable instances, depth by depth and template by template. #264: each instance's CPU particle world advance
// is recorded where it ran (deferCpuStep) and the template's recorded ones run after its last instance
// (runCpuGroup), so they can go to the game's threads together; whatever needs one of those worlds sooner advances it
// first (flushCpuStep). Every way out runs what is recorded, so the frame ends with every world advanced.
auto SpawnableHost::Impl::advanceInstances(double at) -> Result {
  auto result = advanceInstanceLoop(at);
  const auto grouped = runCpuGroup();
  return result != Result::Ok ? result : grouped;
}

// #276: whether pump(at) could do anything now. Without a retried pump, a root end request or a pool with queued
// spawns, events, signal events or an instance's end request (or a pool executing, which pump reports as Busy), pump
// finds nothing in its first round and only clears pendingPump, which is already clear; most instances queue nothing.
auto SpawnableHost::Impl::pumpNeeded() -> bool {
  if (rootScope.forced) {
    return false; // pump returns at once
  }
  if (pendingPump) {
    return true;
  }
  if (rootInstance) {
    auto scope = std::uint8_t{};
    if (rootInstance->pendingForceRequest(scope) != Result::Ok || scope != 0) {
      return true;
    }
  }
  for (const auto &state : templates) {
    if (state->pool->hasPendingWork()) {
      return true;
    }
  }
  return false;
}

auto SpawnableHost::Impl::advanceInstanceLoop(double at) -> Result {
  auto result = Result::Ok;
  auto idsLease = ScratchLease<GeneratorInstanceId>(scratchInstanceIds);
  const auto pass = ++evaluationPass;
  for (auto round = std::size_t{}; goesOn(round); ++round) {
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
        if (isHeld(*instance)) { // #515
          instance->evaluatedPass = pass;
          continue;
        }
        foundPending = true;
        instance->evaluatedPass = pass;
        const auto frozen = instance->frozen;
        auto ownerContext = OwnerTagOperation(currentOwnerTag, instance->scopeTag);
        auto cpuContext = CpuWorldOperation(activeCpuParticles, instance->cpuParticles.get());
        result = advanceScope(instanceRef(state, *instance), at);
        if (frozen && result == Result::Ok) {
          continue; // nothing of it is new to the others
        }
        if (result == Result::Ok) {
          phase_timers::Scope pumpPhase{phase_timers::Phase::InstancePump};
          if (pumpNeeded()) {
            result = pump(at);
          }
        }
        if (result != Result::Ok) {
          return result;
        }
        if (rootScope.forced) {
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

} // namespace liberafx
