// One step of one scope (docs/design/root-as-spawnable.md): the effect's root and every instance of a Spawnable Group or
// Effect node take the same path. A ScopeRef says where the scope's graph and particles are kept; the rules ask its record.
#include "LbSpawnableHostInternal.h"
#include "LbSpawnableHostCpuStep.h"
#include "LbPhaseTimers.h"
#include "LbTicks.h"
#include "../Vm/LbVfxProgramAccess.h"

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
    result = step.world->prepare(instance, step.time);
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

auto groupStarters(const Program &program, const std::vector<std::array<std::uint8_t, 16>> &outputs)
    -> std::vector<std::uint8_t> {
  using namespace vfx_runtime_detail;
  const auto view = ProgramAccess::view(program);
  auto starts = std::vector<std::uint8_t>(view.nodeCount);
  auto logical = std::vector<std::uint8_t>(view.nodeCount); // a Signal that leaves it reaches a node that keeps a value
  const auto isLogical = [&](std::uint32_t node) { return view.node(node).kind == NodeKind::Logical; };
  const auto isGroup = [&](std::uint32_t node) {
    const auto *descriptor = view.bindings ? view.bindings[node].descriptor : nullptr;
    return (descriptor && (descriptor->function == enqueueSpawn || descriptor->function == dispatchTemplateSignal)) ||
           std::any_of(outputs.begin(), outputs.end(), [&](const auto &output) { return sameId(output.data(), view.nodeId(node)); });
  };
  for (auto changed = true; changed;) { // the wires may go round
    changed = false;
    for (auto route = 0u; route < view.routeCount; ++route) {
      const auto *record = view.bytes + view.routes + std::size_t{route} * kLbLogicalSignalRouteRecordSize;
      const auto from = read32(record), to = read32(record + 8);
      const auto group = starts[to] || isGroup(to), value = logical[to] || isLogical(to);
      if ((group && !starts[from]) || (value && !logical[from])) {
        starts[from] = starts[from] || group;
        logical[from] = logical[from] || value;
        changed = true;
      }
    }
  }
  // Such a value can make another of these nodes send a Signal of its own, which no wire of a Signal shows.
  for (auto node = 0u; node < view.nodeCount; ++node) {
    if (starts[node] && isLogical(node)) {
      for (auto other = std::size_t{}; other < starts.size(); ++other) {
        starts[other] = starts[other] || logical[other];
      }
      break;
    }
  }
  return starts;
}
} // namespace liberafx::spawnable_host_detail

