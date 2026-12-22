// One step of one scope (docs/design/root-as-spawnable.md): the effect's root and every instance of a Spawnable Group or
// Effect node take the same path. A ScopeRef says where the scope's graph and particles are kept; the rules ask its record.
#include "LbSpawnableHostInternal.h"
#include "LbSpawnableHostCpuStep.h"
#include "LbPhaseTimers.h"
#include "LbTicks.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::spawnable_host_detail {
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
                                 *step.quality, step.frameDelta);
  }
  if (result != Result::Ok && step.hostFailure) {
    *step.hostFailure = result; // also QueueRejected: here it is not the host's event queue being full
  }
  return result;
}
} // namespace liberafx::spawnable_host_detail

namespace liberafx {
using namespace spawnable_host_detail;

// A step of the scope's particles with nothing chosen yet: the caller says which of prepare, deliver and advance run.
auto SpawnableHost::Impl::cpuStep(const ScopeRef &scope, double at, double delta) noexcept -> CpuStep {
  auto step = CpuStep{scope.world, at, delta, options.instructionBudget, scope.record.emitsAt(at)};
  step.advance = false;
  step.quality = &quality;
  // An error of the root's particles always stays with the host; an instance's comes back through its pool.
  step.hostFailure = scope.state ? nullptr : &failure;
  return step;
}

auto SpawnableHost::Impl::stepWorld(const ScopeRef &scope, CpuStep &step) noexcept -> Result {
  if (!scope.world) {
    return Result::Ok;
  }
  return scope.state ? scope.state->pool->withInstance(scope.instance->id, runCpuStep, &step)
                     : runCpuStep(&step, *rootInstance);
}

auto SpawnableHost::Impl::timesOf(const InstanceInfo &instance, double at) const noexcept -> GeneratorPool::InstanceFrame {
  auto frame = GeneratorPool::InstanceFrame{};
  frame.effectTime = at;
  frame.frameDelta = frameDelta;
  frame.realEffectTime = realTimeAt(at);
  frame.realInstanceAge = std::max(0.0, ticks::elapsedSeconds(frame.realEffectTime, instance.realStart));
  frame.realFrameDelta = realFrameDelta;
  return frame;
}

// Quality, time, live inputs and the particles' prepare. #276: one pool call, with the results and order of
// setHostQuality, setTimeContext, setLive and withInstance. The owner is read first; a read error is reported where
// setLive would have run.
auto SpawnableHost::Impl::enterInstance(const ScopeRef &scope, double at, CpuStep &step) -> Result {
  phase_timers::Scope setupPhase{phase_timers::Phase::InstanceSetup};
  auto frame = timesOf(*scope.instance, at);
  frame.quality = quality;
  const auto &liveInputs = scope.state->data->liveInputs;
  if (liveInputs && !liveInputs->empty()) {
    phase_timers::Scope capturesPhase{phase_timers::Phase::InstanceCaptures};
    frame.live = true;
    frame.liveResult = readCaptures(*liveInputs, scope.record.ownerTag);
    frame.captures = captureScratch.data();
    frame.captureCount = captureScratch.size();
  }
  if (scope.world) {
    frame.access = runCpuStep;
    frame.context = &step;
  }
  return scope.state->pool->prepareInstance(scope.instance->id, frame);
}

// One frame of a scope: its particles take what arrived since the last one, its graph is evaluated, its particles get
// the Signals and advance. The graph of an instance that is over is not evaluated again (its values stay for the
// Destroy route); the root's is, until the effect ends.
auto SpawnableHost::Impl::advanceScope(const ScopeRef &scope, double at) -> Result {
  auto result = Result::Ok;
  auto step = cpuStep(scope, at, frameDelta);
  step.prepare = true;
  if (!scope.state) {
    result = stepWorld(scope, step);
    if (result == Result::Ok) {
      result = evaluateParent(at);
    }
    if (result == Result::Ok) {
      result = applyAuthoredForce(); // an instance's request is applied by the pump after it
    }
    if (result != Result::Ok || scope.record.forced) {
      return result;
    }
    step.prepare = false;
  } else if (!scope.instance->frozen) {
    result = enterInstance(scope, at, step);
    if (result == Result::Ok) {
      phase_timers::Scope evaluatePhase{phase_timers::Phase::InstanceEvaluate};
      result = scope.state->pool->evaluate(scope.instance->id, at);
    }
    if (result != Result::Ok) {
      return result;
    }
    step.prepare = false;
  }
  step.emitting = scope.record.emitsAt(at); // asked again: the evaluation may have ended the scope
  step.deliverSignals = true;
  if (!scope.state) {
    step.advance = true;
    return stepWorld(scope, step);
  }
  if (!scope.world) {
    return Result::Ok;
  }
  phase_timers::Scope deliverPhase{phase_timers::Phase::InstanceCpuStep};
  result = stepWorld(scope, step);
  // #264: an instance's particles advance together with those of its template's other instances.
  return result == Result::Ok
             ? deferCpuStep(*scope.state, *scope.instance, at, frameDelta, step.emitting, quality)
             : result;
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

// #180, #290: a scope with End when idle ends naturally once it cannot emit, holds no waiting Signals and no group it
// owns still matters: what lives finishes its life while the scope is ending, and its end Signal fires afterwards.
auto SpawnableHost::Impl::endScopeIfIdle(const ScopeRef &scope, double at, bool &began) -> Result {
  began = false;
  const auto &record = scope.record;
  const auto *state = scope.state;
  if (record.ending || record.finished || std::isfinite(record.life)) {
    return Result::Ok;
  }
  if (!state && (!packageData.autoDestroyWhenIdle ||
                 (templates.empty() && packageData.cpuPrograms.empty() && !packageData.rootGpuLifetimeKnown))) {
    return Result::Ok;
  }
  // #290: the engine births a GPU burst in the first frame that has a length.
  const auto gpu = state ? state->data->gpuLifetime : rootGpuLifetime();
  // An Effect node lasts at least a step, so two that start each other do not go round for ever in one. With GPU
  // particles only and no known lifetime nothing says when they are over: it stays, as at the root.
  if (state && !state->ownsTemplates && (!(at > record.start) || (!scope.world && gpu && !gpu->known))) {
    return Result::Ok;
  }
  if (gpu && gpu->known && !(at > record.start)) {
    return Result::Ok;
  }
  // A connected rate may become positive later: the scope runs on until its Life Time or an explicit end, even while
  // the rate is 0.
  if (state ? state->data->dynamicEmissionKeepAlive : packageData.dynamicEmissionKeepAlive) {
    return Result::Ok;
  }
  // #194: a scope that holds only lifetime-less things (Direct Draws) stays until stopped.
  if (lifetimeless(scope.world, state ? &state->data->containerId : nullptr,
                   state ? state->data->gpuContainersJson : packageData.rootGpuContainersJson)) {
    return Result::Ok;
  }
  if (scope.world && (scope.world->canEmit() || scope.world->holdsIdle() || scope.world->hasPendingRoutes() ||
                      (!state && scope.world->publishesFields(at)))) { // #382: the root publishes the effect's Fields
    return Result::Ok;
  }
  scope.record.idleSince = std::min(record.idleSince, at); // #290
  if (childrenKeep(record)) {
    return Result::Ok;
  }
  auto due = std::numeric_limits<double>::infinity();
  auto waiting = false;
  auto result = state ? state->pool->nextDeferredSignal(scope.instance->id, due, waiting) : nextDeferredTime(due);
  if (result != Result::Ok || waiting || std::isfinite(due)) {
    return result;
  }
  if (state) {
    scope.record.life = std::max(0.0, ticks::elapsedSeconds(at, record.start));
    scope.record.ending = true;
    result = state->pool->closeSignals(scope.instance->id);
  } else {
    result = beginFinish(at, std::numeric_limits<double>::infinity(), false);
    if (result == Result::Ok) {
      result = notifyOwnerDestroy(at);
    }
  }
  began = result == Result::Ok;
  return result;
}

// The automatic end of every running Effect node, inner ones first, at the end of a step as for the root.
auto SpawnableHost::Impl::endIdleInstances(double at, bool &began) -> Result {
  began = false;
  for (auto depth = std::uint8_t{12}; endsIdleInstances && depth > 0; --depth) {
    for (const auto &state : templates) {
      if (state->depth != depth || !state->data->endWhenIdle) {
        continue;
      }
      for (auto &instance : state->instances) {
        auto ended = false;
        const auto result = endScopeIfIdle(instanceRef(*state, instance), at, ended);
        began = began || ended;
        if (result != Result::Ok) {
          return result;
        }
      }
    }
  }
  return Result::Ok;
}
} // namespace liberafx
