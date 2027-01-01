#include "LbVfxProgramInputsInternal.h"
#include "LbVfxRuntimeValueInternal.h"
#include "LbValueRules.h"

#include <new>
#include <vector>

namespace liberafx {
using namespace vfx_runtime_detail;

auto Instance::initialize(const Program &program, double *work,
                          std::size_t workCount) noexcept -> Result {
  return initialize(program, work, workCount, nullptr, 0);
}

auto Instance::initialize(const Program &program, double *work,
                          std::size_t workCount, double *defaults,
                          std::size_t defaultsCount) noexcept -> Result {
  if (dispatching_ || extras().debugging.beforeNode != nullptr) {
    return Result::Busy;
  }
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  auto profileScope = ProfileScope(extras().profiling, ProfileEvent::Initialize);
  auto workBytes = program.workBytes();
  auto workRequiredCount =
      workBytes / sizeof(double) + (workBytes % sizeof(double) == 0 ? 0 : 1);
  auto defaultsRequiredCount = program.parameterValueCount();
  if (program.bytes_ == nullptr || (workRequiredCount > 0 && work == nullptr)) {
    return Result::InvalidArgument;
  }
  if (workCount < workRequiredCount ||
      (defaults != nullptr && defaultsCount < defaultsRequiredCount)) {
    return Result::InsufficientWork;
  }
  if (defaults == nullptr && defaultsCount != 0) {
    return Result::InvalidArgument;
  }
  if (workRequiredCount != 0 && !isAligned(work, program.workAlignment())) {
    return Result::InvalidArgument;
  }
  if (defaults != nullptr &&
      !isAligned(defaults, program.defaultsAlignment())) {
    return Result::InvalidArgument;
  }
  if (defaults != nullptr &&
      rangesOverlap(work, workRequiredCount * sizeof(double), defaults,
                    defaultsRequiredCount * sizeof(double))) {
    return Result::InvalidArgument;
  }
  if (defaults != nullptr && program.constantWords_ != 0) {
    std::memcpy(defaults, program.bytes_ + program.constantsOffset_,
                std::size_t{program.constantWords_} * sizeof(float));
  }
  cleanupStates();
  if (extras_ != nullptr) {
    extras_->constants.reset();
    extras_->curveOverrides = nullptr;
    extras_->curveOverrideCount = 0;
  }
  program_ = &program;
  valueNotes_ = program.valueNotes_;
  work_ = work;
  defaults_ = defaults;
  if (work != nullptr && program.workBytes_ != 0) {
    std::memset(work, 0, program.workBytes_);
  }
  if (program.constantsInWork_ && defaults == nullptr) {
    std::memcpy(reinterpret_cast<std::uint8_t *>(work) + program.constantCopyOffset_, program.bytes_ + program.constantsOffset_,
                std::size_t{program.constantWords_} * sizeof(float));
  }
  if (const auto *own = program.ownInputs_.get(); own != nullptr) {
    for (const auto &run : own->runs) {
      std::memcpy(values() + run.value, program.sharedConstants() + run.at, std::size_t{run.words} * sizeof(float));
    }
  }
  constantsChanged_ = true;
  wrongValues_ = forSelect_ = false;
  selectNote_ = nullptr;
  initializedStateCount_ = 0;
  updateSerial_ = 0;
  evaluationSerial_ = 0;
  pendingEvaluationSerial_ = 0;
  if (program.bindings_ != nullptr) {
    for (auto index = std::size_t{0}; index < program.nodeCount_; ++index) {
      auto descriptor = program.bindings_[index].descriptor;
      if (descriptor == nullptr) {
        continue;
      }
      auto state = reinterpret_cast<std::uint8_t *>(work) +
                   stateOffset(program.bindings_, index);
      if (descriptor->initialize != nullptr) {
        auto status = descriptor->initialize(state, descriptor->stateBytes,
                                             descriptor->context);
        if (status != Result::Ok) {
          if (descriptor->cleanup != nullptr) {
            descriptor->cleanup(state, descriptor->stateBytes,
                                descriptor->context);
          }
          cleanupStates();
          program_ = nullptr;
          work_ = nullptr;
          defaults_ = nullptr;
          result_ = Result::NotReady;
          phase_.store(Phase::Idle, std::memory_order_release);
          return status;
        }
      }
      initializedStateCount_ = index + 1;
    }
  }
  generation_ = nextInstanceGeneration.fetch_add(1, std::memory_order_relaxed);
  setDeferredCount(0);
  deferredPending_ = nullptr;
  deferredSignals_ = nullptr;
  deferredCapacity_ = 0;
  deferredStore_ = nullptr;
  logicalQueueHead_ = 0;
  logicalQueueCount_ = 0;
  generatedQueueSeeded_ = false;
  generatedSignalsPending_ = false;
  setForceScope(0);
  forceRequestsEnabled_ = false;
  forcePending_ = nullptr;
  currentPhase_ = pendingPhase_ = 0;
  phaseStartTime_ = pendingPhaseTime_ = 0;
  ownerPhase_ = nullptr;
  quality_ = {};
  pendingTimeContext_ = false;
  evaluatedTimeContext_ = false;
  result_ = Result::NotReady;
  failedResult_ = Result::Ok;
  failedNode_ = kLbNoFailedNode;
  phase_.store(Phase::Idle, std::memory_order_release);
  return Result::Ok;
}

Instance::~Instance() { cleanupStates(); }

auto Instance::extras() const noexcept -> const Extras & {
  static const auto none = Extras{};
  return extras_ != nullptr ? *extras_ : none;
}

auto Instance::makeExtras() noexcept -> Extras * {
  if (extras_ == nullptr) {
    extras_.reset(new (std::nothrow) Extras{});
  }
  return extras_.get();
}

auto Instance::deinitialize() noexcept -> Result {
  if (dispatching_ || phase_.load(std::memory_order_acquire)==Phase::Running) return Result::Busy;
  cleanupStates();
  program_=nullptr; work_=defaults_=nullptr; generation_=0;
  initializedStateCount_=0;
  signalObserver_=nullptr; signalObserverContext_=nullptr;
  pointSetCounts_=nullptr; pointSetEventTotals_=nullptr; pointSetCountSize_=pointSetEventTotalSize_=0; pointSets_=nullptr;
  setDeferredCount(0); deferredPending_=nullptr; deferredSignals_=nullptr; deferredCapacity_=0; deferredStore_=nullptr;
  logicalQueueHead_=logicalQueueCount_=0;
  generatedQueueSeeded_=generatedSignalsPending_=false;
  setForceScope(0); forceRequestsEnabled_=false; forcePending_=nullptr;
  extras_.reset(); result_=Result::NotReady;
  failedResult_=Result::Ok; failedNode_=kLbNoFailedNode;
  phase_.store(Phase::Idle,std::memory_order_release);
  return Result::Ok;
}

auto Instance::findCurve(const Program &program, const std::uint8_t nodeId[16],
                         std::uint32_t &outIndex) noexcept -> Result {
  if (!program.bytes_ || !nodeId) {
    return Result::InvalidArgument;
  }
  for (auto index = std::uint32_t{}; index < program.nodeCount_; ++index) {
    auto node = program.bytes_ + program.nodeIdsOffset_ + std::size_t{index} * 16;
    if (std::memcmp(node, nodeId, 16) == 0) {
      if (readNode(program.bytes_, program.nodeMapOffset_, index).kind != NodeKind::Curve) {
        return Result::InvalidValueType;
      }
      outIndex = index;
      return Result::Ok;
    }
  }
  return Result::NodeNotFound;
}

auto Instance::validateCurveKeys(const CurveKey *keys, std::size_t count) noexcept -> Result {
  if (count > kLbMaxCurveKeysPerInstruction || (count != 0 && !keys)) {
    return Result::InvalidArgument;
  }
  auto previousTime = -std::numeric_limits<double>::infinity();
  for (auto index = std::size_t{}; index < count; ++index) {
    const auto &key = keys[index];
    if (!std::isfinite(key.time) || std::abs(key.time) > 1000000 || key.time <= previousTime ||
        !std::isfinite(key.value) || std::abs(key.value) > 1000000 ||
        !std::isfinite(key.inSlope) || std::abs(key.inSlope) > 1000000 ||
        !std::isfinite(key.outSlope) || std::abs(key.outSlope) > 1000000 ||
        key.interpolation > 2) {
      return Result::InvalidArgument;
    }
    previousTime = key.time;
  }
  return Result::Ok;
}

auto Instance::setCurveOverrides(const CurveOverrideView *overrides,
                                 std::size_t count) noexcept -> Result {
  if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_ || (count != 0 && !overrides)) {
    return Result::InvalidArgument;
  }
  for (auto index = std::size_t{}; index < count; ++index) {
    const auto &item = overrides[index];
    if (item.nodeIndex >= program_->nodeCount_ || item.count > kLbMaxCurveKeysPerInstruction ||
        (item.count != 0 && !item.keys) ||
        readNode(program_->bytes_, program_->nodeMapOffset_, item.nodeIndex).kind != NodeKind::Curve) {
      return Result::InvalidArgument;
    }
    for (auto previous = std::size_t{}; previous < index; ++previous) {
      if (overrides[previous].nodeIndex == item.nodeIndex) {
        return Result::InvalidArgument;
      }
    }
    auto validation = validateCurveKeys(item.keys, item.count);
    if (validation != Result::Ok) {
      return validation;
    }
  }
  if (auto *extra = count != 0 ? makeExtras() : extras_.get(); extra != nullptr) {
    extra->curveOverrides = overrides;
    extra->curveOverrideCount = count;
  } else if (count != 0) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

auto Instance::setProfiling(const ProfilingHooks &profiling) noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!profiling.valid()) {
    return Result::InvalidArgument;
  }
  if (auto *extra = profiling.begin != nullptr ? makeExtras() : extras_.get(); extra != nullptr) {
    extra->profiling = profiling;
  } else if (profiling.begin != nullptr) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