namespace liberafx {
using namespace spawnable_host_detail;

// A step of the scope's particles with nothing chosen yet: the caller says which of prepare, deliver and advance run.
auto SpawnableHost::Impl::cpuStep(const ScopeRef &scope, double at, double delta) noexcept -> CpuStep {
  auto step = CpuStep{scope.world, contentTime(scope.record.scopeTag, at), delta, options.instructionBudget, scope.record.emitsAt(at)};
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
  frame.time = frame.effectTime = at;
  frame.frameDelta = frameDelta;
  frame.realEffectTime = realTimeAt(at);
  frame.realInstanceAge = std::max(0.0, ticks::elapsedSeconds(frame.realEffectTime, instance.realStart));
  if (const auto *const pause = pauses ? pauses->find(instance.scopeTag) : nullptr; pause && (pause->standing != 0 || pause->realStanding > 0)) { // #515
    frame.effectTime = PausedGroups::contentTime(pause, at);
    frame.realEffectTime = ticks::elapsedSeconds(frame.realEffectTime, pause->realStanding);
  }
  frame.realFrameDelta = realFrameDelta;
  return frame;
}

// Once, when the host is made: the program and the live inputs of a template do not change while the host exists.
void SpawnableHost::Impl::prepareLiveInputs(TemplateState &state) {
  if (!state.data->liveInputs) {
    return;
  }
  auto lanes = std::size_t{};
  for (const auto &input : *state.data->liveInputs) {
    if (input.width < 1 || input.width > 4 || lanes + input.width > 256) {
      return; // an error of the first read (appendCapture)
    }
    lanes += input.width;
  }
  state.liveCaptures.reserve(lanes);
  for (const auto &input : *state.data->liveInputs) {
    for (auto lane = 0u; lane < input.width; ++lane) {
      auto &capture = state.liveCaptures.emplace_back();
      std::memcpy(capture.nodeId, input.targetNodeId.data(), 16);
      capture.component = static_cast<std::uint8_t>(lane);
    }
  }
  state.liveSources.resize(state.data->liveInputs->size());
}

// #384: what the host writes into one instance and not into the others: what it is spawned with, its live inputs and its
// Game I/O. All other constants are read by the instances of the group together.
auto SpawnableHost::Impl::giveInputs(TemplateState &state) -> Result {
  auto nodes = std::vector<std::array<std::uint8_t, 16>>{};
  for (const auto &input : state.data->inputs) {
    nodes.push_back(input.templateNodeId);
  }
  for (const auto *list : {&state.data->capturedInputs, &state.data->liveInputs}) {
    for (auto at = std::size_t{}; *list && at < (*list)->size(); ++at) {
      nodes.push_back((**list)[at].targetNodeId);
    }
  }
  for (auto index = std::size_t{}; index < state.program.gameIoPortCount(); ++index) {
    auto port = ProgramGameIoPort{};
    if (!state.program.gameIoPort(index, port) ||
        (port.kind != static_cast<std::uint8_t>(NamedIoKind::InputProperty) && !port.signalValue)) {
      continue;
    }
    for (auto row = 0u; row < port.nodeCount; ++row) {
      std::memcpy(nodes.emplace_back().data(), row ? port.additionalNodeIds[row - 1] : port.nodeId, 16);
    }
  }
  return state.program.giveInputs(reinterpret_cast<const std::uint8_t(*)[16]>(nodes.data()), nodes.size());
}

// readCaptures for the live inputs of one instance, into state.liveCaptures: the same checks in the same order.
auto SpawnableHost::Impl::readLiveInputs(TemplateState &state, std::uint64_t ownerTag) -> Result {
  auto owner = static_cast<TemplateState *>(nullptr);
  auto instance = static_cast<InstanceInfo *>(nullptr);
  if (!findScope(ownerTag, owner, instance)) {
    return Result::InvalidHandle;
  }
  auto *capture = state.liveCaptures.data();
  auto *source = state.liveSources.data();
  for (const auto &input : *state.data->liveInputs) {
    if (input.sourceContainerId &&
        (!owner || !spawnable_host_detail::sameId(input.sourceContainerId->data(), owner->data->containerId.data()))) {
      return Result::InvalidBinary;
    }
    double values[4];
    auto width = std::uint8_t{};
    const auto result = owner ? owner->pool->value(instance->id, input.sourceNodeId.data(), sourcePort(input), *source, values, width)
                              : rootInstance->valueComponents(input.sourceNodeId.data(), sourcePort(input), *source, values, width);
    if (result != Result::Ok) {
      return result;
    }
    if (input.width > width) {
      return Result::InvalidBinary;
    }
    for (auto lane = 0u; lane < input.width; ++lane) {
      (capture++)->value = values[lane];
    }
    ++source;
  }
  return Result::Ok;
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
    const auto &captures = scope.state->liveSources.empty() ? captureScratch : scope.state->liveCaptures;
    frame.liveResult = scope.state->liveSources.empty() ? readCaptures(*liveInputs, scope.record.ownerTag)
                                                        : readLiveInputs(*scope.state, scope.record.ownerTag);
    frame.captures = captures.data();
    frame.captureCount = captures.size();
  }
  if (scope.world) {
    frame.access = runCpuStep;
    frame.context = &step;
  }
  return scope.state->pool->prepareInstance(scope.instance->id, frame);
}

