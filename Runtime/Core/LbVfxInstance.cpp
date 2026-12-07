#include "LbVfxRuntimeValueInternal.h"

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
  if (dispatching_ || debugging_.beforeNode != nullptr) {
    return Result::Busy;
  }
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  auto profileScope = ProfileScope(profiling_, ProfileEvent::Initialize);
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
  if (defaults != nullptr) {
    for (auto index = std::uint32_t{0}; index < program.nodeCount_; ++index) {
      auto current = instruction(program.bytes_, program.version_, index);
      if (program.version_ == 1) {
        defaults[index * 2] = readDouble(current + 28);
        defaults[index * 2 + 1] = readDouble(current + 36);
      } else if (program.version_ == 2 || current[16] <= 39 ||
                 current[16] == curveOpcode ||
                 (current[16] >= int32Opcode &&
                  current[16] <= int32ToFloatOpcode)) {
        for (auto lane = 0u; lane < 8; ++lane) {
          defaults[index * (program.version_ >= 3 ? 16 : 8) + lane] =
              readDouble(current +
                         (lane < 4 ? 32 + lane * 8 : 64 + (lane - 4) * 8));
        }
      } else if (current[16] == enumValueOpcode ||
                 current[16] == enumSelectOpcode) {
        for (auto lane = 0u; lane < 4; ++lane) {
          defaults[index * 16 + lane] = readDouble(current + 32 + lane * 8);
          defaults[index * 16 + 4 + lane] = readDouble(current + 64 + lane * 8);
        }
      } else {
        for (auto input = 0u; input < customMaxPorts; ++input) {
          for (auto lane = 0u; lane < 4; ++lane) {
            defaults[index * 16 + input * 4 + lane] =
                readDouble(current + 80 + input * 32 + lane * 8);
          }
        }
      }
    }
  }
  cleanupStates();
  program_ = &program;
  work_ = work;
  defaults_ = defaults;
  stateWork_ = work == nullptr
                   ? nullptr
                   : reinterpret_cast<double *>(
                         reinterpret_cast<std::uint8_t *>(work) +
                         std::size_t{program.nodeCount_} *
                             (program.version_ == 1 ? sizeof(double)
                                                    : 4 * sizeof(double)));
  if (program.version_ >= 3 && program.stateBytes_ != 0) {
    std::memset(stateWork_, 0, program.stateBytes_);
  }
  initializedStateCount_ = 0;
  updateSerial_ = 0;
  evaluationSerial_ = 0;
  pendingEvaluationSerial_ = 0;
  if (program.version_ >= 3 && program.bindings_ != nullptr) {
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
          stateWork_ = nullptr;
          result_ = Result::NotReady;
          phase_.store(Phase::Idle, std::memory_order_release);
          return status;
        }
      }
      initializedStateCount_ = index + 1;
    }
  }
  generation_ = nextInstanceGeneration.fetch_add(1, std::memory_order_relaxed);
  curveOverrides_ = nullptr;
  curveOverrideCount_ = 0;
  deferredSignals_ = nullptr;
  deferredCapacity_ = 0;
  deferredCount_ = 0;
  logicalQueueHead_ = 0;
  logicalQueueCount_ = 0;
  generatedQueueSeeded_ = false;
  generatedSignalsPending_ = false;
  forceRequestsEnabled_ = false;
  forceScope_ = 0;
  currentPhase_ = pendingPhase_ = 0;
  phaseStartTime_ = pendingPhaseTime_ = 0;
  quality_ = {};
  pendingTimeContext_ = false;
  evaluatedTimeContext_ = false;
  result_ = Result::NotReady;
  phase_.store(Phase::Idle, std::memory_order_release);
  return Result::Ok;
}

Instance::~Instance() { cleanupStates(); }

auto Instance::deinitialize() noexcept -> Result {
  if (dispatching_ || phase_.load(std::memory_order_acquire)==Phase::Running) return Result::Busy;
  cleanupStates();
  program_=nullptr; work_=defaults_=stateWork_=nullptr; generation_=0;
  initializedStateCount_=0;
  signalObserver_=nullptr; signalObserverContext_=nullptr;
  curveOverrides_=nullptr; curveOverrideCount_=0;
  deferredSignals_=nullptr; deferredCapacity_=deferredCount_=0;
  logicalQueueHead_=logicalQueueCount_=0;
  generatedQueueSeeded_=generatedSignalsPending_=false;
  forceRequestsEnabled_=false; forceScope_=0;
  profiling_={}; debugging_={}; result_=Result::NotReady;
  phase_.store(Phase::Idle,std::memory_order_release);
  return Result::Ok;
}

auto Instance::findCurve(const Program &program, const std::uint8_t nodeId[16],
                         std::uint32_t &outIndex) noexcept -> Result {
  if (!program.bytes_ || !nodeId) {
    return Result::InvalidArgument;
  }
  for (auto index = std::uint32_t{}; index < program.nodeCount_; ++index) {
    auto node = instruction(program.bytes_, program.version_, index);
    if (std::memcmp(node, nodeId, 16) == 0) {
      if (node[16] != curveOpcode) {
        return Result::InvalidValueType;
      }
      outIndex = index;
      return Result::Ok;
    }
  }
  return Result::NodeNotFound;
}