auto Instance::setDebugHooks(const ExecutionDebugHooks &hooks) noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (hooks.beforeNode != nullptr && program_ == nullptr) {
    return Result::NotReady;
  }
  if (auto *extra = hooks.beforeNode != nullptr ? makeExtras() : extras_.get(); extra != nullptr) {
    extra->debugging = hooks;
  } else if (hooks.beforeNode != nullptr) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

#include "ExecutionDebugCapture.inl"
#include "CustomNodeCalls.inl"

void Instance::cleanupStates() noexcept {
  if (program_ == nullptr || work_ == nullptr) {
    return;
  }
  auto profileScope = ProfileScope(extras().profiling, ProfileEvent::Cleanup);
  for (auto index = initializedStateCount_; index > 0; --index) {
    auto nodeIndex = index - 1;
    auto descriptor = program_->bindings_[nodeIndex].descriptor;
    if (descriptor == nullptr || descriptor->cleanup == nullptr) {
      continue;
    }
    auto state = reinterpret_cast<std::uint8_t *>(work_) +
                 stateOffset(program_->bindings_, nodeIndex);
    descriptor->cleanup(state, descriptor->stateBytes, descriptor->context);
  }
  initializedStateCount_ = 0;
}

void Instance::setPointSetCounts(const std::uint32_t *counts, std::uint32_t size, const double *eventTotals) noexcept {
  pointSetCountSize_ = counts ? (size < kMaxPointSetCounts ? size : kMaxPointSetCounts) : 0;
  pointSetCounts_ = pointSetCountSize_ ? counts : nullptr;
  pointSetEventTotalSize_ = eventTotals ? pointSetCountSize_ / 2 : 0;
  pointSetEventTotals_ = pointSetEventTotalSize_ ? eventTotals : nullptr;
}