// #562: a Delay that ends with the frame gives its Signal before the particles of its scope advance, so they are born in this
// frame. After them, as every Signal that comes later, they would be born one frame late, and only on the CPU: the count of
// GPU particles is read when the frame is over. A Delay that ends within a frame cuts it, and the rest of the frame is theirs.
// Not a Signal that could start a group: that begins after everything has advanced. What waits behind it for the same time
// waits with it, so the order of the Signals stays.
auto SpawnableHost::Impl::dispatchDelaysAtFrameEnd(const ScopeRef &scope, double at) -> Result {
  if (at != frameEnd || !scope.world) {
    return Result::Ok;
  }
  const auto &held = scope.state ? scope.state->startsGroups : startsGroups;
  if (!scope.state && !held.empty()) { // a group that starts at this time after the end of another one comes before every Delay
    auto route = ScheduledEvent{};
    auto waits = false;
    const auto result = lifecycle->nextScheduled(route, waits);
    if (result != Result::Ok || (waits && route.time == at)) {
      return result;
    }
  }
  for (auto round = std::size_t{}; round < kLbMaxScheduledRounds; ++round) {
    auto due = double{};
    auto pending = false;
    auto node = std::uint32_t{};
    auto result = scope.state ? scope.state->pool->nextDeferredSignal(scope.instance->id, due, pending, &node)
                              : lifecycle->nextDeferredSignal(due, pending, &node);
    if (result != Result::Ok || !pending || due != at || (node < held.size() && held[node])) {
      return result;
    }
    if (scope.state) {
      auto ownerContext = OwnerTagOperation(currentOwnerTag, scope.instance->scopeTag);
      auto cpuContext = CpuWorldOperation(activeCpuParticles, scope.world);
      result = scope.state->pool->dispatchDeferredSignal(scope.instance->id, at, options.instructionBudget);
    } else {
      result = lifecycle->dispatchDeferredSignal(at, options.instructionBudget);
    }
    if (result != Result::Ok || scope.record.forced) {
      return result;
    }
  }
  return Result::Ok; // dispatchScheduled finds an endless chain
}

