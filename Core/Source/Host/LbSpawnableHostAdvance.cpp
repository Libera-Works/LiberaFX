// SpawnableHost frame advance (boundaries, frames) and host quality.
#include "../Particles/LbCpuParticleParallel.h"
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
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

// One boundary of a frame: evaluate up to it, then what the evaluation queued, the automatic end and the end itself.
auto SpawnableHost::Impl::advanceFrameBoundary(double at) -> Result {
  auto result = Result::Ok;
  {
    phase_timers::Scope evaluatePhase{phase_timers::Phase::FrameEvaluate};
    result = advanceScope(rootRef(), at);
    if (result == Result::Ok && !rootScope.forced) result = advanceInstances(at);
    if (result == Result::Ok && valueRoutes && !rootScope.forced) result = passYoungestValues(); // #369
  }
  if (result == Result::Ok) {
    phase_timers::Scope dispatchPhase{phase_timers::Phase::FrameDispatch};
    result = dispatchScheduled(at);
  }
  if (result == Result::Ok) {
    phase_timers::Scope pumpPhase{phase_timers::Phase::FramePump};
    result = pump(at);
  }
  if (result != Result::Ok) {
    return result;
  }
  phase_timers::Scope endPhase{phase_timers::Phase::FrameEnd};
  return endBoundary(at);
}

// The end of every boundary: the automatic end, the Owner Destroy of what ended, and the end once nothing is left.
auto SpawnableHost::Impl::endBoundary(double at) -> Result {
  auto result = beginAutoEnd(at);
  if (result == Result::Ok) {
    result = notifyOwnerDestroy(at);
  }
  if (result == Result::Ok) {
    result = finishIfQuiescent();
  }
  return result == Result::Ok && signalProperties() ? closeSignalStep() : result;
}

