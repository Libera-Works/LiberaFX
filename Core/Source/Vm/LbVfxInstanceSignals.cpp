#include "LbVfxRuntimeValueInternal.h"
#include "LbValueNoteTexts.h"
#include "../Host/LbTicks.h"
#include "../Host/LbPhaseTimers.h"

#include <algorithm>

namespace liberafx {
using namespace vfx_runtime_detail;
auto Instance::dispatchSignal(const std::uint8_t entryNodeId[16], double time,
                              std::size_t maxInstructions) noexcept -> Result {
  auto entry = SignalHandle{};
  auto status = bindSignal(entryNodeId, entry);
  if (status != Result::Ok) {
    return status;
  }
  return dispatchSignal(entry, time, maxInstructions);
}

auto Instance::dispatchSignal(const SignalHandle &entry, double time,
                              std::size_t maxInstructions) noexcept -> Result {
  return dispatchSignalInternal(entry, time, maxInstructions, -1);
}

void Instance::setDeferredCount(std::size_t count) noexcept {
  if (deferredPending_ && (deferredCount_ != 0) != (count != 0)) {
    if (count != 0) deferredPending_->fetch_add(1, std::memory_order_relaxed);
    else deferredPending_->fetch_sub(1, std::memory_order_relaxed);
  }
  deferredCount_ = count;
}

auto Instance::setDeferredSignalStorage(DeferredSignal *storage,
                                        std::size_t capacity,
                                        std::atomic<std::uint32_t> *pending) noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_ || (capacity != 0 && !storage) || (capacity == 0 && storage) ||
      capacity >
          std::numeric_limits<std::size_t>::max() / sizeof(DeferredSignal)) {
    return Result::InvalidArgument;
  }
  if (deferredCount_) {
    return Result::Busy;
  }
  deferredPending_ = pending; // the count is 0 here, so no pool counts this instance yet
  auto bytes = capacity * sizeof(DeferredSignal);
  if (capacity &&
      (!isAligned(storage, alignof(DeferredSignal)) ||
       rangesOverlap(storage, bytes, work_, program_->workBytes()) ||
       (defaults_ &&
        rangesOverlap(storage, bytes, defaults_,
                      program_->parameterValueCount() * sizeof(double))))) {
    return Result::InvalidArgument;
  }
  deferredSignals_ = storage;
  deferredCapacity_ = capacity;
  deferredStore_ = nullptr;
  return Result::Ok;
}

auto Instance::setDeferredSignalStorage(std::vector<DeferredSignal> &storage,
                                        std::atomic<std::uint32_t> *pending) noexcept -> Result {
  const auto result = setDeferredSignalStorage(storage.empty() ? nullptr : storage.data(), storage.size(), pending);
  if (result == Result::Ok) {
    deferredStore_ = &storage;
  }
  return result;
}

auto Instance::growDeferredSignals() noexcept -> Result {
  if (!deferredStore_) {
    return deferredSignals_ ? Result::QueueRejected : Result::NotReady;
  }
  try {
    deferredStore_->resize(std::max<std::size_t>(4, deferredCapacity_ * 2));
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  deferredSignals_ = deferredStore_->data();
  deferredCapacity_ = deferredStore_->size();
  return Result::Ok;
}

// When a waiting Signal is due; one whose branch stands still, never (the largest double).
auto Instance::deferredDue(const DeferredSignal &item) const noexcept -> double {
  if (!item.usesBranchTime) {
    return item.time;
  }
  if (!isBranchActive(item.branchGuardId)) {
    return std::numeric_limits<double>::max();
  }
  const auto clock = reinterpret_cast<const std::uint8_t *>(work_) +
                     program_->branchClockOffset_ +
                     std::size_t{item.branchGuardId} * 24;
  return ticks::add(time_, std::max(0.0, ticks::elapsedSeconds(item.time, readDouble(clock))));
}

auto Instance::nextDeferredSignal(double &time, bool &hasSignal, std::uint32_t *node) const noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_) {
    return Result::InvalidArgument;
  }
  hasSignal = false;
  auto earliest = std::numeric_limits<double>::infinity();
  for (auto index = std::size_t{0}; index < deferredCount_; ++index) {
    const auto &item = deferredSignals_[index];
    if (item.usesBranchTime && item.branchGuardId >= program_->branchGuardCount_) {
      return Result::InvalidBinary;
    }
    const auto due = deferredDue(item);
    if (due < earliest) {
      earliest = due;
      hasSignal = true;
      if (node) *node = item.nodeIndex;
    }
  }
  if (hasSignal) {
    time = earliest;
  }
  return Result::Ok;
}