auto Instance::validateCurveKeys(const CurveKey *keys, std::size_t count) noexcept -> Result {
  if (count > maxCurveKeysPerInstruction || (count != 0 && !keys)) {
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
    if (item.nodeIndex >= program_->nodeCount_ || item.count > maxCurveKeysPerInstruction ||
        (item.count != 0 && !item.keys) ||
        instruction(program_->bytes_, program_->version_, item.nodeIndex)[16] != curveOpcode) {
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
  curveOverrides_ = overrides;
  curveOverrideCount_ = count;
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
  profiling_ = profiling;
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
  debugging_ = hooks;
  return Result::Ok;
}

auto Instance::beforeDebugNode(std::uint32_t index) noexcept -> Result {
  if (debugging_.beforeNode == nullptr) {
    return Result::Ok;
  }
  auto current = instruction(program_->bytes_, program_->version_, index);
  auto opcode = current[16];
  auto values = std::array<DebugInputValue, 2>{};
  auto count =
      opcode == 2 || opcode == curveOpcode || opcode == branchTimeOpcode ||
              opcode == currentPhaseOpcode || opcode == phaseTimeOpcode
          ? std::size_t{}
      : ((opcode >= 3 && opcode <= 6) || (opcode >= 11 && opcode <= 22) ||
         (opcode >= int32AddOpcode && opcode <= int32DivideOpcode))
          ? std::size_t{2}
          : std::size_t{1};
  for (auto slot = std::size_t{}; slot < count; ++slot) {
    auto &value = values[slot];
    value.slot = static_cast<std::uint8_t>(slot);
    value.kind = DebugValueKind::Numeric;
    if (program_->version_ == 1) {
      auto source = read32(current + 20 + slot * 4);
      value.width = 1;
      value.connected = source != noInput;
      if (value.connected) {
        std::memcpy(value.sourceNodeId,
                    instruction(program_->bytes_, 1, source), 16);
      }
      value.components[0] = value.connected ? work_[source]
                            : defaults_ != nullptr
                                ? defaults_[index * 2 + slot]
                                : readDouble(current + 28 + slot * 8);
      continue;
    }
    auto source = read32(current + 24 + slot * 4);
    value.connected = source != noInput;
    if (value.connected) {
      std::memcpy(value.sourceNodeId,
                  instruction(program_->bytes_, program_->version_, source),
                  16);
    }
    value.width = current[17];
    if (opcode == enumValueOpcode) {
      value.kind = DebugValueKind::Int32;
    }
    if (opcode >= 23 && opcode <= 25) {
      value.width = 1;
    }
    if (opcode >= 29 && opcode <= 34) {
      value.width = opcode <= 30 ? 2 : opcode <= 32 ? 3 : 4;
    }
    if (opcode >= 35 && opcode <= 39) {
      value.width = 4;
    }
    if (value.width == 4 &&
        (opcode == 10 || opcode == 38 || (current[20] & (2u << slot)) != 0)) {
      value.kind = DebugValueKind::Color;
    }
    if (program_->version_ >= 10) {
      auto type =
          valueTypeRecord(program_->bytes_, program_->valueTypeMetadataOffset_,
                          index)[2 + slot];
      value.width = valueTypeWidth(type);
      value.kind = type == valueTypeInt32 || type == valueTypeEnum
                       ? DebugValueKind::Int32
                   : type == valueTypeColor ? DebugValueKind::Color
                                            : DebugValueKind::Numeric;
    }
    for (auto lane = 0u; lane < value.width; ++lane) {
      value.components[lane] =
          value.connected ? work_[source * 4 + current[21 + slot] + lane]
          : defaults_ != nullptr
              ? defaults_[index * (program_->version_ >= 3 ? 16 : 8) +
                          slot * 4 + lane]
              : readDouble(current + 32 + slot * 32 + lane * 8);
    }
  }
  return debugging_.beforeNode(debugging_.context,
                               {current, values.data(), count, time_});
}

#include "ExecutionDebugCapture.inl"

void Instance::cleanupStates() noexcept {
  if (program_ == nullptr || program_->version_ < 3 || work_ == nullptr) {
    return;
  }
  auto profileScope = ProfileScope(profiling_, ProfileEvent::Cleanup);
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
  if (program_->version_ == 1) return evaluate(false);
  auto dirty = std::array<bool, maxNodes>{};
  for (auto index = 0u; index < program_->nodeCount_; ++index) {
    const auto current = instruction(program_->bytes_, program_->version_, index);
    const auto opcode = current[16];
    dirty[index] = (opcode >= 1 && opcode <= 39) || opcode == curveOpcode ||
        (opcode == customParameterOpcode && isLatePureBuiltin(program_->bindings_[index].descriptor));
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
  if (program_->version_ >= 9 && generatedSignalsPending_) {
    return Result::Busy;
  }
  auto profileScope = ProfileScope(profiling_, ProfileEvent::Schedule);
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

auto Instance::enableForceRequests() noexcept -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_) {
    return Result::NotReady;
  }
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