// Runs only the post-start frame loop. The enclosing advance still owns the
// operation guard, clock initialization, error handling and completion.
auto SpawnableHost::Impl::advanceFrames(double at) -> Result {
  auto &host = *this;
  auto result = Result::Ok;
  frameEnd = at;
  // #376: a frame is cut at most so many times; what is due after that happens at the end of the frame, a little late.
  // Every cut evaluates every instance, so with many of them the cuts are fewer, but never less than 128.
  constexpr auto kLbFrameCutsAlways = std::size_t{128}, kLbMaxFrameCuts = std::size_t{1024}, kLbFrameCutWork = std::size_t{65536};
  for (auto round = std::size_t{}; !host.rootScope.finished; ++round) {
    if (host.pauses) { // #515
      result = host.updatePauses(round == 0);
      if (result != Result::Ok) {
        break;
      }
    }
    auto nextDue = std::numeric_limits<double>::infinity();
    result = host.nextScheduledTime(nextDue);
    if (result != Result::Ok) {
      break;
    }
    auto childExpiry = std::numeric_limits<double>::infinity();
    auto running = std::size_t{1};
    for (const auto &state : host.templates) {
      running += state->instances.size();
      for (const auto &instance : state->instances) {
        if (!std::isfinite(instance.life) || host.isHeld(instance)) {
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
    if (const auto end = host.rootScope.lifeEnd(); end > host.rootScope.age) nextDue = std::min(nextDue, end); // #369
    auto next = std::min(at, std::min(nextDue, childExpiry));
    if (next < at && round >= std::clamp(kLbFrameCutWork / running, kLbFrameCutsAlways, kLbMaxFrameCuts)) {
      next = at;
      result = host.postponeLateWork(at);
      if (result != Result::Ok) {
        break;
      }
    }
    if (next <= host.rootScope.age) {
      break;
    }
    if (host.pauses) host.standStill(next); // #515
    if (host.ownerWay) host.ownerWay->place(next); // #437
    result = host.advanceFrameBoundary(next);
    if (result != Result::Ok || next >= at) {
      break;
    }
  }
  return result;
}

auto SpawnableHost::advance(double at, double delta) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  // #151 part 3 / #251: this host's CPU Particle systems may split their Update over the game's threads.
  const auto &options = impl_->options;
  const auto lanes = cpu_particle_parallel::LaneScope{{options.threads, options.cpuParticlesPerLane}};
  return impl_->packageData.globals.empty() ? advanceImpl(at, delta, false) : advanceWithGlobals(at, delta);
}

auto SpawnableHost::advanceBy(double seconds) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  const auto &options = impl_->options;
  const auto lanes = cpu_particle_parallel::LaneScope{{options.threads, options.cpuParticlesPerLane}};
  return advanceByImpl(seconds, false);
}

auto SpawnableHost::advanceForEffectWorld(double at, double delta, std::uint32_t frameFlags, const Threads &threads)
    -> Result {
  const auto lanes = cpu_particle_parallel::LaneScope{{threads, impl_->options.cpuParticlesPerLane}};
  return frameFlags & kLbFrameAllSteps ? advanceByImpl(delta, true) : advanceImpl(at, delta, true);
}

// #290 (docs/design/game-api.md 2.5): the game gives the time, so none of it is dropped. The clock goes on in ticks from
// where the effect stands.
auto SpawnableHost::checkAdvanceBy(double seconds) const noexcept -> Result {
  const auto &host = *impl_;
  const auto scale = host.gameFrozen ? 1.0 : std::max(1.0, host.timeScale);
  if (!std::isfinite(seconds) || seconds < 0 || seconds * scale > kLbAdvanceByMaximumSeconds) return Result::InvalidArgument;
  if (host.operationActive) return Result::Busy;
  if (!host.started || host.rootScope.stopped || host.rootScope.forced) return Result::NotReady;
  return host.failure;
}

auto SpawnableHost::advanceByImpl(double seconds, bool effectWorld) -> Result {
  if (const auto accepted = checkAdvanceBy(seconds); accepted != Result::Ok) return accepted;
  auto &host = *impl_;
  seconds += std::exchange(host.refusedSeconds, 0.0);
  const auto clock = host.packageData.fixedStepRate != 0 ? host.fixedInputTicks : host.realTicks;
  return advanceImpl(ticks::secondsFromTicks(clock + ticks::ticksFromSeconds(seconds)), seconds, effectWorld, true);
}

auto SpawnableHost::holdForEffectWorld() noexcept -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  if (!host.started || host.rootScope.stopped) return Result::NotReady;
  if (host.failure != Result::Ok) return host.failure;
  host.valuedSignalFirings = 0;
  host.frameDelta = host.realFrameDelta = host.fixedInputDelta = 0;
  host.clearFixedSteps();
  host.updateOwnerCorrection();
  host.noteStillOwner();
  return Result::Ok;
}

auto SpawnableHost::advanceImpl(double at, double delta, bool effectWorld, bool allSteps) -> Result {
  if (impl_->failure == Result::Ok && !impl_->operationActive && impl_->gameMustRead()) { // #376
    if (allSteps) impl_->refusedSeconds = delta;
    return Result::QueueRejected;
  }
  auto &host = *impl_;
  host.refusedSeconds = 0;
  if (host.warmedTicks != 0 && !allSteps && std::isfinite(at) && at >= 0)
    at = ticks::secondsFromTicks(ticks::ticksFromSeconds(at) + host.warmedTicks - std::min(host.heldTicks, ticks::ticksFromSeconds(at)));
  if (host.warmupGoesOn && (host.rootScope.finished || host.rootScope.stopped || host.rootScope.forced)) {
    host.warmupGoesOn = false; // the game ended it meanwhile: its end is like that of any other
    host.warmupOver = true;
  }
  if (host.failure == Result::Ok && !host.operationActive && !host.warmupGoesOn) host.warmupHides = false;
  if (!host.warmupGoesOn && !host.warmupSignals.empty()) fireWarmupSignals();
  if (!host.warmupLeft()) return advanceFrameImpl(at, delta, effectWorld, allSteps);
  return warmUp(at, delta, effectWorld, allSteps);
}