auto Instance::postponeDeferredSignals(double time) noexcept -> Result {
  auto earliest = double{};
  auto hasSignal = false;
  const auto result = nextDeferredSignal(earliest, hasSignal);
  if (result != Result::Ok || !hasSignal || !(earliest < time)) {
    return result;
  }
  // Signals due at one time run in the order of the list. Those of a branch keep its clock: what is left on it.
  std::stable_sort(deferredSignals_, deferredSignals_ + deferredCount_,
                   [this](const auto &left, const auto &right) { return deferredDue(left) < deferredDue(right); });
  for (auto index = std::size_t{0}; index < deferredCount_ && deferredDue(deferredSignals_[index]) < time; ++index) {
    auto &item = deferredSignals_[index];
    if (!item.usesBranchTime) {
      item.time = time;
      continue;
    }
    const auto clock = reinterpret_cast<const std::uint8_t *>(work_) +
                       program_->branchClockOffset_ +
                       std::size_t{item.branchGuardId} * 24;
    item.time = ticks::add(readDouble(clock), ticks::elapsedSeconds(time, time_));
  }
  return Result::Ok;
}

auto Instance::clearDeferredSignals() noexcept -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_) {
    return Result::InvalidArgument;
  }
  setDeferredCount(0);
  return Result::Ok;
}

auto Instance::dispatchDeferredSignal(double time,
                                      std::size_t maxInstructions, bool drop) noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (!program_ || !std::isfinite(time) || !maxInstructions) {
    return Result::InvalidArgument;
  }
  if (!deferredCount_ || time_ != time || result() != Result::Ok) {
    return Result::NotReady;
  }
  auto selected = deferredCount_;
  for (auto index = std::size_t{0}; index < deferredCount_; ++index) {
    const auto &candidate = deferredSignals_[index];
    if (!candidate.usesBranchTime) {
      if (candidate.time == time) {
        selected = index;
        break;
      }
      continue;
    }
    if (candidate.branchGuardId >= program_->branchGuardCount_ ||
        !isBranchActive(candidate.branchGuardId)) {
      continue;
    }
    auto clock = reinterpret_cast<const std::uint8_t *>(work_) +
                 program_->branchClockOffset_ +
                 std::size_t{candidate.branchGuardId} * 24;
    if (readDouble(clock) >= candidate.time) {
      selected = index;
      break;
    }
  }
  if (selected == deferredCount_) {
    return Result::NotReady;
  }
  auto item = deferredSignals_[selected];
  for (auto index = selected + 1; index < deferredCount_; ++index) {
    deferredSignals_[index - 1] = deferredSignals_[index];
  }
  setDeferredCount(deferredCount_ - 1);
  if (drop) {
    program_->tellValue(valueNotes_, item.nodeIndex, &value_notes::kLbEndless);
    return Result::Ok;
  }
  auto entry = SignalHandle{program_, generation_, program_->generation_,
                            item.nodeIndex};
  return dispatchSignalInternal(entry, time, maxInstructions, item.branch);
}