// One frame of a scope: its particles take what arrived since the last one, its graph is evaluated, its particles get
// the Signals and advance. The graph of an instance that is over is not evaluated again (its values stay for the
// Destroy route) unless a late Signal needs it; the root's is, until the effect ends.
auto SpawnableHost::Impl::advanceScope(const ScopeRef &scope, double at) -> Result {
  auto result = Result::Ok;
  auto step = cpuStep(scope, at, frameDelta);
  step.prepare = true;
  if (scope.state && scope.instance->frozen && scope.instance->trailEnd < 0 && scope.world && scope.world->hasSentSignals()) {
    // #402: its Life Time is over, but its particles still send: its graph runs on, as for any late Signal
    // (runInstanceSignal). Handed to the graph as it was at the end, they would carry the time of that end.
    result = scope.state->pool->runAfterEnd(scope.instance->id, nullptr, timesOf(*scope.instance, at), options.instructionBudget);
    if (result != Result::Ok) {
      return result;
    }
    scope.instance->frozen = false;
    scope.instance->runsOn = true;
  }
  if (!scope.state) {
    result = stepWorld(scope, step);
    if (result == Result::Ok) {
      result = evaluateParent(at);
    }
    if (result == Result::Ok) {
      result = applyAuthoredForce(); // an instance's request is applied by the pump after it
    }
    if (result == Result::Ok && !scope.record.forced) {
      result = dispatchDelaysAtFrameEnd(scope, at);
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
    if (result == Result::Ok) {
      result = dispatchDelaysAtFrameEnd(scope, at);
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
             ? deferCpuStep(*scope.state, *scope.instance, step.time, frameDelta, step.emitting, quality)
             : result;
}

auto SpawnableHost::Impl::lifetimeless(const ScopeRef &scope) const -> bool {
  const auto *state = scope.state;
  if (!(state ? state->draws : rootDraws) || (scope.world && !scope.world->lifetimeless()) ||
      !(state ? state->data->gpuBlock : packageData.rootGpuBlock).empty()) {
    return false;
  }
  return std::none_of(templates.begin(), templates.end(), [state](const auto &other) {
    const auto &parent = other->data->parentContainerId;
    return state ? parent && *parent == state->data->containerId : !parent;
  });
}

// #369: a scope ends when its Life Time is over (an ordinary group's pool sees to that itself). Without one,
// #180, #290: a scope with End when idle ends naturally once it cannot emit, holds no waiting Signals and no group it
// owns still matters: what lives finishes its life while the scope is ending, and its end Signal fires afterwards.
auto SpawnableHost::Impl::endScopeIfDone(const ScopeRef &scope, double at, bool &began) -> Result {
  began = false;
  const auto &record = scope.record;
  const auto *state = scope.state;
  if (record.ending || record.finished) {
    return Result::Ok;
  }
  if (std::isfinite(record.life)) { // #369: with a Life Time idleness does not matter, and neither does the switch
    return at < record.lifeEnd() ? Result::Ok : endScope(scope, at, began);
  }
  if (!state && !packageData.autoDestroyWhenIdle) {
    return Result::Ok;
  }
  const auto gpu = state ? state->data->gpuLifetime : rootGpuLifetime();
  // #465: an Effect node whose GPU particles have no end but the scope's own: they stay until the game calls Finish.
  const auto letsGo = gpu && gpu->finishKnown && quality.finish.requested;
  if (state && gpu && !gpu->known && gpu->finishKnown && !letsGo) {
    return Result::Ok;
  }
  // An effect lasts at least a step, so two Effect nodes that start each other do not go round for ever in one. With GPU
  // particles only and no known lifetime nothing says when they are over: it stays. Signals and values keep nothing (#369).
  if (state ? !state->ownsTemplates : templates.empty()) {
    const auto unknownGpu = state ? !scope.world && gpu && !gpu->known && !letsGo
                                  : packageData.cpuPrograms.empty() && !(gpu && gpu->known) &&
                                        !packageData.rootGpuBlock.empty();
    if (!(at > record.start) || unknownGpu) {
      return Result::Ok;
    }
  }
  // A connected rate may become positive later: the scope runs on until its Life Time or an explicit end, even while
  // the rate is 0.
  if (state ? state->data->dynamicEmissionKeepAlive : packageData.dynamicEmissionKeepAlive) {
    return Result::Ok;
  }
  // #194: a scope that only draws lifetime-less things (Direct Draws, post process values) stays until stopped.
  if (lifetimeless(scope)) {
    return Result::Ok;
  }
  if (scope.world && (scope.world->canEmit() || scope.world->holdsIdle(quality.finish.requested) || scope.world->hasPendingRoutes() ||
                      // #382: the root publishes the effect's Fields, and #377 the root of a placed effect its own.
                      ((!state || state->data->ownFields) &&
                       scope.world->publishesFields(state ? ticks::elapsedSeconds(at, record.start) : at)))) {
    return Result::Ok;
  }
  // #393: a Signal that waits on a Delay may still start a burst, so until it has come the scope is not idle.
  auto due = std::numeric_limits<double>::infinity();
  auto waiting = false;
  const auto result = state ? state->pool->nextDeferredSignal(scope.instance->id, due, waiting) : nextDeferredTime(due);
  if (result != Result::Ok) {
    return result;
  }
  if (waiting || std::isfinite(due)) {
    scope.record.signalDue = due; // effect time, for an instance too
    return Result::Ok;
  }
  // #290: the engine births a GPU burst in the first frame that has a length, and so does a CPU system the burst of a
  // Signal that waited: at the time it came, its particles are still to be born (#393).
  if ((gpu && gpu->known && !(at > record.start)) ||
      (((gpu && gpu->known) || scope.world) && record.signalDue > 0 && !(at > record.signalDue))) {
    return Result::Ok;
  }
  scope.record.idleSince = std::min(record.idleSince, at); // #290
  if (childrenKeep(record)) {
    return Result::Ok;
  }
  return endScope(scope, at, began);
}

// The natural end begins: nothing new is emitted, no more Signals from outside, and what lives is waited for.
auto SpawnableHost::Impl::endScope(const ScopeRef &scope, double at, bool &began) -> Result {
  const auto &record = scope.record;
  const auto *state = scope.state;
  auto result = Result::Ok;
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
        if (isHeld(instance)) continue; // #515: it stands still, it is not idle
        auto ended = false;
        const auto result = endScopeIfDone(instanceRef(*state, instance), at, ended);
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