// One that finds no room waits for the next advance; another refusal is that of the game's call.
void SpawnableHost::fireWarmupSignals() {
  auto &signals = impl_->warmupSignals;
  auto done = std::size_t{};
  for (; done < signals.size(); ++done) {
    const auto &signal = signals[done];
    if (fireGameSignalImpl(signal.name, signal.width ? signal.values.data() : nullptr, signal.width, signal.port) == Result::QueueRejected) break;
  }
  signals.erase(signals.begin(), signals.begin() + static_cast<std::ptrdiff_t>(done));
}

auto SpawnableHost::Impl::warmupTicks() const noexcept -> std::uint64_t {
  return ticks::ticksFromSeconds(packageData.warmupTime);
}

void SpawnableHost::Impl::readWarmupWork() {
  const auto read = [this](const std::vector<std::uint8_t> &gpu, const std::vector<std::uint8_t> &render) {
    auto payload = gpu_payload::ScopePayload{};
    if (gpu.empty() || gpu_payload::readGpuPayload({gpu.data(), gpu.size(), render.data(), render.size()}, payload) != Result::Ok) return;
    for (const auto &program : payload.programs) warmupStepWork += program.capacity + kLbWarmupProgramWork;
  };
  read(packageData.rootGpuBlock, packageData.rootRenderConfiguration);
  for (const auto &entry : packageData.templates) read(entry.gpuBlock, entry.renderConfiguration);
}