auto Instance::dispatchGeneratedSignals(std::size_t maxInstructions) noexcept
    -> Result {
  if (dispatching_ ||
      phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (program_ == nullptr || maxInstructions == 0) {
    return Result::InvalidArgument;
  }
  auto status = result();
  if (status != Result::Ok) {
    return status;
  }
  if (!generatedSignalsPending_ && logicalQueueCount_ == 0) {
    return refreshDirtyPure();
  }
  return drainLogicalSignals(maxInstructions, true);
}

auto Instance::drainLogicalSignals(std::size_t maxInstructions,
                                   bool seedGenerated) noexcept -> Result {
  const auto status = runLogicalSignals(maxInstructions, seedGenerated);
  if (status != Result::InstructionBudgetExceeded) {
    return status;
  }
  // #581: Signals that start each other without end. What is left of them in this step is dropped, and the effect goes on.
  const auto node = failedNode(status);
  program_->tellValue(valueNotes_, node == kLbNoFailedNode ? firstLogicalNode() : node, &value_notes::kLbEndless);
  failedNode_ = kLbNoFailedNode;
  failedResult_ = Result::Ok;
  logicalQueueCount_ = 0;
  generatedQueueSeeded_ = generatedSignalsPending_ = false;
  std::memset(reinterpret_cast<std::uint8_t *>(work_) + program_->logicalEventMaskOffset_, 0,
              std::size_t{program_->logicalInstructionCount_} * sizeof(std::uint64_t));
  return refreshDirtyPure();
}

auto Instance::firstLogicalNode() const noexcept -> std::uint32_t {
  return program_->logicalInstructionCount_ == 0
             ? 0
             : read32(program_->bytes_ + program_->logicalInstructionRecordsOffset_);
}

auto Instance::runLogicalSignals(std::size_t maxInstructions,
                                 bool seedGenerated) noexcept -> Result {
  if (dispatching_) {
    return Result::Busy;
  }
  if (program_ == nullptr || maxInstructions == 0) {
    return Result::InvalidArgument;
  }
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  auto status = result();
  if (status != Result::Ok) {
    return status;
  }
  auto queue = reinterpret_cast<LogicalQueuedSignal *>(
      reinterpret_cast<std::uint8_t *>(work_) + program_->logicalQueueOffset_);
  auto payloadQueue = program_->signalPayloadQueueOffset_ == 0
                          ? nullptr
                          : reinterpret_cast<SignalPayload *>(
                                reinterpret_cast<std::uint8_t *>(work_) +
                                program_->signalPayloadQueueOffset_);
  auto activePayload = SignalPayload{};
  auto enqueue = [&](std::uint32_t nodeIndex, std::uint8_t inputSlot,
                     std::uint8_t isRoot,
                     std::uint32_t sourceIndex) noexcept -> Result {
    if (logicalQueueCount_ >= program_->logicalQueueCapacity_) {
      return Result::InstructionBudgetExceeded;
    }
    auto tail = (logicalQueueHead_ + logicalQueueCount_) %
                program_->logicalQueueCapacity_;
    queue[tail] = {nodeIndex, inputSlot, isRoot,
                   static_cast<std::uint16_t>(sourceIndex + 1)};
    if (payloadQueue != nullptr) {
      payloadQueue[tail] = activePayload;
    }
    ++logicalQueueCount_;
    return Result::Ok;
  };
  auto routeLowerBound = [&](std::uint32_t sourceIndex,
                             std::uint8_t branch) noexcept {
    auto first = std::size_t{0};
    auto last = std::size_t{program_->logicalSignalRouteCount_};
    while (first < last) {
      auto middle = first + (last - first) / 2;
      auto record = program_->bytes_ + program_->logicalSignalRoutesOffset_ +
                    middle * kLbLogicalSignalRouteRecordSize;
      auto currentSource = read32(record);
      auto currentBranch = record[4];
      if (currentSource < sourceIndex ||
          (currentSource == sourceIndex && currentBranch < branch)) {
        first = middle + 1;
      } else {
        last = middle;
      }
    }
    return first;
  };
  auto routeCount = [&](std::uint32_t sourceIndex,
                        std::uint8_t branch) noexcept {
    auto count = std::size_t{0};
    auto routeIndex = routeLowerBound(sourceIndex, branch);
    while (routeIndex < program_->logicalSignalRouteCount_) {
      auto record = program_->bytes_ + program_->logicalSignalRoutesOffset_ +
                    routeIndex * kLbLogicalSignalRouteRecordSize;
      if (read32(record) != sourceIndex || record[4] != branch) {
        break;
      }
      ++routeIndex;
      ++count;
    }
    return count;
  };
  auto appendRoutes = [&](std::uint32_t sourceIndex,
                          std::uint8_t branch) noexcept -> Result {
    auto routeIndex = routeLowerBound(sourceIndex, branch);
    while (routeIndex < program_->logicalSignalRouteCount_) {
      auto record = program_->bytes_ + program_->logicalSignalRoutesOffset_ +
                    routeIndex * kLbLogicalSignalRouteRecordSize;
      if (read32(record) != sourceIndex || record[4] != branch) {
        break;
      }
      auto result = enqueue(read32(record + 8), record[5], 0, sourceIndex);
      if (result != Result::Ok) {
        return result;
      }
      ++routeIndex;
    }
    return Result::Ok;
  };

  if (seedGenerated && generatedSignalsPending_ && !generatedQueueSeeded_) {
    std::size_t requiredEvents = 0;
    auto eventMasks = reinterpret_cast<const std::uint8_t *>(work_) +
                      program_->logicalEventMaskOffset_;
    for (auto logicalIndex = 0u;
         logicalIndex < program_->logicalInstructionCount_; ++logicalIndex) {
      auto record = program_->bytes_ +
                    program_->logicalInstructionRecordsOffset_ +
                    std::size_t{logicalIndex} * kLbLogicalInstructionRecordSize;
      auto nodeIndex = read32(record);
      auto branches =
          read64(eventMasks + std::size_t{logicalIndex} * sizeof(std::uint64_t));
      for (auto branch = 0u; branch < record[31]; ++branch) {
        if ((branches & (std::uint64_t{1} << branch)) != 0) {
          auto routes =
              routeCount(nodeIndex, static_cast<std::uint8_t>(branch));
          if (routes > program_->logicalQueueCapacity_ - requiredEvents) {
            return Result::InstructionBudgetExceeded;
          }
          requiredEvents += routes;
        }
      }
    }
    if (requiredEvents > program_->logicalQueueCapacity_ - logicalQueueCount_) {
      return Result::InstructionBudgetExceeded;
    }
    for (auto logicalIndex = 0u;
         logicalIndex < program_->logicalInstructionCount_; ++logicalIndex) {
      auto record = program_->bytes_ +
                    program_->logicalInstructionRecordsOffset_ +
                    std::size_t{logicalIndex} * kLbLogicalInstructionRecordSize;
      auto nodeIndex = read32(record);
      auto branches =
          read64(eventMasks + std::size_t{logicalIndex} * sizeof(std::uint64_t));
      for (auto branch = 0u; branch < record[31]; ++branch) {
        if ((branches & (std::uint64_t{1} << branch)) != 0) {
          auto enqueueStatus =
              appendRoutes(nodeIndex, static_cast<std::uint8_t>(branch));
          if (enqueueStatus != Result::Ok) {
            return enqueueStatus;
          }
        }
      }
    }
    std::memset(const_cast<std::uint8_t *>(eventMasks), 0,
                std::size_t{program_->logicalInstructionCount_} * sizeof(std::uint64_t));
    generatedQueueSeeded_ = true;
  }

  struct DispatchScope final {
    bool &active;
    ~DispatchScope() { active = false; }
  };
  auto scope = DispatchScope{dispatching_};
  dispatching_ = true;
  auto visited = std::size_t{0};
  while (logicalQueueCount_ != 0) {
    if (visited >= maxInstructions) { // one Signal started too many nodes: this is the one that did not run any more
      return failed(queue[logicalQueueHead_].nodeIndex, Result::InstructionBudgetExceeded);
    }
    auto event = queue[logicalQueueHead_];
    activePayload = payloadQueue == nullptr ? SignalPayload{}
                                            : payloadQueue[logicalQueueHead_];
    for (auto fieldIndex = std::size_t{}; fieldIndex < activePayload.size();
         ++fieldIndex) {
      auto field = activePayload.field(fieldIndex);
      auto sourceIndex = 0u;
      for (; sourceIndex < program_->nodeCount_; ++sourceIndex) {
        if (std::memcmp(program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{sourceIndex} * 16,
                        field->id.data(), 16) == 0) {
          break;
        }
      }
      if (sourceIndex == program_->nodeCount_ ||
          field->kind != SignalValueKind::Vector4) {
        return failed(event.nodeIndex, Result::InvalidBinary);
      }
      {
        auto sourceNode = readNode(program_->bytes_, program_->nodeMapOffset_, sourceIndex);
        auto sourceValue = readValue(program_->bytes_, program_->valuesOffset_, sourceNode.firstValue);
        if (sourceNode.valueCount == 0 || sourceValue.type != kLbTypeFloat4 ||
            (sourceValue.offset & kLbConstantBit) != 0) {
          return failed(event.nodeIndex, Result::InvalidBinary);
        }
        for (auto lane = 0u; lane < 4; ++lane) {
          values()[sourceValue.offset + lane] = static_cast<float>(field->components[lane]);
        }
      }
      (reinterpret_cast<std::uint8_t *>(work_) +
       program_->logicalDirtyOffset_)[sourceIndex] = 1;
    }
    status = refreshDirtyPure();
    if (status != Result::Ok) {
      return status;
    }
    auto current = readNode(program_->bytes_, program_->nodeMapOffset_, event.nodeIndex);
    if (event.isRoot == 2) {
      auto branch = event.inputSlot;
      auto fanout = routeCount(event.nodeIndex, branch);
      if (logicalQueueCount_ - 1 + fanout > program_->logicalQueueCapacity_) {
        return failed(event.nodeIndex, Result::InstructionBudgetExceeded);
      }
      --logicalQueueCount_;
      logicalQueueHead_ =
          (logicalQueueHead_ + 1) % program_->logicalQueueCapacity_;
      status = appendRoutes(event.nodeIndex, branch);
      if (status != Result::Ok) {
        return failed(event.nodeIndex, status);
      }
      continue;
    }
    ++visited;
    auto guardId = current.guard;
    if (guardId != kLbNoInput && !isBranchActive(guardId)) {
      --logicalQueueCount_;
      logicalQueueHead_ =
          (logicalQueueHead_ + 1) % program_->logicalQueueCapacity_;
      continue;
    }
    if (event.isRoot == 0 && current.kind != NodeKind::CustomSignal &&
        current.kind != NodeKind::Logical) {
      return failed(event.nodeIndex, Result::InvalidBinary);
    }
    if (event.isRoot == 1 && current.kind != NodeKind::CustomSignal) {
      return failed(event.nodeIndex, Result::InvalidValueType);
    }
    auto maxFanout = std::size_t{0};
    auto logicalDescriptor =
        program_->bindings_[event.nodeIndex].logicalDescriptor;
    auto customDescriptor = program_->bindings_[event.nodeIndex].descriptor;
    if (current.kind == NodeKind::Logical) {
      if (logicalDescriptor == nullptr ||
          logicalDescriptor->onSignal == nullptr ||
          event.inputSlot >= logicalDescriptor->signalInputCount) {
        return failed(event.nodeIndex, Result::InvalidValueType);
      }
      for (auto branch = 0u; branch < logicalDescriptor->signalBranchCount;
           ++branch) {
        maxFanout +=
            routeCount(event.nodeIndex, static_cast<std::uint8_t>(branch));
      }
    } else {
      if (customDescriptor == nullptr ||
          customDescriptor->execution != CustomExecution::Signal) {
        return failed(event.nodeIndex, Result::UnknownCustomNode);
      }
      for (auto branch = 0u; branch < customDescriptor->branchCount; ++branch) {
        maxFanout =
            std::max(maxFanout, routeCount(event.nodeIndex,
                                           static_cast<std::uint8_t>(branch)));
      }
    }
    if (logicalQueueCount_ - 1 + maxFanout > program_->logicalQueueCapacity_) {
      return failed(event.nodeIndex, Result::InstructionBudgetExceeded);
    }
    std::uint32_t operands[3 + kLbCustomMaxInputs];
    {
      auto instruction = program_->bytes_ + program_->codeOffset_ + current.code;
      std::memcpy(operands, instruction + 4,
                  std::size_t{readInstruction(instruction).operandCount} * 4);
    }
    auto signalSource = event.reserved == 0
        ? nullptr
        : program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{event.reserved - 1u} * 16;
    if (current.kind == NodeKind::Logical) {
      auto emitted = std::uint64_t{};
      auto captured = false;
      status = callLogical(event.nodeIndex, operands, event.inputSlot, evaluationSerial_, 1,
                           signalSource, emitted, captured);
      if (status != Result::Ok) {
        return failed(event.nodeIndex, status);
      }
      if (captured) {
        auto output = values() + operands[2];
        if (payloadQueue == nullptr || logicalDescriptor->outputWidth != 4) {
          return failed(event.nodeIndex, Result::UnsupportedBinary);
        }
        auto field = SignalFieldValue{};
        std::copy_n(program_->bytes_ + program_->nodeIdsOffset_ + std::size_t{event.nodeIndex} * 16, 16,
                    field.id.data());
        field.kind = SignalValueKind::Vector4;
        for (auto lane = 0u; lane < 4; ++lane) {
          field.components[lane] = output[lane];
        }
        status = activePayload.set(field);
        if (status != Result::Ok) {
          return failed(event.nodeIndex, status);
        }
      }
      auto dirty = reinterpret_cast<std::uint8_t *>(work_) +
                   program_->logicalDirtyOffset_;
      dirty[event.nodeIndex] = 1;
      --logicalQueueCount_;
      logicalQueueHead_ =
          (logicalQueueHead_ + 1) % program_->logicalQueueCapacity_;
      for (auto branch = 0u; branch < logicalDescriptor->signalBranchCount;
           ++branch) {
        if ((emitted & (std::uint64_t{1} << branch)) != 0) {
          status =
              appendRoutes(event.nodeIndex, static_cast<std::uint8_t>(branch));
          if (status != Result::Ok) {
            return failed(event.nodeIndex, status);
          }
        }
      }
    } else {
      auto invocation = CustomNodeInvocation{};
      status = callCustom(event.nodeIndex, operands, &activePayload, signalSource, &invocation);
      if (status != Result::Ok) {
        return failed(event.nodeIndex, status);
      }
      if (invocation.deferSignal && activePayload.size() != 0) {
        return failed(event.nodeIndex, Result::UnsupportedBinary);
      }
      if (invocation.enterPhase != 0) {
        if (invocation.enterPhase > 3) {
          return failed(event.nodeIndex, Result::InvalidArgument);
        }
        pendingPhase_ = invocation.enterPhase;
        pendingPhaseTime_ = time_;
      }
      if (invocation.forceScope != 0) {
        if (!forceRequestsEnabled_) {
          return failed(event.nodeIndex, Result::UnsupportedBinary);
        }
        if (invocation.forceScope > 2) {
          return failed(event.nodeIndex, Result::InvalidArgument);
        }
        setForceScope(invocation.forceScope);
        setDeferredCount(0);
        logicalQueueCount_ = 0;
        generatedQueueSeeded_ = generatedSignalsPending_ = false;
        return Result::Ok;
      }
      if (current.branchCount == 0) {
        --logicalQueueCount_;
        logicalQueueHead_ =
            (logicalQueueHead_ + 1) % program_->logicalQueueCapacity_;
        continue;
      }
      if (invocation.deferSignal) {
        auto usesBranchTime = guardId != kLbNoInput;
        auto baseTime = time_;
        if (usesBranchTime) {
          if (guardId >= program_->branchGuardCount_ || guardId >= 0xff) {
            return failed(event.nodeIndex, Result::UnsupportedBinary);
          }
          auto clock = reinterpret_cast<const std::uint8_t *>(work_) +
                       program_->branchClockOffset_ + std::size_t{guardId} * 24;
          baseTime = readDouble(clock);
        }
        // #144 stage 5: the Delay becomes a tick duration and is added in ticks, so a key on a frame boundary is
        // due on that boundary after any length of play.
        if (!std::isfinite(invocation.delaySeconds) || invocation.delaySeconds < 0) { // #581
          invocation.delaySeconds = 0;
          program_->tellValue(valueNotes_, event.nodeIndex, &value_notes::kLbDelay);
        }
        auto due = ticks::add(baseTime, ticks::snapDuration(invocation.delaySeconds));
        if (!std::isfinite(due)) {
          return failed(event.nodeIndex, Result::InvalidArgument);
        }
        if (deferredCount_ == deferredCapacity_) { // also when it has no storage
          status = growDeferredSignals();
          if (status != Result::Ok) {
            return failed(event.nodeIndex, status);
          }
        }
        if (invocation.selectedBranch >= current.branchCount) {
          return failed(event.nodeIndex, Result::InvalidValueType);
        }
        deferredSignals_[deferredCount_] = {
            due, event.nodeIndex, invocation.selectedBranch,
            usesBranchTime ? static_cast<std::uint8_t>(guardId)
                           : std::uint8_t{0xff},
            usesBranchTime};
        setDeferredCount(deferredCount_ + 1);
        --logicalQueueCount_;
        logicalQueueHead_ =
            (logicalQueueHead_ + 1) % program_->logicalQueueCapacity_;
        continue;
      }
      if (invocation.selectedBranch >= current.branchCount) {
        return failed(event.nodeIndex, Result::InvalidValueType);
      }
      --logicalQueueCount_;
      logicalQueueHead_ =
          (logicalQueueHead_ + 1) % program_->logicalQueueCapacity_;
      status = appendRoutes(event.nodeIndex, invocation.selectedBranch);
      if (status != Result::Ok) {
        return failed(event.nodeIndex, status);
      }
    }
  }
  status = refreshDirtyPure();
  if (status != Result::Ok) {
    return status;
  }
  if (generatedQueueSeeded_) {
    generatedQueueSeeded_ = false;
    generatedSignalsPending_ = false;
  }
  return Result::Ok;
}

// Marks every node whose value follows from the marked ones within a call. running: only what its open branches use;
// null: every branch. UnsupportedBinary when one of them only has a new value at the next evaluation.
auto Program::markPureDependents(bool *dirty, const Instance *running, bool keepOthers) const noexcept -> Result {
  auto shared = (flags_ & 1u) != 0;
  // A source operand depends on a dirty node when it reads one of that node's values. With recycled words (liveness
  // sharing) several nodes' values take the same words in turn: the last one before the reader counts.
  auto readsDirty = [&](std::uint32_t operand, std::uint32_t reader) noexcept {
    if (operand == kLbNoInput || (operand & kLbConstantBit) != 0) {
      return false;
    }
    if (shared) {
      auto owner = kLbNoInput;
      for (auto record = 0u; record < valueRecordCount_; ++record) {
        auto value = readValue(bytes_, valuesOffset_, record);
        if ((value.offset & kLbConstantBit) == 0 && operand >= value.offset &&
            operand < value.offset + vmTypeWords(value.type) && value.node < reader &&
            (owner == kLbNoInput || value.node > owner) &&
            readNode(bytes_, nodeMapOffset_, value.node).kind != NodeKind::Alias) {
          owner = value.node;
        }
      }
      return owner != kLbNoInput && dirty[owner];
    }
    for (auto record = 0u; record < valueRecordCount_; ++record) {
      auto value = readValue(bytes_, valuesOffset_, record);
      if (dirty[value.node] && (value.offset & kLbConstantBit) == 0 &&
          operand >= value.offset && operand < value.offset + vmTypeWords(value.type)) {
        return true;
      }
    }
    return false;
  };
  for (auto index = 0u; index < nodeCount_; ++index) {
    auto current = readNode(bytes_, nodeMapOffset_, index);
    if (dirty[index] || current.kind == NodeKind::CustomSignal || current.kind == NodeKind::Alias) {
      continue;
    }
    if (current.guard != kLbNoInput && running && !running->isBranchActive(current.guard)) {
      continue;
    }
    auto instruction = bytes_ + codeOffset_ + current.code;
    auto header = readInstruction(instruction);
    auto operand = [&](std::uint32_t at) noexcept { return read32(instruction + 4 + std::size_t{at} * 4); };
    auto depends = false;
    switch (current.kind) {
    case NodeKind::CustomParameter:
    case NodeKind::Logical:
      for (auto input = 3u; input < header.operandCount; ++input) {
        depends = depends || readsDirty(operand(input), index);
      }
      if (depends && current.kind == NodeKind::Logical) {
        auto type = readType(bytes_, typesOffset_, operand(1));
        if (!keepOthers && std::memcmp(type.typeId, kLbLogicalSignalCaptureTypeId.data(), 16) != 0 &&
            std::memcmp(type.typeId, kLbLogicalVariableSetTypeId.data(), 16) != 0) {
          return Result::UnsupportedBinary;
        }
        continue;
      }
      if (depends && !isPureCustomNode(bindings_[index].descriptor)) {
        if (keepOthers) {
          continue;
        }
        return Result::UnsupportedBinary;
      }
      break;
    case NodeKind::EnumSelect:
      for (auto selectIndex = 0u; selectIndex < enumSelectCount_; ++selectIndex) {
        auto record = bytes_ + enumSelectRecordsOffset_ +
                      std::size_t{selectIndex} * kLbEnumSelectRecordSize;
        if (read32(record) != index) {
          continue;
        }
        auto sourceIsDirty = [&](std::uint32_t source) noexcept {
          return source != kLbNoInput && source < nodeCount_ && dirty[source];
        };
        depends = sourceIsDirty(read32(record + 4)) || sourceIsDirty(read32(record + 8));
        auto caseOffset = read32(record + 32);
        for (auto caseIndex = 0u; caseIndex < record[29]; ++caseIndex) {
          depends = depends ||
                    sourceIsDirty(read32(bytes_ + enumBranchMetadataOffset_ + caseOffset +
                                         std::size_t{caseIndex} * kLbEnumCaseRecordSize + 4));
        }
        break;
      }
      break;
    case NodeKind::Operation:
    case NodeKind::EnumValue:
      for (auto input = 1u; input < header.operandCount; ++input) {
        depends = depends || readsDirty(operand(input), index);
      }
      break;
    case NodeKind::Curve:
      depends = readsDirty(operand(1), index);
      break;
    default:
      break;
    }
    if (depends) {
      dirty[index] = true;
    }
  }
  return Result::Ok;
}

auto Instance::refreshDirtyPure() noexcept -> Result {
  if (program_ == nullptr) {
    return Result::Ok;
  }
  auto dirtyBytes =
      reinterpret_cast<std::uint8_t *>(work_) + program_->logicalDirtyOffset_;
  // #276: look for a dirty node before filling the flags. Every instance runs this after every evaluation and nearly
  // none has one; zero-filling all kLbMaxNodes flags first cost about as much as the evaluation of a small graph.
  // Only the program's nodes are read (values and nodes are checked against nodeCount_ at load).
  const auto nodeCount = program_->nodeCount_;
  if (std::find_if(dirtyBytes, dirtyBytes + nodeCount, [](std::uint8_t byte) { return byte != 0; }) ==
      dirtyBytes + nodeCount) {
    return Result::Ok;
  }
  std::array<bool, kLbMaxNodes> dirty; // NOLINT: only [0, nodeCount) is written and read
  for (auto index = 0u; index < nodeCount; ++index) {
    dirty[index] = dirtyBytes[index] != 0;
  }
  if (const auto marked = program_->markPureDependents(dirty.data(), this); marked != Result::Ok) {
    return marked;
  }
  const auto shared = (program_->flags_ & 1u) != 0;
  if (shared) {
    // Recycled words are only safe to re-read when every pure value is recomputed in order. Those that do not depend on
    // the Signal keep their value, so what reads them is not dirty and the check above does not count them.
    for (auto index = 0u; index < nodeCount; ++index) {
      const auto current = readNode(program_->bytes_, program_->nodeMapOffset_, index);
      dirty[index] = dirty[index] || ((current.kind == NodeKind::Operation || current.kind == NodeKind::EnumValue ||
                                       current.kind == NodeKind::Curve) &&
                                      (current.guard == kLbNoInput || isBranchActive(current.guard)));
    }
  }
  for (auto index = 0u; index < program_->nodeCount_; ++index) {
    if (dirty[index]) {
      dirtyBytes[index] = 1;
    }
  }
  auto status = evaluate(true, dirty.data());
  if (status != Result::Ok) {
    return status;
  }
  std::memset(dirtyBytes, 0, program_->nodeCount_);
  return Result::Ok;
}

auto Instance::dispatchSignalInternal(const SignalHandle &entry, double time,
                                      std::size_t maxInstructions,
                                      int resumeBranch) noexcept -> Result {
  if (dispatching_) {
    return Result::Busy;
  }
  if (program_ == nullptr || !std::isfinite(time) ||
      maxInstructions == 0) {
    return Result::InvalidArgument;
  }
  if (entry.programIdentity != program_ || entry.generation != generation_ ||
      entry.programGeneration != program_->generation_ ||
      entry.nodeIndex >= program_->nodeCount_) {
    return Result::InvalidHandle;
  }
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  auto status = result();
  if (status != Result::Ok) {
    return status;
  }
  auto index = entry.nodeIndex;
  auto entryNode = readNode(program_->bytes_, program_->nodeMapOffset_, index);
  if (entryNode.kind != NodeKind::CustomSignal) {
    return Result::InvalidValueType;
  }
  if (!isBranchActive(entryNode.guard)) {
    return resumeBranch >= 0 ? Result::NotReady : Result::Ok;
  }
  if (logicalQueueCount_ != 0 || generatedSignalsPending_ ||
      generatedQueueSeeded_) {
    return Result::NotReady;
  }
  if (program_->logicalQueueCapacity_ == 0) {
    return Result::InvalidBinary;
  }
  auto queue = reinterpret_cast<LogicalQueuedSignal *>(
      reinterpret_cast<std::uint8_t *>(work_) + program_->logicalQueueOffset_);
  auto payloadQueue = program_->signalPayloadQueueOffset_ == 0
                          ? nullptr
                          : reinterpret_cast<SignalPayload *>(
                                reinterpret_cast<std::uint8_t *>(work_) +
                                program_->signalPayloadQueueOffset_);
  if (resumeBranch >= 0) {
    queue[0] = {entry.nodeIndex, static_cast<std::uint8_t>(resumeBranch), 2, 0};
  } else {
    queue[0] = {entry.nodeIndex, 0, 1, 0};
  }
  if (payloadQueue != nullptr) {
    payloadQueue[0] = {};
  }
  logicalQueueHead_ = 0;
  logicalQueueCount_ = 1;
  time_ = time;
  return drainLogicalSignals(maxInstructions, false);
}

void Instance::run(void *context) noexcept {
  auto instance = static_cast<Instance *>(context);
  if (instance->pendingPhase_ != 0) {
    instance->currentPhase_ = instance->pendingPhase_ - 1;
    instance->phaseStartTime_ = instance->pendingPhaseTime_;
    instance->pendingPhase_ = 0;
  }
  {
    phase_timers::Scope vmPhase{phase_timers::Phase::EvaluateVm};
    instance->result_ = instance->evaluate();
  }
  {
    phase_timers::Scope logicalPhase{phase_timers::Phase::EvaluateLogical};
    if (instance->result_ == Result::Ok) {
      for (auto logicalIndex = 0u;
           logicalIndex < instance->program_->logicalInstructionCount_;
           ++logicalIndex) {
        auto record = instance->program_->bytes_ +
                      instance->program_->logicalInstructionRecordsOffset_ +
                      std::size_t{logicalIndex} * kLbLogicalInstructionRecordSize;
        auto nodeIndex = read32(record);
        auto current = readNode(instance->program_->bytes_, instance->program_->nodeMapOffset_, nodeIndex);
        if (!instance->isBranchActive(current.guard)) {
          continue;
        }
        std::uint32_t operands[3 + kLbCustomMaxInputs];
        auto instruction = instance->program_->bytes_ + instance->program_->codeOffset_ + current.code;
        std::memcpy(operands, instruction + 4, std::size_t{readInstruction(instruction).operandCount} * 4);
        auto emitted = std::uint64_t{};
        auto captured = false;
        instance->callLogical(nodeIndex, operands, 0xff, instance->pendingEvaluationSerial_, 2, nullptr,
                              emitted, captured);
      }
      instance->evaluationSerial_ = instance->pendingEvaluationSerial_;
      instance->generatedSignalsPending_ =
          instance->program_->logicalInstructionCount_ != 0;
    } else {
      auto eventMasks = reinterpret_cast<std::uint8_t *>(instance->work_) +
                        instance->program_->logicalEventMaskOffset_;
      std::memset(eventMasks, 0,
                  std::size_t{instance->program_->logicalInstructionCount_} *
                      sizeof(std::uint64_t));
    }
  }
  instance->phase_.store(Phase::Complete, std::memory_order_release);
}
} // namespace liberafx
