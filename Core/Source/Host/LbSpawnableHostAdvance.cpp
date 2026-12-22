// SpawnableHost frame advance (boundaries, frames, strict driver) and host quality.
#include "../Particles/LbCpuParticleParallel.h"
#include "LbSpawnableHostInternal.h"
#include "LbPhaseTimers.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "LbTicks.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

#if defined(LIBERAFX_PHASE_TIMERS)
namespace liberafx::phase_timers {
auto totals() noexcept -> Totals& {
  static auto value = Totals{};
  return value;
}
auto stepTotals() noexcept -> StepTotals& {
  static auto value = StepTotals{};
  return value;
}
} // namespace liberafx::phase_timers
#endif

namespace liberafx {
using namespace spawnable_host_detail;

// This cursor tracks phases that returned Ok, but an individual phase may
// have partial effects on failure or recurse into finishIfQuiescent. It is
// not a suspension point or permission to replay a non-Ok phase.
auto SpawnableHost::Impl::advanceFrameBoundary(
    double at, AdvanceBoundaryPhase &phase) -> Result {
  while (phase != AdvanceBoundaryPhase::Done) {
    auto result = Result::Ok;
    auto next = AdvanceBoundaryPhase::Done;
    phase_timers::Scope boundaryPhase{phase == AdvanceBoundaryPhase::Evaluate   ? phase_timers::Phase::FrameEvaluate
                                      : phase == AdvanceBoundaryPhase::Dispatch ? phase_timers::Phase::FrameDispatch
                                      : phase == AdvanceBoundaryPhase::Pump     ? phase_timers::Phase::FramePump
                                                                                : phase_timers::Phase::FrameEnd};
    switch (phase) {
    case AdvanceBoundaryPhase::Evaluate:
      result = advanceScope(rootRef(), at);
      if (result == Result::Ok && !rootScope.forced) result = advanceInstances(at);
      next = AdvanceBoundaryPhase::Dispatch;
      break;
    case AdvanceBoundaryPhase::Dispatch:
      result = dispatchScheduled(at);
      next = AdvanceBoundaryPhase::Pump;
      break;
    case AdvanceBoundaryPhase::Pump:
      result = pump(at);
      next = AdvanceBoundaryPhase::AutoEnd;
      break;
    case AdvanceBoundaryPhase::AutoEnd: {
      if (topologyContinuation) {
        auto began = false;
        result = endScopeIfIdle(rootRef(), at, began);
        next = began ? AdvanceBoundaryPhase::AutoEndFinish : AdvanceBoundaryPhase::Notify;
      } else {
        result = beginAutoEnd(at);
        next = AdvanceBoundaryPhase::Notify;
      }
      break;
    }
    case AdvanceBoundaryPhase::AutoEndFinish:
      result = finishIfQuiescent();
      next = AdvanceBoundaryPhase::Notify;
      break;
    case AdvanceBoundaryPhase::Notify:
      result = notifyOwnerDestroy(at);
      next = AdvanceBoundaryPhase::Finish;
      break;
    case AdvanceBoundaryPhase::Finish:
      result = finishIfQuiescent();
      next = AdvanceBoundaryPhase::Done;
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

// Runs only the post-start frame loop. The enclosing advance still owns the
// operation guard, clock initialization, error handling and completion.
auto SpawnableHost::Impl::advanceFrames(double at) -> Result {
  auto &host = *this;
  if (!host.topologyContinuation) {
    auto result = Result::Ok;
    for (auto round = 0u; !host.rootScope.finished && round < 128; ++round) {
      auto nextDue = std::numeric_limits<double>::infinity();
      result = host.nextScheduledTime(nextDue);
      if (result != Result::Ok) {
        break;
      }
      auto childExpiry = std::numeric_limits<double>::infinity();
      for (const auto &state : host.templates) {
        for (const auto &instance : state->instances) {
          if (!std::isfinite(instance.life)) {
            continue;
          }
          const auto expiry = instance.lifeEnd();
          if (expiry > host.rootScope.age && expiry <= at) {
            childExpiry = std::min(childExpiry, expiry);
          }
        }
      }
      // #290: the frame is cut where the time given to Finish is over.
      if (host.rootScope.deadline > host.rootScope.age) nextDue = std::min(nextDue, host.rootScope.deadline);
      const auto next = std::min(at, std::min(nextDue, childExpiry));
      if (next <= host.rootScope.age) {
        break;
      }
      auto phase = AdvanceBoundaryPhase::Evaluate;
      result = host.advanceFrameBoundary(next, phase);
      if (result != Result::Ok || next >= at) {
        break;
      }
      if (round == 127) {
        result = Result::InstructionBudgetExceeded;
      }
    }
    return result;
  }
  auto &cursor = host.topologyContinuation->scheduler().advance;
  cursor = {};
  cursor.target = at;
  auto result = Result::Ok;
  using Phase = AdvanceFramesCursor::Phase;
  while (cursor.phase != Phase::Done) {
    switch (cursor.phase) {
    case Phase::FindNext: {
      if (host.rootScope.finished) {
        cursor.phase = Phase::Done;
        break;
      }
      auto nextDue = std::numeric_limits<double>::infinity();
      result = host.nextScheduledTime(nextDue);
      if (result != Result::Ok) {
        return result;
      }
      auto childExpiry = std::numeric_limits<double>::infinity();
      for (const auto &state : host.templates) {
        for (const auto &instance : state->instances) {
          if (!std::isfinite(instance.life)) {
            continue;
          }
          const auto expiry = instance.lifeEnd();
          if (expiry > host.rootScope.age && expiry <= cursor.target) {
            childExpiry = std::min(childExpiry, expiry);
          }
        }
      }
      if (host.rootScope.deadline > host.rootScope.age) nextDue = std::min(nextDue, host.rootScope.deadline);
      cursor.next = std::min(cursor.target, std::min(nextDue, childExpiry));
      if (cursor.next <= host.rootScope.age) {
        cursor.phase = Phase::Done;
        break;
      }
      cursor.boundary = AdvanceBoundaryPhase::Evaluate;
      cursor.phase = Phase::RunBoundary;
      break;
    }
    case Phase::RunBoundary:
      result = host.advanceFrameBoundary(cursor.next, cursor.boundary);
      if (result != Result::Ok) {
        return result;
      }
      cursor.phase = Phase::Complete;
      break;
    case Phase::Complete:
      if (cursor.next >= cursor.target) {
        cursor.phase = Phase::Done;
        break;
      }
      if (cursor.round == 127) {
        return Result::InstructionBudgetExceeded;
      }
      ++cursor.round;
      cursor.phase = Phase::FindNext;
      break;
    default:
      return Result::InvalidArgument;
    }
  }
  return Result::Ok;
}

// Strict mode executes the same ordered operations as advance(), but keeps
// the parent position in host-owned storage. This synchronous driver does not
// yet suspend: only a complete phase returning Ok can move to the next one.
auto SpawnableHost::Impl::advanceStrictDriver() -> Result {
  auto &state = topologyContinuation->scheduler();
  const auto at = state.clock.targetEffectTime;
  const auto delta = state.clock.effectDelta;
  while (state.parent != AdvanceParentPhase::Done) {
    auto result = Result::Ok;
    auto next = AdvanceParentPhase::Done;
    switch (state.parent) {
    case AdvanceParentPhase::PendingPump:
      result = pump(rootScope.age);
      next = AdvanceParentPhase::PendingDispatch;
      break;
    case AdvanceParentPhase::PendingDispatch:
      result = dispatchScheduled(rootScope.age);
      next = AdvanceParentPhase::PendingPumpAgain;
      break;
    case AdvanceParentPhase::PendingPumpAgain:
      result = pump(rootScope.age);
      next = AdvanceParentPhase::PendingAutoEnd;
      break;
    case AdvanceParentPhase::PendingAutoEnd: {
      auto began = false;
      result = endScopeIfIdle(rootRef(), rootScope.age, began);
      next = began ? AdvanceParentPhase::PendingAutoEndFinish : AdvanceParentPhase::PendingNotify;
      break;
    }
    case AdvanceParentPhase::PendingAutoEndFinish:
      result = finishIfQuiescent();
      next = AdvanceParentPhase::PendingNotify;
      break;
    case AdvanceParentPhase::PendingNotify:
      result = notifyOwnerDestroy(rootScope.age);
      next = AdvanceParentPhase::PendingFinish;
      break;
    case AdvanceParentPhase::PendingFinish:
      result = finishIfQuiescent();
      next = AdvanceParentPhase::StartRoot;
      break;
    case AdvanceParentPhase::StartRoot:
      result = startRoot(delta);
      next = AdvanceParentPhase::RefreshTime;
      break;
    case AdvanceParentPhase::RefreshTime:
      if (!rootScope.finished && at == rootScope.age && realElapsed != state.clock.previousRealElapsed) {
        result = rootInstance->setTimeContext(at, delta, realTimeAt(at), realTimeAt(at), realFrameDelta);
        if (result == Result::Ok) {
          result = rootInstance->refreshTimeContext();
        }
        if (result != Result::Ok) {
          return result;
        }
        struct RealRefresh { double effect, delta, real, age, realDelta; };
        for (auto &templateState : templates) {
          for (auto &instance : templateState->instances) {
            if (instance.ending) {
              continue;
            }
            auto context = RealRefresh{at, delta, realElapsed,
                std::max(0.0, ticks::elapsedSeconds(realElapsed, instance.realStart)), realFrameDelta};
            result = templateState->pool->withInstance(
                instance.id, [](void *pointer, Instance &value) noexcept -> Result {
                  const auto &clock = *static_cast<RealRefresh *>(pointer);
                  const auto status = value.setTimeContext(
                      clock.effect, clock.delta, clock.real, clock.age, clock.realDelta);
                  return status == Result::Ok ? value.refreshTimeContext() : status;
                }, &context);
            if (result != Result::Ok) {
              return result;
            }
          }
        }
      }
      next = AdvanceParentPhase::Frames;
      break;
    case AdvanceParentPhase::Frames:
      result = advanceFrames(at);
      if (result == Result::Ok) {
        time = at;
      }
      next = AdvanceParentPhase::Done;
      break;
    default:
      return Result::InvalidArgument;
    }
    if (result != Result::Ok) {
      if (state.parent == AdvanceParentPhase::StartRoot ||
          state.parent == AdvanceParentPhase::Frames) {
        if (result == Result::QueueRejected) {
          pendingPump = true;
        } else {
          failure = result;
        }
      } else if (result != Result::QueueRejected) {
        failure = result;
      }
      return result;
    }
    state.parent = next;
  }
  return Result::Ok;
}

auto SpawnableHost::advance(double at, double delta) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  // #151 part 3 / #251: this host's CPU Particle systems may split their Update over the game's threads.
  const auto &options = impl_->options;
  const auto lanes = cpu_particle_parallel::LaneScope{{options.threads, options.cpuParticlesPerLane}};
  return advanceImpl(at, delta, false);
}

auto SpawnableHost::advanceForEffectWorld(double at, double delta, const Threads &threads) -> Result {
  const auto lanes = cpu_particle_parallel::LaneScope{{threads, impl_->options.cpuParticlesPerLane}};
  return advanceImpl(at, delta, true);
}

auto SpawnableHost::advanceImpl(double at, double delta, bool effectWorld) -> Result {
  phase_timers::Scope advancePhase{phase_timers::Phase::HostAdvance};
  const auto costAdvance = cost_timing::Advance{impl_->costTiming.get()}; // #271
  impl_->valuedSignalFirings = 0; // #196: the per-frame cap counts from each advance.
  impl_->beginCpuGroupFrame(); // #264
  // #289: a frozen host's effect time stands still (a time scale of 0 for this advance); the engine's time runs on.
  struct FreezeScale final {
    Impl &host;
    double saved;
    bool active;
    explicit FreezeScale(Impl &value) : host(value), saved(value.timeScale), active(value.gameFrozen) {
      if (active) host.timeScale = 0;
    }
    ~FreezeScale() { if (active) host.timeScale = saved; }
  } freezeScale{*impl_};
  const auto result = impl_->packageData.fixedStepRate != 0 ? advanceFixedImpl(at, delta, effectWorld)
                                                            : advanceStepImpl(at, delta, effectWorld);
  impl_->endCpuGroupFrame();
  return result;
}

// #147 (docs/design/time-determinism.md, "Fixed step"): the engine's time feeds an accumulator; the simulation runs
// whole steps of 1/rate s of effect time on its own clock (each step is an ordinary advance with that delta), so the
// same total time gives the same steps at any frame rate. More than fixedStepMaxSteps steps in one advance: the rest
// of that time is dropped (counted in fixedStepInfo). The first advance starts the effect at the engine's time with
// a zero delta, the same at every frame rate.
auto SpawnableHost::advanceFixedImpl(double at, double delta, bool effectWorld) -> Result {
  auto &host = *impl_;
  if (!std::isfinite(at) || at < 0 || !std::isfinite(delta) || delta < 0) return Result::InvalidArgument;
  const auto inputTicks = ticks::ticksFromSeconds(at);
  if (host.fixedStarted && inputTicks < host.fixedInputTicks) return Result::InvalidArgument;
  const auto stepTicks = ticks::kLbTicksPerSecond / host.packageData.fixedStepRate;
  const auto stepSeconds = ticks::secondsFromTicks(stepTicks);
  // Steps are effect time: the time scale applies to the engine's time before it is cut into steps, and the
  // simulation clock itself runs unscaled.
  struct ScaleOne final {
    Impl &host;
    double saved;
    explicit ScaleOne(Impl &value) : host(value), saved(value.timeScale) { host.timeScale = 1; }
    ~ScaleOne() { host.timeScale = saved; }
  };
  if (!host.fixedStarted) {
    auto result = Result::Ok;
    {
      ScaleOne scale(host);
      result = advanceStepImpl(ticks::secondsFromTicks(inputTicks), 0, effectWorld);
    }
    if (result == Result::Ok || result == Result::QueueRejected) {
      host.fixedStarted = true;
      host.fixedInputTicks = inputTicks;
      host.fixedInputDelta = delta;
      host.fixedPendingTicks = 0;
      host.fixedStepsLast = 0;
      host.fixedStepValues.clear();
  host.fixedStepTimes.clear();
      host.stepOwnerMatrix = host.ownerMatrix; // #283
      host.updateOwnerCorrection();
    }
    return result;
  }
  const auto realTicks = inputTicks - host.fixedInputTicks;
  const auto scaledTicks = host.timeScale == 1
      ? realTicks : ticks::ticksFromSeconds(ticks::secondsFromTicks(realTicks) * host.timeScale);
  host.fixedInputTicks = inputTicks;
  host.fixedInputDelta = delta;
  host.fixedPendingTicks += scaledTicks;
  host.fixedStepsLast = 0;
  host.fixedStepValues.clear();
  host.fixedStepTimes.clear();
  auto steps = host.fixedPendingTicks / stepTicks;
  const auto maxSteps = static_cast<std::uint64_t>(host.packageData.fixedStepMaxSteps);
  if (steps > maxSteps) {
    const auto dropped = (steps - maxSteps) * stepTicks;
    host.fixedPendingTicks -= dropped;
    host.fixedDroppedTicks += dropped;
    steps = maxSteps;
  }
  ScaleOne scale(host);
  // A step left work queued (QueueRejected): finish it at the same simulation time before stepping on.
  if (host.pendingPump) {
    const auto result = advanceStepImpl(ticks::secondsFromTicks(host.realTicks), 0, effectWorld);
    if (result != Result::Ok) return result;
  }
  for (auto step = std::uint64_t{}; step < steps; ++step) {
    // #250: what the particles draw before the last step is the "previous step" render readers mix from.
    if (step + 1 == steps && host.renderInterpolation) host.captureRenderPrevious();
    const auto result = advanceStepImpl(ticks::secondsFromTicks(host.realTicks + stepTicks), stepSeconds, effectWorld);
    if (result == Result::Ok || result == Result::QueueRejected) {
      host.fixedPendingTicks -= stepTicks; // the step's clock moved; queued work finishes on the next advance
      host.recordFixedStepValues(host.fixedStepsLast);
      ++host.fixedStepsLast;
      host.stepOwnerMatrix = host.ownerMatrix; // #283: the owner this step read
    }
    if (result != Result::Ok) {
      host.updateOwnerCorrection();
      return result;
    }
  }
  host.updateOwnerCorrection();
  return Result::Ok;
}

auto SpawnableHost::advanceStepImpl(double at, double delta, bool effectWorld) -> Result {
  auto &host = *impl_;
  const auto reservation = host.executionReservation.load(std::memory_order_acquire);
  const auto expected = effectWorld ? Impl::ExecutionReservation::EffectWorld : Impl::ExecutionReservation::DirectAdvance;
  if (reservation != expected) {
    return Result::Busy;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  // #128: the CPU time of every advance (statistics: last, max, total).
  struct AdvanceTimer final {
    Impl &host;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~AdvanceTimer() {
      const auto ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now() - start).count());
      ++host.advanceCount;
      host.advanceLastNs = ns;
      host.advanceMaxNs = std::max(host.advanceMaxNs, ns);
      host.advanceTotalNs += ns;
    }
  } advanceTimer{host};
  // World Field (#82): advanced on its own, a host is a world of one, so
  // Fields that include this effect (Exclude this effect off) still work,
  // e.g. in the editor preview. EffectWorld binds the shared frame instead.
  struct SelfFields final {
    SpawnableHost *owner = nullptr;
    ~SelfFields() { if (owner) owner->bindWorldFields(nullptr); }
  } selfFields;
  if (!effectWorld && usesWorldFields()) {
    const auto costScope = cost_timing::Scope{cost_timing::Section::FieldTopology}; // #271
    const auto costPart = cost_timing::PartScope{cost_timing::Part::WorldFields}; // #298
    try {
      if (!host.selfFieldFrame) host.selfFieldFrame = std::make_unique<world_field::Frame>();
      if (!host.selfLinger) host.selfLinger = std::make_unique<world_field::LingerGrid>(1.0);
      if (host.time < 0) host.selfLinger->clear(); // a fresh start forgets the air
      host.selfFieldFrame->clear();
      // A host alone is its own World Field: F = O, so nothing moves.
      host.selfFieldFrame->setOrigin(host.origin);
      captureWorldFields(*host.selfFieldFrame);
      host.selfFieldFrame->settle(host.selfLinger.get(), std::isfinite(delta) && delta > 0 ? delta : 0.0);
      selfFields.owner = this;
      bindWorldFields(host.selfFieldFrame.get());
    } catch (const std::bad_alloc &) {
      return Result::InsufficientWork;
    }
  }
  host.invalidateTopologyEpoch();
  auto localClock = topology::detail::CpuTopologyContinuation::SchedulerClock{};
  auto &clock = host.topologyContinuation ? host.topologyContinuation->scheduler().clock : localClock;
  clock.previousRealElapsed = host.realElapsed;
  clock.requestedRealTime = at;
  clock.requestedRealDelta = delta;
  clock.timeScale = host.timeScale;
  clock.initialRootAge = host.rootScope.age;
  // Earlier means an earlier tick: the stored clock is on the grid, so a summed host time may sit just below it.
  if (!std::isfinite(at) || at < 0 || ticks::ticksFromSeconds(at) < host.realTicks || !std::isfinite(delta) || delta < 0)
    return Result::InvalidArgument;
  // #144 stage 5: the absolute host time converts to ticks once; deltas are differences of converted times, so the
  // effect clock never drifts from the host clock however the frames are split. At scale 1 the effect clock moves by
  // exactly the real ticks; otherwise each frame adds round(real ticks x scale).
  const auto realAtTicks = std::max(ticks::ticksFromSeconds(at), host.realTicks);
  const auto scaleTicks = [&](std::uint64_t value) -> std::uint64_t {
    return clock.timeScale == 1 ? value : ticks::ticksFromSeconds(ticks::secondsFromTicks(value) * clock.timeScale);
  };
  const auto effectAtTicks = host.effectTicks + scaleTicks(realAtTicks - host.realTicks);
  const auto realAt = ticks::secondsFromTicks(realAtTicks);
  const auto scaledAt = ticks::secondsFromTicks(effectAtTicks);
  const auto scaledDelta = ticks::secondsFromTicks(scaleTicks(ticks::ticksFromSeconds(clock.requestedRealDelta)));
  if (!std::isfinite(scaledAt) || !std::isfinite(scaledDelta)) return Result::NonFinite;
  clock.targetEffectTime = scaledAt;
  clock.effectDelta = scaledDelta;
  at = scaledAt;
  if (!std::isfinite(at) || at < 0 || (host.time >= 0 && at < host.time) ||
      at < host.rootScope.age || !std::isfinite(delta) || delta < 0) {
    return Result::InvalidArgument;
  }
  if (host.rootScope.forced) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.rootScope.stopped) {
    return Result::NotReady;
  }
  // #231: Stop rows follow this boundary's quality tier.
  if (const auto stops = host.applyQualityStops(); stops != Result::Ok) return stops;
  try {
    host.realElapsed = realAt;
    host.effectElapsed = scaledAt;
    host.realTicks = realAtTicks;
    host.effectTicks = effectAtTicks;
    host.realFrameDelta = ticks::secondsFromTicks(ticks::ticksFromSeconds(clock.requestedRealDelta));
    delta = clock.effectDelta;
    host.frameDelta = delta;
    if (host.topologyContinuation) {
      host.topologyContinuation->scheduler().parent = host.pendingPump
          ? topology::detail::CpuTopologyContinuation::AdvanceParentPhase::PendingPump
          : topology::detail::CpuTopologyContinuation::AdvanceParentPhase::StartRoot;
      return host.advanceStrictDriver();
    }
    auto result = Result::Ok;
    if (host.pendingPump) {
      result = host.pump(host.rootScope.age);
      if (result == Result::Ok) {
        result = host.dispatchScheduled(host.rootScope.age);
      }
      if (result == Result::Ok) {
        result = host.pump(host.rootScope.age);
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
      if (result != Result::Ok) {
        if (result != Result::QueueRejected) {
          host.failure = result;
        }
        return result;
      }
    }
    result = host.startRoot(delta);
    if (result != Result::Ok) {
      if (result == Result::QueueRejected) {
        host.pendingPump = true;
      } else {
        host.failure = result;
      }
      return result;
    }
    if (!host.rootScope.finished && at == host.rootScope.age && host.realElapsed != clock.previousRealElapsed) {
      result = host.rootInstance->setTimeContext(at, delta, host.realTimeAt(at), host.realTimeAt(at), host.realFrameDelta);
      if (result == Result::Ok) result = host.rootInstance->refreshTimeContext();
      if (result != Result::Ok) return result;
      struct RealRefresh { double effect, delta, real, age, realDelta; };
      for (auto& state : host.templates) for (auto& instance : state->instances) {
        if (instance.ending) continue;
        auto context = RealRefresh{at, delta, host.realElapsed, std::max(0.0, ticks::elapsedSeconds(host.realElapsed, instance.realStart)), host.realFrameDelta};
        result = state->pool->withInstance(instance.id, [](void* pointer, Instance& value) noexcept -> Result {
          const auto& clock = *static_cast<RealRefresh*>(pointer);
          const auto status = value.setTimeContext(clock.effect, clock.delta, clock.real, clock.age, clock.realDelta);
          return status == Result::Ok ? value.refreshTimeContext() : status;
        }, &context);
        if (result != Result::Ok) return result;
      }
    }
    result = host.advanceFrames(at);
    if (result == Result::Ok) {
      host.time = at;
    } else if (result == Result::QueueRejected) {
      host.pendingPump = true;
    } else {
      host.failure = result;
    }
    return result;
  } catch (const std::bad_alloc &) {
    host.failure = Result::InsufficientWork;
    return host.failure;
  }
}

auto SpawnableHost::setHostQuality(const HostQualitySnapshot &snapshot)
    -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return setHostQualityImpl(snapshot);
}

auto SpawnableHost::setHostQualityImpl(const HostQualitySnapshot &snapshot)
    -> Result {
  // #146: not provided → the package's project default tier (else Core reads High).
  if (snapshot.availability == HostQualityAvailability::Unprovided && impl_->packageDefaultTier) {
    auto fallback = snapshot;
    fallback.availability = HostQualityAvailability::Known;
    fallback.tier = *impl_->packageDefaultTier;
    fallback.source = HostQualitySource::PlatformPolicy;
    return setHostQualityImpl(fallback);
  }
  if (impl_->operationActive || impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (impl_->rootScope.forced || !impl_->rootInstance) {
    return Result::NotReady;
  }
  if (static_cast<unsigned>(snapshot.availability) >
          static_cast<unsigned>(HostQualityAvailability::Unsupported) ||
      (snapshot.availability == HostQualityAvailability::Known &&
       (static_cast<unsigned>(snapshot.tier) >
            static_cast<unsigned>(HostQualityTier::Cinematic) ||
        static_cast<unsigned>(snapshot.source) >
            static_cast<unsigned>(HostQualitySource::PlatformPolicy)))) {
    return Result::InvalidValueType;
  }
  auto next = snapshot;
  next.finish = impl_->quality.finish; // #290: the host's own
  auto result = impl_->rootInstance->setHostQuality(next);
  if (result != Result::Ok) {
    return result;
  }
  for (auto &state : impl_->templates) {
    for (const auto &instance : state->instances) {
      result = state->pool->setHostQuality(instance.id, next);
      if (result != Result::Ok) {
        return result;
      }
    }
  }
  impl_->quality = next;
  return Result::Ok;
}

} // namespace liberafx