// #419 (docs/design/time-determinism.md, "Warm-up"): the first advance starts the effect as always, then runs the
// warm-up in steps like those of play, so at the engine's time t the effect is where it is at t + warm-up without one.
// The owner, the game's values and the quality are those of the start, the time scale is 1 and nothing is sent out.
// #630: one advance takes so many steps as warmupWorkPerAdvance allows, and the next goes on where it stopped. An Advance By
// (allSteps) is the game's own time, so it takes all that is left and then its seconds.
auto SpawnableHost::warmUp(double at, double delta, bool effectWorld, bool allSteps) -> Result {
  auto &host = *impl_;
  struct Quiet final {
    Impl &host;
    explicit Quiet(Impl &value) : host(value) { set(true); }
    ~Quiet() { set(false); }
    void set(bool value) noexcept {
      host.warmingUp = value;
      if (host.gameIo) host.gameIo->setSilent(value);
    }
  };
  struct Plain final {
    Impl &host;
    double scale;
    bool frozen;
    explicit Plain(Impl &value) : host(value), scale(value.timeScale), frozen(value.gameFrozen) {
      host.timeScale = 1;
      host.gameFrozen = false;
    }
    ~Plain() { host.timeScale = scale; host.gameFrozen = frozen; }
  };
  auto result = Result::Ok;
  const auto goesOn = std::exchange(host.warmupGoesOn, false);
  const auto clockNow = [&host]() noexcept { return host.packageData.fixedStepRate ? host.fixedInputTicks : host.realTicks; };
  auto asked = std::uint64_t{};
  if (goesOn) {
    const auto wanted = std::isfinite(at) && at >= 0 ? ticks::ticksFromSeconds(at) : std::uint64_t{};
    if (!std::isfinite(at) || !std::isfinite(delta) || delta < 0 || wanted < clockNow()) {
      host.warmupGoesOn = true;
      return Result::InvalidArgument;
    }
    asked = wanted - clockNow();
  }
  const auto owner = host.ownerMatrix;
  const auto useOwner = [&host](const std::array<double, 16> &matrix) {
    if (host.ownerMatrix == matrix) return;
    host.ownerMatrix = matrix;
    if (host.gameIo) (void)host.gameIo->setOwnerMatrix(matrix.data(), 16);
  };
  {
    const auto quiet = Quiet{host};
    if (goesOn) {
      host.gpuBirthRows.clear();
      host.clearFixedSteps();
      useOwner(host.warmOwner);
    } else {
      host.warmOwner = owner;
      result = advanceFrameImpl(at, delta, effectWorld, allSteps);
      // #562: GPU programs run these steps one after the other when the engine gets to them, from the start of the effect on.
      host.warmSteps = true;
      if (host.packageData.fixedStepRate == 0) host.recordGpuBirths(0);
      host.recordStepFields(host.fixedStepsLast);
      host.recordFixedStep(0);
    }
    const auto plain = Plain{host};
    const auto rate = host.packageData.fixedStepRate ? host.packageData.fixedStepRate : host.packageData.warmupRate;
    const auto step = ticks::kLbTicksPerSecond / rate;
    // Work that waits (QueueRejected) goes on at the same time, as when an engine calls again.
    constexpr auto kLbRetries = 64;
    const auto limit = host.options.warmupWorkPerAdvance;
    auto stepsLeft = allSteps || limit == 0 || host.warmupStepWork == 0 ? std::numeric_limits<std::uint64_t>::max() :
        std::max<std::uint64_t>(1, limit / host.warmupStepWork);
    while (result == Result::Ok && host.warmupLeft() && !host.rootScope.finished && !host.rootScope.stopped &&
           !host.rootScope.forced) {
      if (stepsLeft-- == 0) {
        host.warmupGoesOn = true;
        break;
      }
      const auto ticks = std::min<std::uint64_t>(step, host.warmupTicks() - host.warmedTicks);
      const auto next = ticks::secondsFromTicks(clockNow() + ticks), seconds = ticks::secondsFromTicks(ticks);
      host.warmedTicks += ticks;
      result = Result::QueueRejected;
      for (auto attempt = 0; result == Result::QueueRejected && attempt < kLbRetries; ++attempt)
        result = advanceFrameImpl(next, seconds, effectWorld, true);
      if (host.packageData.fixedStepRate == 0 && result == Result::Ok) {
        host.recordGpuBirths(host.fixedStepsLast);
        host.recordStepFields(host.fixedStepsLast);
        host.recordFixedStep(seconds);
      }
    }
  }
  if (goesOn) useOwner(owner);
  // The engines do not draw it before it is warm, nor in the frame in which it still stands where its owner was at the start.
  host.warmupHides = host.warmupGoesOn || host.warmOwner != host.ownerMatrix;
  if (!allSteps) host.heldTicks += asked;
  if (host.warmupGoesOn) return result;
  host.warmWind = effectWorld && host.selfLinger && host.selfLinger->size() != 0;
  if (result == Result::Ok && host.gameIo && !host.rootScope.finished && !host.rootScope.forced) result = host.gameIo->publishProperties();
  if (result == Result::Ok && !host.warmupSignals.empty()) fireWarmupSignals();
  if (result == Result::Ok) host.noteStillOwner(); // its way meanwhile is none of the effect's
  if (result != Result::Ok || !allSteps || asked == 0) return result;
  host.warmupHides = false;
  host.keepSteps = true; // the GPU runs them after those of the warm-up
  const auto seconds = ticks::secondsFromTicks(asked);
  result = advanceFrameImpl(ticks::secondsFromTicks(clockNow() + asked), seconds, effectWorld, true);
  host.keepSteps = false;
  if (host.packageData.fixedStepRate == 0 && result == Result::Ok) {
    host.recordGpuBirths(host.fixedStepsLast);
    host.recordStepFields(host.fixedStepsLast);
    host.recordFixedStep(seconds);
  }
  return result;
}