auto Instance::setHostQuality(const HostQualitySnapshot &snapshot) noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running ||
      generatedSignalsPending_ || logicalQueueCount_ != 0) {
    return Result::Busy;
  }
  if (!program_) {
    return Result::InvalidArgument;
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
  quality_ = snapshot;
  return Result::Ok;
}

auto Instance::setTimeContext(double effectTime, double frameDelta) noexcept
    -> Result {
  return setTimeContext(effectTime, frameDelta, effectTime, effectTime, frameDelta);
}
auto Instance::setTimeContext(double effectTime, double frameDelta, double realEffectTime,
    double realInstanceAge, double realFrameDelta) noexcept -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_ || !std::isfinite(effectTime) || !std::isfinite(frameDelta) ||
      effectTime < 0 || frameDelta < 0 || !std::isfinite(realEffectTime) || !std::isfinite(realInstanceAge) ||
      !std::isfinite(realFrameDelta) || realEffectTime < 0 || realInstanceAge < 0 || realFrameDelta < 0) {
    return Result::InvalidArgument;
  }
  pendingEffectTime_ = effectTime;
  pendingFrameDelta_ = frameDelta;
  pendingRealEffectTime_ = realEffectTime;
  pendingRealInstanceAge_ = realInstanceAge;
  pendingRealFrameDelta_ = realFrameDelta;
  pendingTimeContext_ = true;
  return Result::Ok;
}

