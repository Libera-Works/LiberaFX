#include "LbSpawnableHostInternal.h"
#include "liberafx/host/LbPackagePreviewContract.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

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
    switch (phase) {
    case AdvanceBoundaryPhase::Evaluate:
      result = evaluateFrame(at);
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
        result = tryBeginAutoEnd(at, began);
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
    for (auto round = 0u; !host.rootFinished && round < 128; ++round) {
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
          const auto expiry = instance.start + instance.life;
          if (expiry > host.rootAge && expiry <= at) {
            childExpiry = std::min(childExpiry, expiry);
          }
        }
      }
      const auto next = std::min(at, std::min(nextDue, childExpiry));
      if (next <= host.rootAge) {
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
      if (host.rootFinished) {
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
          const auto expiry = instance.start + instance.life;
          if (expiry > host.rootAge && expiry <= cursor.target) {
            childExpiry = std::min(childExpiry, expiry);
          }
        }
      }
      cursor.next = std::min(cursor.target, std::min(nextDue, childExpiry));
      if (cursor.next <= host.rootAge) {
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
      result = pump(rootAge);
      next = AdvanceParentPhase::PendingDispatch;
      break;
    case AdvanceParentPhase::PendingDispatch:
      result = dispatchScheduled(rootAge);
      next = AdvanceParentPhase::PendingPumpAgain;
      break;
    case AdvanceParentPhase::PendingPumpAgain:
      result = pump(rootAge);
      next = AdvanceParentPhase::PendingAutoEnd;
      break;
    case AdvanceParentPhase::PendingAutoEnd: {
      auto began = false;
      result = tryBeginAutoEnd(rootAge, began);
      next = began ? AdvanceParentPhase::PendingAutoEndFinish : AdvanceParentPhase::PendingNotify;
      break;
    }
    case AdvanceParentPhase::PendingAutoEndFinish:
      result = finishIfQuiescent();
      next = AdvanceParentPhase::PendingNotify;
      break;
    case AdvanceParentPhase::PendingNotify:
      result = notifyOwnerDestroy(rootAge);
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
      if (!rootFinished && at == rootAge && realElapsed != state.clock.previousRealElapsed) {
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
            if (instance.retiring) {
              continue;
            }
            auto context = RealRefresh{at, delta, realElapsed,
                std::max(0.0, realElapsed - instance.realStart), realFrameDelta};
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
  return advanceImpl(at, delta, false, false);
}

auto SpawnableHost::advanceForEffectWorld(double at, double delta) -> Result {
  return advanceImpl(at, delta, false, true);
}

auto SpawnableHost::advanceImpl(double at, double delta, bool cpuRibbon, bool effectWorld) -> Result {
  auto &host = *impl_;
  const auto reservation = host.executionReservation.load(std::memory_order_acquire);
  const auto expected = cpuRibbon ? Impl::ExecutionReservation::CpuRibbon :
      effectWorld ? Impl::ExecutionReservation::EffectWorld : Impl::ExecutionReservation::DirectAdvance;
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
  // World Field (#82): advanced on its own, a host is a world of one, so
  // Fields that include this effect (Exclude this effect off) still work,
  // e.g. in the editor preview. EffectWorld binds the shared frame instead.
  struct SelfFields final {
    SpawnableHost *owner = nullptr;
    ~SelfFields() { if (owner) owner->bindWorldFields(nullptr); }
  } selfFields;
  if (!effectWorld && usesWorldFields()) {
    try {
      if (!host.selfFieldFrame) host.selfFieldFrame = std::make_unique<world_field::Frame>();
      host.selfFieldFrame->clear();
      captureWorldFields(*host.selfFieldFrame);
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
  clock.initialRootAge = host.rootAge;
  if (!std::isfinite(at) || at < clock.previousRealElapsed || !std::isfinite(delta) || delta < 0) return Result::InvalidArgument;
  const auto realAt = clock.requestedRealTime;
  const auto scaledAt = host.effectElapsed + (realAt - clock.previousRealElapsed) * clock.timeScale;
  const auto scaledDelta = clock.requestedRealDelta * clock.timeScale;
  if (!std::isfinite(scaledAt) || !std::isfinite(scaledDelta)) return Result::NonFinite;
  clock.targetEffectTime = scaledAt;
  clock.effectDelta = scaledDelta;
  at = scaledAt;
  if (!std::isfinite(at) || at < 0 || (host.time >= 0 && at < host.time) ||
      at < host.rootAge || !std::isfinite(delta) || delta < 0) {
    return Result::InvalidArgument;
  }
  if (host.rootForced) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.rootStopped) {
    return Result::NotReady;
  }
  try {
    host.realElapsed = realAt;
    host.effectElapsed = scaledAt;
    host.realFrameDelta = clock.requestedRealDelta;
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
      result = host.pump(host.rootAge);
      if (result == Result::Ok) {
        result = host.dispatchScheduled(host.rootAge);
      }
      if (result == Result::Ok) {
        result = host.pump(host.rootAge);
      }
      if (result == Result::Ok) {
        result = host.beginAutoEnd(host.rootAge);
      }
      if (result == Result::Ok) {
        result = host.notifyOwnerDestroy(host.rootAge);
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
    if (!host.rootFinished && at == host.rootAge && host.realElapsed != clock.previousRealElapsed) {
      result = host.rootInstance->setTimeContext(at, delta, host.realTimeAt(at), host.realTimeAt(at), host.realFrameDelta);
      if (result == Result::Ok) result = host.rootInstance->refreshTimeContext();
      if (result != Result::Ok) return result;
      struct RealRefresh { double effect, delta, real, age, realDelta; };
      for (auto& state : host.templates) for (auto& instance : state->instances) {
        if (instance.retiring) continue;
        auto context = RealRefresh{at, delta, host.realElapsed, std::max(0.0, host.realElapsed - instance.realStart), host.realFrameDelta};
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
  if (impl_->operationActive || impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (impl_->rootForced || !impl_->rootInstance) {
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
  auto result = impl_->rootInstance->setHostQuality(snapshot);
  if (result != Result::Ok) {
    return result;
  }
  for (auto &state : impl_->templates) {
    for (const auto &instance : state->instances) {
      result = state->pool->setHostQuality(instance.id, snapshot);
      if (result != Result::Ok) {
        return result;
      }
    }
  }
  impl_->quality = snapshot;
  return Result::Ok;
}

auto SpawnableHost::setNodeParameter(const std::uint8_t containerId[16],
                                     const std::uint8_t nodeId[16],
                                     std::uint32_t inputSlot,
                                     std::uint32_t component,
                                     bool isInt32,
                                     std::int32_t intValue,
                                     double floatValue) -> Result
{
  if (!nodeId)
  {
    return Result::InvalidArgument;
  }
  auto update = host::ParameterDeltaUpdate{};
  if (containerId)
  {
    std::memcpy(update.containerId.data(), containerId, 16);
  }
  std::memcpy(update.nodeId.data(), nodeId, 16);
  update.inputSlot = inputSlot;
  update.component = component;
  update.isInt32 = isInt32;
  update.intValue = intValue;
  update.floatValue = floatValue;
  return setNodeParameters(&update, 1);
}

auto SpawnableHost::setNodeParameters(const host::ParameterDeltaUpdate *updates,
                                      std::size_t count) -> Result
{
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired)
  {
    return Result::Busy;
  }
  if (impl_->operationActive || impl_->strictTopologyMutationBlocked())
  {
    return Result::Busy;
  }
  if (impl_->rootForced || !impl_->rootInstance)
  {
    return Result::NotReady;
  }
  if (count != 0 && !updates)
  {
    return Result::InvalidArgument;
  }
  auto operation = OwnerOperation(impl_->operationActive);
  using TemplateState = Impl::TemplateState;
  struct StagedOverrides final
  {
    TemplateState *state = nullptr;
    std::vector<TemplateState::ParameterOverride> values;
  };
  struct StagedCurves final
  {
    TemplateState *state = nullptr;
    spawnable_host_detail::CurveStore values;
  };
  struct CurveWrite final
  {
    StagedCurves *staged = nullptr;
    GeneratorInstanceId instanceId = 0;
  };
  struct Write final
  {
    TemplateState *state = nullptr;
    GeneratorInstanceId instanceId = 0;
    ParameterHandle handle{};
    double previous = 0;
    bool isInt32 = false;
    std::int32_t intValue = 0;
    double floatValue = 0;
  };
  try
  {
    auto staged = std::vector<StagedOverrides>{};
    auto curveStaged = std::vector<StagedCurves>{};
    auto curveWrites = std::vector<CurveWrite>{};
    auto writes = std::vector<Write>{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
      const auto &update = updates[index];
      if (update.inputSlot > 255 || update.component > 255)
      {
        return Result::InvalidArgument;
      }
      if (!update.reset && !update.isInt32 && !std::isfinite(update.floatValue))
      {
        return Result::NonFinite;
      }
      auto *state = static_cast<TemplateState *>(nullptr);
      if (isNonzero(update.containerId.data()))
      {
        for (auto &candidate : impl_->templates)
        {
          if (candidate->data->containerId == update.containerId)
          {
            state = candidate.get();
            break;
          }
        }
        if (!state)
        {
          return Result::NodeNotFound;
        }
      }
      const auto &program = state ? state->program : impl_->parentProgram;
      if (update.isCurve)
      {
        auto nodeIndex = std::uint32_t{};
        auto result = Instance::findCurve(program, update.nodeId.data(), nodeIndex);
        if (result != Result::Ok)
        {
          return result;
        }
        if (update.reset && !update.curveKeys.empty())
        {
          return Result::InvalidArgument;
        }
        result = Instance::validateCurveKeys(update.curveKeys.data(), update.curveKeys.size());
        if (result != Result::Ok)
        {
          return result;
        }
        auto stagedItem = std::find_if(curveStaged.begin(), curveStaged.end(),
            [state](const auto &item) { return item.state == state; });
        if (stagedItem == curveStaged.end())
        {
          auto &original = state ? state->curveOverrides : impl_->rootCurveOverrides;
          curveStaged.push_back({state, {}});
          stagedItem = curveStaged.end() - 1;
          stagedItem->values.items = original.items;
        }
        auto &items = stagedItem->values.items;
        auto existing = std::find_if(items.begin(), items.end(),
            [&](const auto &item) { return item.nodeId == update.nodeId; });
        if (update.reset)
        {
          if (existing != items.end())
          {
            items.erase(existing);
          }
        }
        else if (existing == items.end())
        {
          items.push_back({update.nodeId, nodeIndex, update.curveKeys});
        }
        else
        {
          existing->keys = update.curveKeys;
        }
        continue;
      }
      auto resetValue = double{};
      auto result = update.reset
          ? Instance::defaultParameter(program, update.nodeId.data(),
                static_cast<std::uint8_t>(update.inputSlot),
                static_cast<std::uint8_t>(update.component), resetValue)
          : Instance::validateParameter(program, update.nodeId.data(),
                static_cast<std::uint8_t>(update.inputSlot),
                static_cast<std::uint8_t>(update.component), update.isInt32,
                update.intValue, update.floatValue);
      if (result != Result::Ok)
      {
        return result;
      }
      auto capture = [&](Instance &instance, Write &write) noexcept -> Result
      {
        auto status = instance.bindParameter(update.nodeId.data(),
            static_cast<std::uint8_t>(update.inputSlot),
            static_cast<std::uint8_t>(update.component), write.handle);
        if (status != Result::Ok)
        {
          return status;
        }
        return instance.parameter(write.handle, write.previous);
      };
      auto write = Write{};
      write.state = state;
      write.isInt32 = !update.reset && update.isInt32;
      write.intValue = update.intValue;
      write.floatValue = update.reset ? resetValue : update.floatValue;
      if (!state)
      {
        result = capture(*impl_->rootInstance, write);
        if (result != Result::Ok)
        {
          return result;
        }
        writes.push_back(write);
        continue;
      }
      auto stagedItem = std::find_if(staged.begin(), staged.end(),
          [state](const auto &item) { return item.state == state; });
      if (stagedItem == staged.end())
      {
        staged.push_back({state, state->parameterOverrides});
        stagedItem = staged.end() - 1;
      }
      auto overrideValue = TemplateState::ParameterOverride{};
      overrideValue.nodeId = update.nodeId;
      overrideValue.inputSlot = update.inputSlot;
      overrideValue.component = update.component;
      overrideValue.isInt32 = update.isInt32;
      overrideValue.intValue = update.intValue;
      overrideValue.floatValue = update.floatValue;
      auto existing = std::find_if(stagedItem->values.begin(), stagedItem->values.end(),
          [&](const auto &item)
          {
            return item.nodeId == overrideValue.nodeId && item.inputSlot == overrideValue.inputSlot &&
                item.component == overrideValue.component;
          });
      if (update.reset)
      {
        if (existing != stagedItem->values.end())
        {
          stagedItem->values.erase(existing);
        }
      }
      else if (existing == stagedItem->values.end())
      {
        stagedItem->values.push_back(overrideValue);
      }
      else
      {
        *existing = overrideValue;
      }
      for (const auto &child : state->instances)
      {
        write.instanceId = child.id;
        struct CaptureContext final
        {
          decltype(capture) *function;
          Write *write;
        } context{&capture, &write};
        result = state->pool->withInstance(child.id,
            [](void *context, Instance &instance) noexcept -> Result
            {
              auto *captureContext = static_cast<CaptureContext *>(context);
              return (*captureContext->function)(instance, *captureContext->write);
            }, &context);
        if (result != Result::Ok)
        {
          return result;
        }
        writes.push_back(write);
      }
    }
    for (auto &item : curveStaged)
    {
      item.values.rebuildViews();
      if (!item.state)
      {
        curveWrites.push_back({&item, 0});
      }
      else
      {
        for (const auto &child : item.state->instances)
        {
          curveWrites.push_back({&item, child.id});
        }
      }
    }
    auto applyCurve = [&](const CurveWrite &write, bool rollback) noexcept -> Result
    {
      auto &item = *write.staged;
      auto &store = rollback ? (item.state ? item.state->curveOverrides : impl_->rootCurveOverrides)
                             : item.values;
      auto update = [&](Instance &instance) noexcept -> Result
      {
        return instance.setCurveOverrides(store.views.data(), store.views.size());
      };
      if (!item.state)
      {
        return update(*impl_->rootInstance);
      }
      return item.state->pool->withInstance(write.instanceId,
          [](void *context, Instance &instance) noexcept -> Result
          {
            return (*static_cast<decltype(update) *>(context))(instance);
          }, &update);
    };
    auto apply = [&](const Write &write, bool rollback) noexcept -> Result
    {
      auto applyInstance = [&](Instance &instance) noexcept -> Result
      {
        if (rollback)
        {
          return instance.setParameter(write.handle, write.previous);
        }
        return write.isInt32 ? instance.setParameterInt32(write.handle, write.intValue)
                             : instance.setParameter(write.handle, write.floatValue);
      };
      if (!write.state)
      {
        return applyInstance(*impl_->rootInstance);
      }
      return write.state->pool->withInstance(write.instanceId,
          [](void *context, Instance &instance) noexcept -> Result
          {
            return (*static_cast<decltype(applyInstance) *>(context))(instance);
          }, &applyInstance);
    };
    for (auto index = std::size_t{}; index < writes.size(); ++index)
    {
      auto result = apply(writes[index], false);
      if (result != Result::Ok)
      {
        while (index != 0)
        {
          --index;
          (void)apply(writes[index], true);
        }
        return result;
      }
    }
    for (auto index = std::size_t{}; index < curveWrites.size(); ++index)
    {
      auto result = applyCurve(curveWrites[index], false);
      if (result != Result::Ok)
      {
        while (index != 0)
        {
          --index;
          (void)applyCurve(curveWrites[index], true);
        }
        for (auto previous = writes.size(); previous != 0;)
        {
          --previous;
          (void)apply(writes[previous], true);
        }
        return result;
      }
    }
    for (auto &item : staged)
    {
      item.state->parameterOverrides.swap(item.values);
    }
    for (auto &item : curveStaged)
    {
      auto &store = item.state ? item.state->curveOverrides : impl_->rootCurveOverrides;
      store.items.swap(item.values.items);
      store.views.swap(item.values.views);
    }
    return Result::Ok;
  }
  catch (const std::bad_alloc &)
  {
    return Result::InsufficientWork;
  }
}

auto SpawnableHost::setTimeScale(double ratio) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->operationActive || impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (!std::isfinite(ratio) || ratio < 0 || ratio > 1000000) return Result::InvalidArgument;
  impl_->timeScale = ratio;
  return Result::Ok;
}
auto SpawnableHost::cpuRibbonSetTimeScale(double ratio) noexcept -> Result {
  const auto status = cpuRibbonAdvancePreflight();
  if (status != Result::Ok) {
    return status;
  }
  if (!std::isfinite(ratio) || ratio < 0 || ratio > 1000000) {
    return Result::InvalidArgument;
  }
  impl_->timeScale = ratio;
  return Result::Ok;
}
auto SpawnableHost::timeSnapshot() const noexcept -> EffectTimeSnapshot {
  return {impl_->realElapsed, impl_->rootAge, impl_->realFrameDelta, impl_->frameDelta, impl_->timeScale};
}

auto SpawnableHost::dispatchSignal(const std::uint8_t nodeId[16]) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return dispatchSignalImpl(nodeId);
}

auto SpawnableHost::dispatchSignalImpl(const std::uint8_t nodeId[16]) -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (!nodeId || !isNonzero(nodeId)) {
    return Result::InvalidArgument;
  }
  if (!host.started || host.rootEnding || host.rootFinished ||
      host.rootStopped) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto result =
      host.rootInstance->setTimeContext(host.rootAge, host.frameDelta, host.realTimeAt(host.rootAge),
          host.realTimeAt(host.rootAge), host.realFrameDelta);
  if (result == Result::Ok) {
    result = host.lifecycle->validateSignalTime(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.rootInstance->dispatchSignal(nodeId, host.rootAge,
                                               host.options.instructionBudget);
  }
  if (result == Result::Ok) {
    result = host.pump(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.beginAutoEnd(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.notifyOwnerDestroy(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  if (result != Result::Ok) {
    host.failure = result;
  }
  return result;
}

auto SpawnableHost::fireGameSignal(const char *name) -> Result {
  auto &host = *impl_;
  auto reservation = Impl::DirectReservation{host.executionReservation, host.options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (!host.gameIo) {
    return Result::NotReady;
  }
  if (!host.started || host.rootEnding || host.rootFinished ||
      host.rootStopped) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto result =
      host.rootInstance->setTimeContext(host.rootAge, host.frameDelta);
  if (result == Result::Ok) {
    result = host.lifecycle->validateSignalTime(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.gameIo->fireSignal(name, host.rootAge,
                                     host.options.instructionBudget);
  }
  if (result == Result::Ok) {
    result = host.pump(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.beginAutoEnd(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.notifyOwnerDestroy(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  if (result != Result::Ok) {
    host.failure = result;
  }
  return result;
}

auto SpawnableHost::setGameProperty(const char *name, const double *values,
                                    std::size_t width) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return setGamePropertyImpl(name, values, width);
}

auto SpawnableHost::setGamePropertyImpl(const char *name, const double *values,
                                        std::size_t width) -> Result {
  if (impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (impl_->rootForced) return Result::NotReady;
  return impl_->gameIo ? impl_->gameIo->setProperty(name, values, width)
                       : Result::NotReady;
}

auto SpawnableHost::setInstanceProperty(const SpawnableDebugTarget &target,
                                        const char *name, const double *values,
                                        std::size_t width) -> Result {
  auto &host = *impl_;
  auto reservation = Impl::DirectReservation{host.executionReservation, host.options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (host.operationActive || host.strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (!target.hostGeneration || target.hostGeneration != host.debugGeneration ||
      !validScope(target.scope) ||
      target.scope.kind != SpawnableScopeKind::Instance) {
    return Result::InvalidHandle;
  }
  auto state = host.findTemplate(target.scope.containerId);
  if (!state || !host.findInstance(*state, target.scope.instanceId)) {
    return Result::InvalidHandle;
  }
  auto port = ProgramGameIoPort{};
  if (!host.findPort(*state, name, NamedIoKind::InputProperty, port)) {
    return Result::NodeNotFound;
  }
  if (!values || width != port.width) {
    return Result::InvalidValueType;
  }
  auto captures = std::array<GeneratorCapture, 16>{};
  for (auto lane = std::size_t{}; lane < width; ++lane) {
    auto row = width == 16 ? lane / 4 : 0;
    const auto *id = row ? port.additionalNodeIds[row - 1] : port.nodeId;
    std::memcpy(captures[lane].nodeId, id, 16);
    captures[lane].component =
        static_cast<std::uint8_t>(width == 16 ? lane % 4 : lane);
    captures[lane].value = values[lane];
  }
  return state->pool->setLive(target.scope.instanceId, captures.data(), width);
}

auto SpawnableHost::instanceProperty(const SpawnableDebugTarget &target,
                                     const char *name, double values[16],
                                     std::uint8_t &width) -> Result {
  const auto outputStatus = impl_->cpuRibbonOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  if (impl_->operationActive) {
    return Result::Busy;
  }
  if (!values) {
    return Result::InvalidArgument;
  }
  if (!target.hostGeneration ||
      target.hostGeneration != impl_->debugGeneration ||
      !validScope(target.scope) ||
      target.scope.kind != SpawnableScopeKind::Instance) {
    return Result::InvalidHandle;
  }
  auto state = impl_->findTemplate(target.scope.containerId);
  if (!state || !impl_->findInstance(*state, target.scope.instanceId)) {
    return Result::InvalidHandle;
  }
  auto port = ProgramGameIoPort{};
  if (!impl_->findPort(*state, name, NamedIoKind::OutputProperty, port) &&
      !impl_->findPort(*state, name, NamedIoKind::InputProperty, port)) {
    return Result::NodeNotFound;
  }
  auto resultValues = std::array<double, 16>{};
  auto rows = port.width == 16 ? 4u : 1u;
  for (auto row = 0u; row < rows; ++row) {
    auto rowWidth = std::uint8_t{};
    const auto *id = row ? port.additionalNodeIds[row - 1] : port.nodeId;
    auto result = state->pool->value(target.scope.instanceId, id,
                                     resultValues.data() + row * 4, rowWidth);
    if (result != Result::Ok) {
      return result;
    }
    if (rowWidth != (port.width == 16 ? 4 : port.width)) {
      return Result::InvalidValueType;
    }
  }
  std::copy_n(resultValues.data(), port.width, values);
  width = port.width;
  return Result::Ok;
}

auto SpawnableHost::fireInstanceSignal(const SpawnableDebugTarget &target,
                                       const char *name) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->operationActive || impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (!target.hostGeneration ||
      target.hostGeneration != impl_->debugGeneration ||
      !validScope(target.scope) ||
      target.scope.kind != SpawnableScopeKind::Instance) {
    return Result::InvalidHandle;
  }
  auto state = impl_->findTemplate(target.scope.containerId);
  if (!state || !impl_->findInstance(*state, target.scope.instanceId)) {
    return Result::InvalidHandle;
  }
  auto port = ProgramGameIoPort{};
  if (!impl_->findPort(*state, name, NamedIoKind::InputSignal, port)) {
    return Result::NodeNotFound;
  }
  return notifyEndRequestImpl(target.scope, port.nodeId);
}

auto SpawnableHost::instancePortName(const std::uint8_t containerId[16],
                                     std::size_t index,
                                     const char *&name) const noexcept
    -> Result {
  if (!containerId) {
    return Result::InvalidArgument;
  }
  auto state = impl_->findTemplate(containerId);
  if (!state) {
    return Result::InvalidHandle;
  }
  auto port = ProgramGameIoPort{};
  if (!state->program.gameIoPort(index, port)) {
    return Result::InvalidArgument;
  }
  name = port.name;
  return Result::Ok;
}

auto SpawnableHost::setOwnerMatrix(const double *values, std::size_t width)
    -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Transform, false, values, width, converted.data());
  if (result != Result::Ok) return result;
  if (impl_->rootForced) return Result::NotReady;
  return impl_->gameIo ? impl_->gameIo->setOwnerMatrix(converted.data(), width) : Result::NotReady;
}

auto SpawnableHost::setWorldMatrix(const double *values, std::size_t width) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (!values || width != 16) return Result::InvalidArgument;
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Transform, false, values, width, converted.data());
  if (result != Result::Ok) return result;
  for (const auto value : converted) {
    if (!std::isfinite(value)) return Result::InvalidArgument;
  }
  impl_->worldMatrix = converted;
  return Result::Ok;
}

void SpawnableHost::captureWorldFields(world_field::Frame &frame) const {
  const auto &host = *impl_;
  const auto instance = reinterpret_cast<std::uintptr_t>(this);
  if (host.cpuParticles && !host.rootFinished && host.cpuParticles->usesWorldFields())
    host.cpuParticles->captureWorldFields(frame, instance, host.worldMatrix);
  for (const auto &state : host.templates)
    for (const auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesWorldFields())
        child.cpuParticles->captureWorldFields(frame, instance, host.worldMatrix);
}

auto SpawnableHost::usesWorldFields() const noexcept -> bool {
  const auto &host = *impl_;
  if (host.cpuParticles && host.cpuParticles->usesWorldFields()) return true;
  for (const auto &state : host.templates)
    for (const auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesWorldFields()) return true;
  return false;
}

void SpawnableHost::bindWorldFields(world_field::Frame *frame) {
  auto &host = *impl_;
  const auto instance = reinterpret_cast<std::uintptr_t>(this);
  if (host.cpuParticles && host.cpuParticles->usesWorldFields())
    host.cpuParticles->bindWorldFields(frame, instance, host.worldMatrix);
  for (auto &state : host.templates)
    for (auto &child : state->instances)
      if (child.cpuParticles && child.cpuParticles->usesWorldFields())
        child.cpuParticles->bindWorldFields(frame, instance, host.worldMatrix);
}

auto SpawnableHost::setCoordinateBasis(const CoordinateBasis& basis) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->operationActive || impl_->started) return Result::Busy;
  if (!validCoordinateBasis(basis)) return Result::InvalidArgument;
  impl_->coordinateBasis = basis;
  return Result::Ok;
}
auto SpawnableHost::coordinateBasis() const noexcept -> CoordinateBasis { return impl_->coordinateBasis; }
auto SpawnableHost::setGameSpatialProperty(const char* name, SpatialValueKind kind,
    const double* values, std::size_t width) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, kind, false, values, width, converted.data());
  return result == Result::Ok ? setGamePropertyImpl(name, converted.data(), width) : result;
}

auto SpawnableHost::requestNaturalEnd() -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return requestNaturalEndImpl();
}

auto SpawnableHost::cpuRibbonRequestNaturalEnd() -> Result {
  if (impl_->executionReservation.load(std::memory_order_acquire) != Impl::ExecutionReservation::CpuRibbon) {
    return Result::Busy;
  }
  return requestNaturalEndImpl();
}

auto SpawnableHost::requestNaturalEndImpl() -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (!host.started || host.rootStopped) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.rootEnding || host.rootFinished) {
    return Result::Ok;
  }
  auto result = host.lifecycle->requestNaturalEnd();
  if (result == Result::Ok) {
    host.rootEnding = true;
    host.markRootEmissionEnd(host.rootAge);
    result = host.notifyOwnerDestroy(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  if (result != Result::Ok) {
    host.failure = result;
  }
  return result;
}

auto SpawnableHost::stop() -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return stopImpl();
}

auto SpawnableHost::cpuRibbonStop() -> Result {
  if (impl_->executionReservation.load(std::memory_order_acquire) != Impl::ExecutionReservation::CpuRibbon) {
    return Result::Busy;
  }
  return stopImpl();
}

auto SpawnableHost::stopImpl() -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  if (host.topologyContinuation) {
    host.topologyContinuation->cancel();
  }
  host.invalidateTopologyEpoch();
  host.clearTopologyCapture();
  host.clearTopologyCoordinators();
  if (host.rootStopped) {
    return Result::NotReady;
  }
  for (const auto &state : host.templates) {
    auto result = state->pool->reset();
    if (result != Result::Ok) {
      if (host.options.cpuTopologyJournal) {
        host.failure = result;
      }
      return result;
    }
  }
  auto result = host.pump(host.started ? host.rootAge : 0);
  if (result != Result::Ok) {
    if (host.options.cpuTopologyJournal) {
      host.failure = result;
    }
    return result;
  }
  if (host.started && !host.rootFinished) {
    result = host.lifecycle->stop();
    if (result != Result::Ok) {
      if (host.options.cpuTopologyJournal) {
        host.failure = result;
      }
      return result;
    }
  }
  host.scheduledRoutes.clear();
  host.ownerNotices.clear();
  host.discardChildGameEvents({});
  if (host.cpuParticles)
  {
    host.cpuParticles->clear();
  }
  host.rootStopped = true;
  return Result::Ok;
}

auto SpawnableHost::notifyEndRequest(const SpawnableScope &scope,
                                     const std::uint8_t nodeId[16]) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return notifyEndRequestImpl(scope, nodeId);
}

auto SpawnableHost::notifyEndRequestImpl(const SpawnableScope &scope,
                                         const std::uint8_t nodeId[16]) -> Result {
  auto &host = *impl_;
  if (!validScope(scope) || !nodeId || !isNonzero(nodeId)) {
    return Result::InvalidArgument;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  // The existing root signal API owns its own guard and routes actual work.
  if (scope.kind == SpawnableScopeKind::Effect) {
    return dispatchSignalImpl(nodeId);
  }
  if (host.topologyCaptureBlocksExecution()) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (!host.started || host.rootStopped || host.rootFinished) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto state = host.findTemplate(scope.containerId);
  if (!state || !host.findInstance(*state, scope.instanceId)) {
    return Result::InvalidHandle;
  }
  auto result = state->pool->dispatchSignal(
      scope.instanceId, nodeId, host.rootAge, host.options.instructionBudget);
  if (result == Result::Ok) {
    result = host.pump(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.beginAutoEnd(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.notifyOwnerDestroy(host.rootAge);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  if (result == Result::QueueRejected) {
    host.pendingPump = true;
  } else if (result != Result::Ok && result != Result::InvalidHandle &&
             result != Result::InvalidArgument && result != Result::NotReady) {
    host.failure = result;
  }
  return result;
}

auto SpawnableHost::forceTerminate(const SpawnableScope &scope) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  return forceTerminateImpl(scope);
}

auto SpawnableHost::cpuRibbonForceTerminate(const SpawnableScope &scope) -> Result {
  if (impl_->executionReservation.load(std::memory_order_acquire) != Impl::ExecutionReservation::CpuRibbon) {
    return Result::Busy;
  }
  return forceTerminateImpl(scope);
}

auto SpawnableHost::forceTerminateImpl(const SpawnableScope &scope) -> Result {
  auto &host = *impl_;
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  auto operation = OwnerOperation(host.operationActive);
  host.invalidateTopologyEpoch();
  if (host.topologyCaptureToken) {
    if (scope.kind != SpawnableScopeKind::Effect && host.failure == Result::Ok) {
      // The unacknowledged batch may belong to a different surviving scope.
      host.failure = Result::NotReady;
    }
    host.clearTopologyCapture();
  }
  try {
    auto result = host.forceTerminate(scope);
    host.reclaimRetiredTopologyCoordinators();
    if (result != Result::Ok && host.options.cpuTopologyJournal) {
      host.failure = result;
    }
    return result;
  } catch (const std::bad_alloc &) {
    host.reclaimRetiredTopologyCoordinators();
    if (host.options.cpuTopologyJournal) {
      host.failure = Result::InsufficientWork;
    }
    return Result::InsufficientWork;
  } catch (...) {
    host.reclaimRetiredTopologyCoordinators();
    if (host.options.cpuTopologyJournal) {
      host.failure = Result::NotReady;
    }
    return Result::NotReady;
  }
}

auto SpawnableHost::debugGeneration() const noexcept -> std::uint64_t {
  return impl_->debugGeneration;
}

auto SpawnableHost::cpuRibbonCleanupStopped(bool &stopped) const noexcept -> Result {
  stopped = false;
  if (impl_->operationActive) {
    return Result::Busy;
  }
  stopped = impl_->rootStopped;
  return Result::Ok;
}

void SpawnableHost::cpuRibbonSetPublicationBlocked(bool blocked) noexcept {
  auto &host = *impl_;
  if (host.options.cpuTopologyRequireCoordinator) {
    host.cpuRibbonPublicationBlocked = blocked || host.cpuRibbonOutputQuarantined ||
        host.failure != Result::Ok;
  }
}

auto SpawnableHost::cpuRibbonMaintenancePreflight() const noexcept -> Result {
  if (impl_->operationActive) {
    return Result::Busy;
  }
  if (impl_->failure != Result::Ok) {
    return impl_->failure;
  }
  // This is the existing queue retry state, not a joined topology pause.
  // Its scheduler may already have consumed only part of a frame.
  if (impl_->pendingPump) {
    return Result::QueueRejected;
  }
  return Result::Ok;
}

auto SpawnableHost::cpuRibbonAdvancePreflight() const noexcept -> Result {
  auto &host = *impl_;
  if (host.executionReservation.load(std::memory_order_acquire) != Impl::ExecutionReservation::CpuRibbon) {
    return Result::Busy;
  }
  if (host.operationActive || host.cpuRibbonFailOnPending) {
    return Result::Busy;
  }
  if (!host.options.cpuTopologyJournal || !host.options.cpuTopologyRequireCoordinator) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  // Only the exact built-in CPU emitters have known host-local effects.
  // Arbitrary project callbacks or debug hooks can do irreversible external
  // work before a later retirement fails.
  auto builtinCount = std::size_t{};
  const auto *builtins = cpuEmitterNodes(builtinCount);
  const auto untrusted = std::any_of(host.projectDescriptors.begin(),
      host.projectDescriptors.end(), [&](const auto &descriptor) {
        return std::none_of(builtins, builtins + builtinCount, [&](const auto &builtin) {
          return sameCustomNodeDescriptor(builtin, descriptor);
        });
      });
  auto debugAttached = host.executionDebugAttached;
  for (const auto &state : host.templates) {
    for (const auto &instance : state->instances) {
      debugAttached = debugAttached || instance.executionDebugAttached;
    }
  }
  if (untrusted || debugAttached) {
    return Result::UnsupportedBinary;
  }
  return Result::Ok;
}

auto SpawnableHost::cpuRibbonAdvance(double at, double delta,
    CpuRibbonBarrier callback, void *context) -> Result {
  const auto status = cpuRibbonAdvancePreflight();
  if (status != Result::Ok) {
    return status;
  }
  if (!callback || !context) {
    return Result::InvalidArgument;
  }
  auto &host = *impl_;
  struct BarrierRegistration final {
    Impl &host;
    ~BarrierRegistration() {
      host.cpuRibbonAuthorizedSource = nullptr;
      host.cpuRibbonBarrierActive = false;
      host.cpuRibbonBarrierCallback = nullptr;
      host.cpuRibbonBarrierContext = nullptr;
    }
  };
  host.cpuRibbonBarrierCallback = callback;
  host.cpuRibbonBarrierContext = context;
  auto registration = BarrierRegistration{host};
  auto guard = OwnerOperation(host.cpuRibbonFailOnPending);
  return advanceImpl(at, delta, true, false);
}

auto SpawnableHost::cpuRibbonAuthorizeSource(
    const topology::SpawnableCpuRibbonSource *source,
    const SpawnableDebugTarget &target) noexcept -> Result {
  auto &host = *impl_;
  if (!source || !host.operationActive || !host.cpuRibbonFailOnPending ||
      !host.cpuRibbonBarrierActive || host.cpuRibbonAuthorizedSource ||
      target.hostGeneration != host.cpuRibbonBarrierTarget.hostGeneration ||
      target.scope.kind != host.cpuRibbonBarrierTarget.scope.kind ||
      target.scope.instanceId != host.cpuRibbonBarrierTarget.scope.instanceId ||
      !sameId(target.scope.containerId, host.cpuRibbonBarrierTarget.scope.containerId)) {
    return Result::Busy;
  }
  host.cpuRibbonAuthorizedSource = source;
  return Result::Ok;
}

void SpawnableHost::cpuRibbonClearAuthorization() noexcept {
  impl_->cpuRibbonAuthorizedSource = nullptr;
}

auto SpawnableHost::cpuRibbonReclaimRetired(const SpawnableDebugTarget &target,
    bool &retired) noexcept -> Result {
  retired = false;
  auto &host = *impl_;
  if (!host.operationActive || !host.cpuRibbonFailOnPending ||
      !host.cpuRibbonBarrierActive || host.cpuRibbonAuthorizedSource ||
      host.topologyCaptureToken || host.pendingPump) {
    return Result::Busy;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (!validScope(target.scope) || !target.hostGeneration ||
      target.hostGeneration != host.debugGeneration) {
    return Result::InvalidHandle;
  }
  if (target.scope.kind == SpawnableScopeKind::Effect) {
    retired = host.rootFinished || host.rootStopped || host.rootForced;
  } else {
    auto *state = host.findTemplate(target.scope.containerId);
    retired = !state || !host.findInstance(*state, target.scope.instanceId);
  }
  if (retired) {
    host.reclaimRetiredTopologyCoordinators();
  }
  return Result::Ok;
}

auto SpawnableHost::cpuRibbonFailClosed(Result reason) noexcept -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  if (reason == Result::Ok) {
    return Result::InvalidArgument;
  }
  if (!host.options.cpuTopologyRequireCoordinator) {
    return Result::Ok;
  }
  host.cpuRibbonOutputQuarantined = true;
  host.cpuRibbonPublicationBlocked = true;
  if (host.failure == Result::Ok) {
    host.failure = reason;
  }
  host.clearTopologyCapture();
  return host.failure;
}

auto SpawnableHost::cpuTopologyStreams(SpawnableCpuTopologyStream *output,
    std::size_t capacity, std::size_t &written, std::size_t &required) const noexcept -> Result {
  written = 0;
  required = 0;
  if (&written == &required || (capacity && !output)) {
    return Result::InvalidArgument;
  }
  const auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.topologyCaptureToken) {
    return Result::Busy;
  }
  if (!host.options.cpuTopologyJournal || !host.options.cpuTopologyRequireCoordinator || host.pendingPump) {
    return Result::NotReady;
  }
  if (host.rootStopped || host.rootForced) {
    return Result::Ok;
  }
  auto countWorld = [&](const CpuParticleWorld *world) -> Result {
    if (!world) {
      return Result::Ok;
    }
    const auto status = world->lifecycleJournalsStatus();
    if (status != Result::Ok) {
      return status;
    }
    const auto count = world->systemCount();
    if (count > (std::numeric_limits<std::size_t>::max)() - required) {
      return Result::ArithmeticOverflow;
    }
    required += count;
    return Result::Ok;
  };
  if (!host.rootFinished) {
    const auto status = countWorld(host.cpuParticles.get());
    if (status != Result::Ok) {
      required = 0;
      return status;
    }
  }
  for (const auto &state : host.templates) {
    for (const auto &instance : state->instances) {
      const auto status = countWorld(instance.cpuParticles.get());
      if (status != Result::Ok) {
        required = 0;
        return status;
      }
    }
  }
  if (capacity < required) {
    return Result::InsufficientWork;
  }
  auto cursor = std::size_t{};
  auto copyWorld = [&](const CpuParticleWorld *world, const SpawnableScope &scope) {
    if (!world) {
      return;
    }
    for (auto index = std::size_t{}; index < world->systemCount(); ++index) {
      auto &stream = output[cursor++];
      stream = {};
      stream.target = {host.debugGeneration, scope};
      (void)world->systemIdAt(index, stream.systemId);
    }
  };
  if (!host.rootFinished) {
    copyWorld(host.cpuParticles.get(), {});
  }
  for (const auto &state : host.templates) {
    for (const auto &instance : state->instances) {
      auto scope = SpawnableScope{};
      scope.kind = SpawnableScopeKind::Instance;
      std::copy_n(state->data->containerId.data(), 16, scope.containerId);
      scope.instanceId = instance.id;
      copyWorld(instance.cpuParticles.get(), scope);
    }
  }
  written = cursor;
  return Result::Ok;
}

auto SpawnableHost::debugTarget(const SpawnableScope &scope,
                                SpawnableDebugTarget &out) noexcept -> Result {
  out = {};
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  if (scope.kind == SpawnableScopeKind::Effect) {
    if (!impl_->rootInstance || impl_->rootFinished || impl_->rootForced) {
      return Result::NotReady;
    }
  } else {
    auto state = impl_->findTemplate(scope.containerId);
    if (!state || !impl_->findInstance(*state, scope.instanceId)) {
      return Result::InvalidHandle;
    }
  }
  out = {impl_->debugGeneration, scope};
  return Result::Ok;
}

auto SpawnableHost::setDebugHooks(const SpawnableDebugTarget &target,
                                  const ExecutionDebugHooks &hooks) noexcept
    -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) {
    return Result::Busy;
  }
  if (impl_->strictTopologyMutationBlocked()) {
    return Result::Busy;
  }
  if (!target.hostGeneration ||
      target.hostGeneration != impl_->debugGeneration) {
    return Result::InvalidHandle;
  }
  if (!validScope(target.scope)) {
    return Result::InvalidArgument;
  }
  if (target.scope.kind == SpawnableScopeKind::Effect) {
    if (!impl_->rootInstance ||
        (hooks.beforeNode && (impl_->rootFinished || impl_->rootForced))) {
      return Result::NotReady;
    }
    const auto result = impl_->rootInstance->setDebugHooks(hooks);
    if (result == Result::Ok) { impl_->executionDebugAttached = hooks.beforeNode != nullptr; }
    return result;
  }
  auto state = impl_->findTemplate(target.scope.containerId);
  if (!state || !impl_->findInstance(*state, target.scope.instanceId)) {
    return Result::InvalidHandle;
  }
  const auto result = state->pool->setDebugHooks(target.scope.instanceId, hooks);
  if (result == Result::Ok)
  {
      impl_->findInstance(*state, target.scope.instanceId)->executionDebugAttached = hooks.beforeNode != nullptr;
  }
  return result;
}

auto SpawnableHost::rootValue(const std::uint8_t nodeId[16], double out[4],
                              std::uint8_t &width) const -> Result {
  if (!nodeId || !out) {
    return Result::InvalidArgument;
  }
  const auto outputStatus = impl_->cpuRibbonOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  if (impl_->rootForced) {
    return Result::NotReady;
  }
  return impl_->readRoot(nodeId, out, width);
}

auto SpawnableHost::childValue(const std::uint8_t containerId[16],
                               GeneratorInstanceId instanceId,
                               const std::uint8_t nodeId[16], double out[4],
                               std::uint8_t &width) const -> Result {
  if (!containerId || !nodeId || !out) {
    return Result::InvalidArgument;
  }
  const auto outputStatus = impl_->cpuRibbonOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  auto state = impl_->findTemplate(containerId);
  if (!state || !impl_->findInstance(*state, instanceId)) {
    return Result::InvalidHandle;
  }
  return impl_->readChild(*state, instanceId, nodeId, out, width);
}

auto SpawnableHost::scopeEmissionEnd(const SpawnableScope &scope,
                                     double &endTime) const -> Result {
  endTime = 0;
  if (!validScope(scope)) {
    return Result::InvalidArgument;
  }
  auto &host = *impl_;
  const auto outputStatus = host.cpuRibbonOutputStatus();
  if (outputStatus != Result::Ok) {
    return outputStatus;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  auto rootEnd = host.rootEmissionEnd;
  if ((host.rootFinished || host.rootStopped) && !(rootEnd <= host.rootAge)) {
    rootEnd = host.rootAge;
  }
  if (scope.kind == SpawnableScopeKind::Effect) {
    endTime = rootEnd;
    return Result::Ok;
  }
  auto state = host.findTemplate(scope.containerId);
  auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) {
    return Result::InvalidHandle;
  }
  // Mirrors the CPU predicate: a child emits only while at < start + life.
  // A child is not stopped by its owner's natural end; that is authored.
  auto childEnd = instance->start + instance->life;
  if (instance->retiring && !(childEnd <= host.rootAge)) {
    childEnd = host.rootAge;
  }
  // Only a stopped/finished root closes child windows (CPU children keep
  // emitting through a root natural end until their own Life Time).
  if ((host.rootFinished || host.rootStopped) && !(childEnd <= host.rootAge)) {
    childEnd = host.rootAge;
  }
  endTime = childEnd;
  return Result::Ok;
}

auto SpawnableHost::popEvent(SpawnableHostEvent &out) noexcept -> bool {
  auto &host = *impl_;
  // Strict host execution must not let a reentrant callback consume events
  // belonging to an operation that has not completed yet.
  if (host.options.cpuTopologyRequireCoordinator &&
      (host.operationActive || host.failure != Result::Ok || host.cpuRibbonPublicationBlocked)) {
    return false;
  }
  if (!host.eventCount) {
    if (host.pendingForceEventHead >= host.pendingForceEvents.size()) {
      return false;
    }
    out = host.pendingForceEvents[host.pendingForceEventHead++];
    if (host.pendingForceEventHead == host.pendingForceEvents.size()) {
      host.pendingForceEvents.clear();
      host.pendingForceEventHead = 0;
    }
    return true;
  }
  out = host.events[host.eventHead];
  host.eventHead = (host.eventHead + 1) % host.events.size();
  --host.eventCount;
  if (host.eventCount < host.events.size() &&
      host.pendingForceEventHead < host.pendingForceEvents.size()) {
    host.events[(host.eventHead + host.eventCount++) % host.events.size()] =
        host.pendingForceEvents[host.pendingForceEventHead++];
    if (host.pendingForceEventHead == host.pendingForceEvents.size()) {
      host.pendingForceEvents.clear();
      host.pendingForceEventHead = 0;
    }
  }
  return true;
}

auto SpawnableHost::popGameIoEvent(NamedIoEvent &out) noexcept -> bool {
  if (impl_->options.cpuTopologyRequireCoordinator &&
      (impl_->operationActive || impl_->failure != Result::Ok || impl_->cpuRibbonPublicationBlocked)) {
    return false;
  }
  if (impl_->gameIo && impl_->gameIo->popEvent(out)) {
    return true;
  }
  if (!impl_->childGameCount) {
    return false;
  }
  out = impl_->childGameEvents[impl_->childGameHead];
  impl_->childGameHead =
      (impl_->childGameHead + 1) % impl_->childGameEvents.size();
  --impl_->childGameCount;
  return true;
}

auto SpawnableHost::activeCount() const noexcept -> std::size_t {
  return impl_->activeCount();
}

auto SpawnableHost::rootFinished() const noexcept -> bool {
  return impl_->rootFinished;
}

auto SpawnableHost::hasCpuParticleEvents() const noexcept -> bool {
  if (impl_->cpuRibbonOutputStatus() != Result::Ok) {
    return false;
  }
  if (impl_->cpuParticles && impl_->cpuParticles->pendingEventCount() != 0) {
    return true;
  }
  for (const auto &state : impl_->templates) {
    for (const auto &instance : state->instances) {
      if (instance.cpuParticles &&
          instance.cpuParticles->pendingEventCount() != 0) {
        return true;
      }
    }
  }
  return !impl_->retiredCpuEvents.empty();
}

auto SpawnableHost::package() const noexcept -> const SpawnablePackage & {
  return impl_->packageData;
}

SpawnableHost::SpawnableHost(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}
SpawnableHost::~SpawnableHost() = default;

auto SpawnableHost::create(SpawnablePackage package,
                           const SpawnableHostOptions &options,
                           std::unique_ptr<SpawnableHost> &out) -> Result {
  return create(std::move(package), options, nullptr, 0, out);
}

auto SpawnableHost::create(SpawnablePackage package,
                           const SpawnableHostOptions &options,
                           const CustomNodeDescriptor *registry,
                           std::size_t registryCount,
                           std::unique_ptr<SpawnableHost> &out) -> Result {
  out.reset();
  if (registryCount != 0 && registry == nullptr) {
    return Result::InvalidArgument;
  }
  try {
    auto impl = std::make_unique<Impl>(std::move(package), options);
    if (registryCount != 0) {
      if (registryCount > impl->projectDescriptors.max_size()) {
        return Result::InvalidArgument;
      }
      impl->projectDescriptors.assign(registry, registry + registryCount);
    }
    auto result = nextHostGeneration(impl->debugGeneration);
    if (result != Result::Ok) return result;
    result = impl->initialize();
    if (result != Result::Ok) {
      return result;
    }
    impl->configureExecutionSafety();
    out.reset(new SpawnableHost(std::move(impl)));
    return Result::Ok;
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}
} // namespace liberafx