auto SpawnableHost::advanceFrameImpl(double at, double delta, bool effectWorld, bool allSteps) -> Result {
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
  if (!impl_->boneSlots.empty() && impl_->failure == Result::Ok && !impl_->operationActive && std::isfinite(at) && at >= 0) { // #165
    const auto before = impl_->packageData.fixedStepRate != 0 ? impl_->fixedInputTicks : impl_->realTicks;
    const auto now = ticks::ticksFromSeconds(at);
    const auto seconds = now > before ? ticks::secondsFromTicks(now - before) * impl_->timeScale : 0.0;
    if (const auto moved = moveBonePoints(seconds); moved != Result::Ok) return moved;
  }
  const auto fixed = impl_->packageData.fixedStepRate != 0;
  if (!impl_->warmingUp && !impl_->keepSteps) {
    impl_->gpuBirthRows.clear(); // #437
    impl_->clearFixedSteps();
    impl_->warmSteps = false;
  }
  const auto noTime = impl_->started && !impl_->pendingPump && std::isfinite(at) && at >= 0 &&
      ticks::ticksFromSeconds(at) == (fixed ? impl_->fixedInputTicks : impl_->realTicks);
  const auto still = impl_->timeScale == 0 || noTime;
  if (std::exchange(impl_->resumed, false) || still) impl_->noteStillOwner();
  if (impl_->ownerJumped) impl_->wayShare = 0;
  if (impl_->pauses) impl_->beginPictures(); // #515
  const auto result = [&] {
    auto ownerWay = Impl::OwnerWay{*impl_};
    return fixed ? advanceFixedImpl(at, delta, effectWorld, allSteps) : advanceStepImpl(at, delta, effectWorld);
  }();
  if (impl_->pauses) impl_->endPictures();
  impl_->endCpuGroupFrame();
  if (!fixed && result == Result::Ok && !impl_->warmingUp && !impl_->keepSteps) impl_->recordGpuBirths(0);
  // A jump of the owner counts for the steps of one advance; without a step it waits for the next.
  if (result == Result::Ok && !still && (!fixed || impl_->fixedStepsLast != 0)) {
    impl_->gpuRested = impl_->gpuRested || impl_->wayShare == 0;
    impl_->ownerJumped = false;
    impl_->wayShare = 1;
  }
  return result;
}

// #147 (docs/design/time-determinism.md, "Fixed step"): the engine's time feeds an accumulator; the simulation runs
// whole steps of 1/rate s of effect time on its own clock (each step is an ordinary advance with that delta), so the
// same total time gives the same steps at any frame rate. More than fixedStepMaxSteps steps in one advance: the rest
// of that time is dropped (counted in fixedStepInfo). The first advance starts the effect at the engine's time with
// a zero delta, the same at every frame rate. allSteps (#290): the game gave the time by hand, nothing is dropped.
auto SpawnableHost::advanceFixedImpl(double at, double delta, bool effectWorld, bool allSteps) -> Result {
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
      host.clearFixedSteps();
      host.recordGpuBirths(0); // #624: this start is the first step of the emitters on the GPU too, so the next one spreads as on the CPU
      host.stepOwnerMatrix = host.ownerMatrix; // #283
      host.updateOwnerCorrection();
    }
    return result;
  }
  const auto waited = host.fixedPendingTicks;
  const auto scaledTicks = host.takeEffectTicks(inputTicks - host.fixedInputTicks);
  host.fixedInputTicks = inputTicks;
  host.fixedInputDelta = delta;
  host.fixedPendingTicks += scaledTicks;
  const auto frameTicks = host.fixedPendingTicks; // from the last step to this frame
  auto steps = host.fixedPendingTicks / stepTicks;
  const auto wayTicks = steps * stepTicks;
  const auto maxSteps = static_cast<std::uint64_t>(host.packageData.fixedStepMaxSteps);
  if (steps > maxSteps && !allSteps) {
    const auto dropped = (steps - maxSteps) * stepTicks;
    host.fixedPendingTicks -= dropped;
    host.fixedDroppedTicks += dropped;
    steps = maxSteps; // they share the whole way of the owner, so that births leave no gap
  }
  ScaleOne scale(host);
  // A step left work queued (QueueRejected): finish it at the same simulation time before stepping on.
  if (host.pendingPump) {
    if (host.ownerWay) host.ownerWay->beforeTime = 1, host.ownerWay->ownerTime = 2, host.ownerWay->endTime = 0; // where that step read the owner
    const auto result = advanceStepImpl(ticks::secondsFromTicks(host.realTicks), 0, effectWorld);
    if (result != Result::Ok) return result;
  }
  // #437, #632: every step reads the owner at its own time, on the line between the frames.
  const auto ahead = std::exchange(host.passedOwnerAhead, 0);
  if (host.ownerWay) {
    auto &way = *host.ownerWay;
    way.from = host.rootScope.age;
    way.to = host.rootScope.age + ticks::secondsFromTicks(steps * stepTicks);
    way.beginTime = static_cast<double>(ahead);
    way.beforeTime = static_cast<double>(waited);
    way.ownerTime = static_cast<double>(frameTicks);
    way.endTime = static_cast<double>(wayTicks);
  }
  for (auto step = std::uint64_t{}; step < steps; ++step) {
    // #250: what the particles draw before the last step is the "previous step" render readers mix from.
    if (step + 1 == steps && host.renderInterpolation) host.captureRenderPrevious();
    const auto covered = static_cast<double>(wayTicks) / static_cast<double>(steps) - (step == 0 ? static_cast<double>(ahead) : 0);
    host.wayShare = host.ownerJumped || !(covered > 0) ? 0 : static_cast<double>(stepTicks) / covered;
    const auto result = advanceStepImpl(ticks::secondsFromTicks(host.realTicks + stepTicks), stepSeconds, effectWorld);
    if (result == Result::Ok || result == Result::QueueRejected) {
      host.fixedPendingTicks -= stepTicks; // the step's clock moved; queued work finishes on the next advance
      host.recordGpuBirths(host.fixedStepsLast);
      if (step + 1 != steps || host.warmingUp || host.keepSteps) host.recordStepFields(host.fixedStepsLast);
      host.recordFixedStep(stepSeconds);
      host.stepOwnerMatrix = host.ownerMatrix; // #283: the owner this step read
    }
    if (result != Result::Ok) {
      host.updateOwnerCorrection();
      return result;
    }
  }
  if (steps == 0 || host.ownerJumped) host.passedOwnerAhead = host.ownerJumped ? host.fixedPendingTicks : ahead;
  host.updateOwnerCorrection();
  return Result::Ok;
}