auto Instance::refreshTimeContext() noexcept -> Result {
  if (dispatching_ || phase_.load(std::memory_order_acquire) == Phase::Running) return Result::Busy;
  if (!program_ || !pendingTimeContext_) return Result::NotReady;
  effectTime_ = pendingEffectTime_; frameDelta_ = pendingFrameDelta_;
  realEffectTime_ = pendingRealEffectTime_; realInstanceAge_ = pendingRealInstanceAge_; realFrameDelta_ = pendingRealFrameDelta_;
  evaluatedTimeContext_ = true; pendingTimeContext_ = false;
  // Refresh only Core-owned pure values. Pausing must not execute stateful
  // parameter callbacks, integrate particles, or dispatch Signals again.
  std::array<bool, kLbMaxNodes> dirty; // #276: only [0, nodeCount_) is written and read; no 10,000-flag fill
  for (auto index = 0u; index < program_->nodeCount_; ++index) {
    dirty[index] = isPureNode(index);
  }
  return evaluate(true, dirty.data());
}

auto Instance::clearTimeContext() noexcept -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_) {
    return Result::InvalidArgument;
  }
  pendingTimeContext_ = false;
  return Result::Ok;
}

auto Instance::updateAsync(double time, Enqueue enqueue,
                           void *queueContext) noexcept -> Result {
  if (dispatching_) {
    return Result::Busy;
  }
  if (program_ == nullptr || enqueue == nullptr || !std::isfinite(time)) {
    return Result::InvalidArgument;
  }
  if (generatedSignalsPending_) {
    return Result::Busy;
  }
  auto profileScope = ProfileScope(extras().profiling, ProfileEvent::Schedule);
  auto phase = phase_.load(std::memory_order_acquire);
  for (;;) {
    if (phase == Phase::Running) {
      return Result::Busy;
    }
    if (phase_.compare_exchange_weak(phase, Phase::Running,
                                     std::memory_order_acq_rel)) {
      break;
    }
  }
  time_ = time;
  evaluatedTimeContext_ = pendingTimeContext_;
  effectTime_ = pendingEffectTime_;
  frameDelta_ = pendingFrameDelta_;
  realEffectTime_ = pendingRealEffectTime_;
  realInstanceAge_ = pendingRealInstanceAge_;
  realFrameDelta_ = pendingRealFrameDelta_;
  pendingTimeContext_ = false;
  if (!enqueue(queueContext, &Instance::run, this)) {
    pendingTimeContext_ = evaluatedTimeContext_;
    phase_.store(Phase::Idle, std::memory_order_release);
    return Result::QueueRejected;
  }
  return Result::Ok;
}

auto Instance::result() const noexcept -> Result {
  return phase_.load(std::memory_order_acquire) == Phase::Complete
             ? result_
             : Result::NotReady;
}

auto Instance::setSignalObserver(SignalObserver observer,
                                 void *context) noexcept -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (observer != nullptr && context == nullptr) {
    return Result::InvalidArgument;
  }
  signalObserver_ = observer;
  signalObserverContext_ = context;
  return Result::Ok;
}

void Instance::setForceScope(std::uint8_t scope) noexcept {
  if (forcePending_ && (forceScope_ != 0) != (scope != 0)) {
    if (scope != 0) forcePending_->fetch_add(1, std::memory_order_relaxed);
    else forcePending_->fetch_sub(1, std::memory_order_relaxed);
  }
  forceScope_ = scope;
}

auto Instance::enableForceRequests(std::atomic<std::uint32_t>* pending) noexcept -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_) {
    return Result::NotReady;
  }
  setForceScope(0);
  forcePending_ = pending;
  forceRequestsEnabled_ = true;
  return Result::Ok;
}

auto Instance::pendingForceRequest(std::uint8_t &scope) const noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  scope = forceScope_;
  return Result::Ok;
}

} // namespace liberafx
