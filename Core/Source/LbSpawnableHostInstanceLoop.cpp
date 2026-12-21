// The Spawnable instance loop of a frame (SpawnableHost::Impl::advanceInstances): every live instance, depth by depth and
// template by template, is prepared, evaluated and pumped; its CPU world's advance is recorded and run with its
// template's others (#264, LbSpawnableHostCpuGroups.cpp). #276: one pool call prepares an instance, and the pump after
// it runs only when something could be waiting for it (pumpNeeded).
#include "LbSpawnableHostInternal.h"
#include "LbSpawnableHostCpuStep.h"
#include "LbPhaseTimers.h"
#include "liberafx/LbTicks.h"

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
  if (rootForced) {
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
        phase_timers::Scope setupPhase{phase_timers::Phase::InstanceSetup};
        // #276: quality, time context, live captures and the CPU world's prepare in one pool call, with the
        // results and order of setHostQuality, setTimeContext, setLive and withInstance. The owner is read first;
        // a read error is reported where setLive would have run.
        auto frame = GeneratorPool::InstanceFrame{};
        frame.quality = quality;
        frame.effectTime = at;
        frame.frameDelta = frameDelta;
        frame.realEffectTime = realTimeAt(at);
        frame.realInstanceAge = std::max(0.0, ticks::elapsedSeconds(realTimeAt(at), instance->realStart));
        frame.realFrameDelta = realFrameDelta;
        const auto &liveInputs = state.data->liveInputs;
        if (liveInputs && !liveInputs->empty()) {
          phase_timers::Scope capturesPhase{phase_timers::Phase::InstanceCaptures};
          frame.live = true;
          frame.liveResult = readCaptures(*liveInputs, instance->ownerTag);
          frame.captures = captureScratch.data();
          frame.captureCount = captureScratch.size();
        }
        auto prepareStep = CpuStep{instance->cpuParticles.get(), at, frameDelta,
                            options.instructionBudget,
                            at < ticks::add(instance->start, instance->life),
                            true, false, false, quality, options.cpuTopologyJournal ? &failure : nullptr};
        if (instance->cpuParticles) {
          frame.access = runCpuStep;
          frame.context = &prepareStep;
        }
        result = state.pool->prepareInstance(id, frame);
        setupPhase.stop();
        if (result == Result::Ok && state.data->endWhenIdle) {
          phase_timers::Scope idlePhase{phase_timers::Phase::InstanceIdle};
          result = endInstanceIfIdle(state, *instance, at);
        }
        if (result == Result::Ok) {
          phase_timers::Scope evaluatePhase{phase_timers::Phase::InstanceEvaluate};
          result = state.pool->evaluate(id, at);
        }
        if (result == Result::Ok && instance->cpuParticles) {
          auto step = CpuStep{instance->cpuParticles.get(), at, frameDelta,
                              options.instructionBudget,
                              at < ticks::add(instance->start, instance->life),
                              false, true, false, quality, options.cpuTopologyJournal ? &failure : nullptr};
          phase_timers::Scope deliverPhase{phase_timers::Phase::InstanceCpuStep};
          result = state.pool->withInstance(id, runCpuStep, &step);
          if (result == Result::Ok) {
            result = deferCpuStep(state, *instance, at, frameDelta, at < ticks::add(instance->start, instance->life),
                                  quality);
          }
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

} // namespace liberafx