auto SpawnableHost::captureAlone(double delta) noexcept -> Result {
  auto &host = *impl_;
  const auto costScope = cost_timing::Scope{cost_timing::Section::FieldTopology}; // #271
  const auto costPart = cost_timing::PartScope{cost_timing::Part::WorldFields}; // #298
  try {
    if (!host.selfFieldFrame) host.selfFieldFrame = std::make_unique<world_field::Frame>();
    if (!host.selfLinger) host.selfLinger = std::make_unique<world_field::LingerGrid>(1.0);
    if (!host.started) host.selfLinger->clear(); // a fresh start forgets the air
    host.selfFieldFrame->clear();
    // A host alone is its own World Field: F = O, so nothing moves.
    host.selfFieldFrame->setOrigin(host.origin);
    captureWorldFields(*host.selfFieldFrame, false, true);
    host.selfFieldFrame->settle(host.selfLinger.get(), std::isfinite(delta) && delta > 0 ? delta : 0.0);
    bindWorldFields(host.selfFieldFrame.get());
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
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
  const auto operation = GraphOperation{host};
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
    ~SelfFields() {
      if (!owner) return;
      owner->impl_->startsAlone = nullptr;
      owner->bindWorldFields(nullptr);
    }
  } selfFields;
  // A warm-up runs before the world's time does, so there too the effect is alone with its own Fields (#419).
  if ((!effectWorld || host.quiet()) && usesWorldFields()) {
    selfFields.owner = this;
    if (!host.started) {
      host.startsAlone = this;
    } else if (const auto result = captureAlone(delta); result != Result::Ok) {
      return result;
    }
  }
  const auto previousRealElapsed = host.realElapsed;
  const auto realDelta = delta;
  // Earlier means an earlier tick: the stored clock is on the grid, so a summed host time may sit just below it.
  if (!std::isfinite(at) || at < 0 || ticks::ticksFromSeconds(at) < host.realTicks || !std::isfinite(delta) || delta < 0)
    return Result::InvalidArgument;
  // #144 stage 5: the absolute host time converts to ticks once; deltas are differences of converted times, so the
  // effect clock never drifts from the host clock however the frames are split. At scale 1 the effect clock moves by
  // exactly the real ticks; otherwise by the difference of the rounded totals (effectTicksFor).
  const auto realAtTicks = std::max(ticks::ticksFromSeconds(at), host.realTicks);
  const auto movedTicks = realAtTicks - host.realTicks;
  const auto effectMovedTicks = host.effectTicksFor(movedTicks); // counted below, once nothing refuses the step
  const auto effectAtTicks = host.effectTicks + effectMovedTicks;
  const auto realAt = ticks::secondsFromTicks(realAtTicks);
  const auto scaledAt = ticks::secondsFromTicks(effectAtTicks);
  // The delta the graphs read is what the effect clock moves by, unless the caller gave another one than its times say.
  const auto givenTicks = ticks::ticksFromSeconds(realDelta);
  const auto scaledDelta = ticks::secondsFromTicks(givenTicks == movedTicks ? effectMovedTicks
      : host.timeScale == 1 ? givenTicks : ticks::ticksFromSeconds(ticks::secondsFromTicks(givenTicks) * host.timeScale));
  if (!std::isfinite(scaledAt) || !std::isfinite(scaledDelta)) return Result::NonFinite;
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
  if (host.signalProperties()) host.releaseSignalProperties();
  try {
    host.realElapsed = realAt;
    host.effectElapsed = scaledAt;
    (void)host.takeEffectTicks(movedTicks);
    host.realTicks = realAtTicks;
    host.effectTicks = effectAtTicks;
    host.realFrameDelta = ticks::secondsFromTicks(givenTicks);
    delta = scaledDelta;
    host.frameDelta = delta;
    ++host.stepNumber;
    auto result = Result::Ok;
    if (host.pendingPump) {
      if (host.gameIo && !host.rootScope.forced) result = host.gameIo->continueSignals(host.options.instructionBudget);
      if (result == Result::Ok) {
        result = host.pump(host.rootScope.age);
      }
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
      if (result == Result::Ok && host.signalProperties()) {
        result = host.closeSignalStep();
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
    if (!host.rootScope.finished && at == host.rootScope.age && host.realElapsed != previousRealElapsed) {
      result = host.rootInstance->setTimeContext(at, delta, host.realTimeAt(at), host.realTimeAt(at), host.realFrameDelta);
      if (result == Result::Ok) result = host.rootInstance->refreshTimeContext();
      if (result != Result::Ok) return result;
      struct RealRefresh { double effect, delta, real, age, realDelta; };
      if (host.pauses) host.standStillInRealTime(host.realElapsed); // #515
      for (auto& state : host.templates) for (auto& instance : state->instances) {
        if (instance.frozen || host.isHeld(instance)) continue;
        const auto now = host.timesOf(instance, at);
        auto context = RealRefresh{now.effectTime, delta, now.realEffectTime, now.realInstanceAge, host.realFrameDelta};
        result = state->pool->withInstance(instance.id, [](void* pointer, Instance& value) noexcept -> Result {
          const auto& clock = *static_cast<RealRefresh*>(pointer);
          const auto status = value.setTimeContext(clock.effect, clock.delta, clock.real, clock.age, clock.realDelta);
          return status == Result::Ok ? value.refreshTimeContext() : status;
        }, &context);
        if (result != Result::Ok) return result;
      }
    }
    if (host.ownerWay && host.packageData.fixedStepRate == 0) {
      host.ownerWay->from = host.rootScope.age;
      host.ownerWay->to = at;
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
  if (impl_->operationActive) {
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
  // #394: every engine gives the quality before every step, and it seldom changes: then no instance is visited. An instance
  // made since then started with impl_->quality. A finishing effect gives its progress on this way in every frame.
  if (impl_->qualityPublished && !next.finish.requested && next.availability == impl_->quality.availability && next.tier == impl_->quality.tier &&
      next.source == impl_->quality.source) {
    impl_->quality.frameSerial = next.frameSerial;
    return Result::Ok;
  }
  impl_->qualityPublished = false; // until every instance has it
  if (impl_->pauses) impl_->pauses->noteChanges(); // #515: a Render Graph reads it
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
  impl_->qualityPublished = true;
  return Result::Ok;
}

} // namespace liberafx
