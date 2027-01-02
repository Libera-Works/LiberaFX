// SpawnableHost inputs: node parameters, time scale, signals, game and instance properties, owner and world matrices.
#include "LbSpawnableHostInternal.h"
#include "LbNamedIoInternal.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/Numbers.h"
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
  if (impl_->operationActive)
  {
    return Result::Busy;
  }
  if (impl_->rootScope.forced || !impl_->rootInstance)
  {
    return Result::NotReady;
  }
  if (count != 0 && !updates)
  {
    return Result::InvalidArgument;
  }
  if (impl_->pauses) impl_->pauses->noteChanges(); // #515
  auto operation = OwnerOperation(impl_->operationActive);
  using TemplateState = Impl::TemplateState;
  struct StagedOverrides final
  {
    TemplateState *state = nullptr;
    std::vector<TemplateState::ParameterOverride> values;
    std::shared_ptr<float[]> constants; // #384: what the group's instances read with these values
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
        staged.push_back({state, state->parameterOverrides, {}});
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
          return write.state ? instance.followInput(write.handle, write.previous) : instance.setParameter(write.handle, write.previous);
        }
        if (write.state && write.state->program.sharesConstants())
        {
          return instance.followInput(write.handle, write.isInt32 ? static_cast<double>(write.intValue) : write.floatValue);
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
    // #384: one edit of the constants for a whole group; its instances follow. Called again it takes the edit back.
    const auto swapConstants = [&]() noexcept
    {
      for (auto &item : staged)
      {
        if (item.state->program.sharesConstants()) item.state->program.takeConstants(item.constants);
      }
    };
    for (auto &item : staged)
    {
      if (!item.state->program.sharesConstants()) continue;
      if (const auto made = item.state->program.makeConstants(item.values.data(), item.values.size(), item.constants); made != Result::Ok)
      {
        return made;
      }
    }
    swapConstants();
    for (auto index = std::size_t{}; index < writes.size(); ++index)
    {
      auto result = apply(writes[index], false);
      if (result != Result::Ok)
      {
        swapConstants();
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
        swapConstants();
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
    // #424: the start value of an Input Property is a parameter of its node in the effect's own graph.
    for (auto index = std::size_t{}, write = std::size_t{}; impl_->gameIo && index < count; ++index)
    {
      const auto &update = updates[index];
      if (update.isCurve || isNonzero(update.containerId.data())) continue;
      while (writes[write].state) ++write;
      const auto &made = writes[write++];
      impl_->gameIo->editProperty(update.nodeId.data(), static_cast<std::uint8_t>(update.component),
          made.isInt32 ? static_cast<double>(made.intValue) : made.floatValue, impl_->parentProgram);
    }
    impl_->packageData.valueNotes->forget(); // #581
    return Result::Ok;
  }
  catch (const std::bad_alloc &)
  {
    return Result::InsufficientWork;
  }
}

auto SpawnableHost::setTimeScale(double ratio) -> Result {
  if (impl_->operationActive) {
    return Result::Busy;
  }
  if (!std::isfinite(ratio) || ratio < 0 || ratio > int(LIBERA_MAX_TIME_SCALE)) return Result::InvalidArgument;
  impl_->timeScale = ratio;
  return Result::Ok;
}
auto SpawnableHost::setValuedSignalFiringsPerFrame(std::uint32_t limit) noexcept -> Result {
  if (impl_->operationActive) return Result::Busy;
  if (!limit || limit > kLbMaxValuedSignalFiringsPerFrame) return Result::InvalidArgument;
  impl_->signalValueLimit = limit;
  return Result::Ok;
}
auto SpawnableHost::valuedSignalFiringsPerFrame() const noexcept -> std::uint32_t {
  return impl_->signalValueLimit;
}
auto SpawnableHost::setSeed(std::uint32_t seed) -> Result {
  if (impl_->operationActive) return Result::Busy;
  impl_->setSeeds(seed, {seed, seed});
  return Result::Ok;
}
auto SpawnableHost::setTrulyRandomSeed(std::uint32_t seed) -> Result {
  if (impl_->operationActive) return Result::Busy;
  impl_->setSeeds(impl_->rootSeed, {seed, impl_->drawnSeeds.shared});
  return Result::Ok;
}
auto SpawnableHost::setSharedSeed(std::uint32_t seed) -> Result {
  if (impl_->operationActive) return Result::Busy;
  impl_->setSeeds(impl_->rootSeed, {impl_->drawnSeeds.trulyRandom, seed});
  return Result::Ok;
}
auto SpawnableHost::systemSeed(const std::uint8_t systemId[16], std::uint32_t instanceSeed) const noexcept -> std::uint32_t {
  auto id = std::array<std::uint8_t, 16>{};
  std::copy_n(systemId, id.size(), id.begin());
  return math::receivedSeed(seedSourceOf(impl_->packageData.systemSeeds, id), instanceSeed, impl_->drawnSeeds);
}
auto SpawnableHost::instanceSeed() const noexcept -> std::uint32_t { return impl_->rootSeed; }
auto SpawnableHost::timeSnapshot() const noexcept -> EffectTimeSnapshot {
  // #147: a fixed-step effect reports the engine's time and delta as real time (what the next advance continues
  // from); effect time and delta are the simulation's.
  // #419: the engine's time, without the warm-up that ran before it.
  if (impl_->packageData.fixedStepRate != 0 && impl_->fixedStarted)
    return {ticks::secondsFromTicks(impl_->engineTicks(impl_->fixedInputTicks)), impl_->rootScope.age, impl_->fixedInputDelta, impl_->frameDelta,
        impl_->timeScale};
  const auto real = impl_->warmedTicks ? ticks::secondsFromTicks(impl_->engineTicks(impl_->realTicks)) : impl_->realElapsed;
  return {real, impl_->rootScope.age, impl_->realFrameDelta, impl_->frameDelta, impl_->timeScale};
}
auto SpawnableHost::fixedStepInfo() const noexcept -> FixedStepInfo {
  const auto rate = impl_->packageData.fixedStepRate;
  if (rate == 0) return {0, 0, 0, impl_->fixedStepsLast, 0}; // those of an Effect Warmup (#562)
  const auto stepTicks = ticks::kLbTicksPerSecond / rate;
  return {ticks::secondsFromTicks(stepTicks),
      static_cast<double>(std::min(impl_->fixedPendingTicks, stepTicks - 1)) / static_cast<double>(stepTicks),
      ticks::secondsFromTicks(impl_->fixedDroppedTicks), impl_->fixedStepsLast, impl_->packageData.fixedStepMaxSteps};
}

auto SpawnableHost::dispatchSignal(const std::uint8_t nodeId[16]) -> Result {
  return dispatchSignalImpl(nodeId);
}

auto SpawnableHost::dispatchSignalImpl(const std::uint8_t nodeId[16]) -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  const auto operation = GraphOperation{host};
  if (!nodeId || !isNonzero(nodeId)) {
    return Result::InvalidArgument;
  }
  if (!host.started || !host.rootScope.takesSignals()) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  // #290: a node the root does not have is the caller's mistake, as a wrong name is in fireGameSignalImpl.
  auto entry = SignalHandle{};
  if (const auto bound = host.rootInstance->bindSignal(nodeId, entry); bound != Result::Ok) {
    return bound;
  }
  auto result =
      host.rootInstance->setTimeContext(host.rootScope.age, host.frameDelta, host.realTimeAt(host.rootScope.age),
          host.realTimeAt(host.rootScope.age), host.realFrameDelta);
  if (result == Result::Ok) {
    result = host.lifecycle->validateSignalTime(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.rootInstance->dispatchSignal(nodeId, host.rootScope.age,
                                               host.options.instructionBudget);
  }
  if (result == Result::Ok) {
    result = host.pump(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootScope.age);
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
  return host.recordOperationResult(result);
}

auto SpawnableHost::fireGameSignal(NameId name) -> Result {
  return fireGameSignal(name, nullptr, 0);
}

auto SpawnableHost::fireGameSignal(NameId name, const double *values,
                                   std::size_t width) -> Result {
  return fireGameSignalImpl(name, values, width);
}

auto SpawnableHost::fireGameSpatialSignal(NameId name, SpatialValueKind kind,
                                          const double *values, std::size_t width) -> Result {
  if (!values || width == 0 || width > 16) return Result::InvalidValueType;
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, kind, false, values, width, converted.data());
  return result == Result::Ok ? fireGameSignalImpl(name, converted.data(), width) : result;
}

auto SpawnableHost::fireGameSignalImpl(NameId name, const double *values,
                                       std::size_t width, std::size_t port) -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
    return Result::Busy;
  }
  const auto operation = GraphOperation{host};
  if (!host.gameIo) {
    return Result::NotReady;
  }
  if (!host.started || !host.rootScope.takesSignals()) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  // #196: a wrong name or value is the caller's mistake: rejected without running anything or failing the effect.
  const auto byName = port == kLbByName;
  if (byName) {
    if (const auto checked = host.gameIo->checkSignal(name, values, width); checked != Result::Ok) return checked;
  }
  if (host.warmupGoesOn) { // #630
    if (host.warmupSignals.size() >= host.options.eventCapacity || (values && width > 16)) return Result::QueueRejected;
    auto waiting = Impl::WaitingSignal{name, {}, values ? width : 0, port};
    if (values) std::copy_n(values, width, waiting.values.begin());
    try { host.warmupSignals.push_back(waiting); }
    catch (const std::bad_alloc &) { return Result::InsufficientWork; }
    return Result::Ok;
  }
  // The last Signal waits for room in the event queue: this one would take its value away.
  if (host.pendingPump && host.gameIo->signalsPending()) return Result::QueueRejected;
  if (values && host.valuedSignalFirings >= host.signalValueLimit) {
    ++host.valuedSignalRejects;
    return Result::QueueRejected;
  }
  auto result =
      host.rootInstance->setTimeContext(host.rootScope.age, host.frameDelta);
  if (result == Result::Ok) {
    result = host.lifecycle->validateSignalTime(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = byName ? host.gameIo->fireSignal(name, values, width, host.rootScope.age, host.options.instructionBudget)
                  : host.gameIo->firePort(port, values, width, host.rootScope.age, host.options.instructionBudget);
    if (result == Result::Ok && values) ++host.valuedSignalFirings;
  }
  if (result == Result::Ok) {
    result = host.pump(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.dispatchScheduled(host.rootScope.age);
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
  return host.recordOperationResult(result);
}

auto SpawnableHost::setGameProperty(NameId name, const double *values,
                                    std::size_t width) -> Result {
  return setGamePropertyImpl(name, values, width);
}

auto SpawnableHost::setGamePropertyImpl(NameId name, const double *values,
                                        std::size_t width) -> Result {
  if (impl_->rootScope.forced) return Result::NotReady;
  return impl_->gameIo ? impl_->gameIo->setProperty(name, values, width)
                       : Result::NotReady;
}

auto SpawnableHost::setGamePropertyAt(std::uint32_t port, const double *values, std::size_t width) -> Result {
  if (impl_->rootScope.forced || !impl_->gameIo) return Result::NotReady;
  return impl_->gameIo->setProperty(port, values, width);
}

auto SpawnableHost::gameProperty(NameId name, double values[16], std::uint8_t &width) const -> Result {
  if (!values) return Result::InvalidArgument;
  if (impl_->rootScope.stopped || !impl_->gameIo) return Result::NotReady;
  return impl_->gameIo->property(name, values, width);
}

auto SpawnableHost::gameValuePort(NameId name) const noexcept -> const NamedIoPort * {
  for (auto index = std::size_t{}; name && impl_->gameIo && index < impl_->gameIoPorts.size(); ++index) {
    const auto &port = impl_->gameIoPorts[index];
    if ((port.kind == NamedIoKind::InputProperty || port.kind == NamedIoKind::OutputProperty) &&
        impl_->gameIo->impl_->names[index] == name) return &port;
  }
  return nullptr;
}

auto SpawnableHost::clearGameProperty(NameId name) -> Result {
  if (impl_->rootScope.forced || !impl_->gameIo) return Result::NotReady;
  return impl_->gameIo->clearProperty(name, impl_->parentProgram);
}

auto SpawnableHost::setStartGameProperty(NameId name, const double *values, std::size_t width) -> Result {
  if (impl_->rootScope.forced || !impl_->gameIo) return Result::NotReady;
  return impl_->gameIo->setStartProperty(name, values, width, impl_->parentProgram);
}

auto SpawnableHost::setInstanceProperty(const SpawnableDebugTarget &target,
                                        NameId name, const double *values,
                                        std::size_t width) -> Result {
  auto &host = *impl_;
  if (host.operationActive) {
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
  // #144 stage 5: a World port is absolute; the child shares the root origin.
  auto relative = std::array<double, 16>{};
  std::copy_n(values, width, relative.data());
  if (port.isWorld) named_io_detail::shiftWorld(relative.data(), width, host.origin.data(), -1.0);
  values = relative.data();
  auto captures = std::array<GeneratorCapture, 16>{};
  for (auto lane = std::size_t{}; lane < width; ++lane) {
    auto row = width == 16 ? lane / 4 : 0;
    const auto *id = row ? port.additionalNodeIds[row - 1] : port.nodeId;
    std::memcpy(captures[lane].nodeId, id, 16);
    captures[lane].component =
        static_cast<std::uint8_t>(width == 16 ? lane % 4 : lane);
    captures[lane].value = values[lane];
  }
  if (auto *const pause = host.pauseOf(target.scope)) host.pauses->noteChange(pause->scopeTag); // #515
  return state->pool->setLive(target.scope.instanceId, captures.data(), width);
}

auto SpawnableHost::instanceProperty(const SpawnableDebugTarget &target,
                                     NameId name, double values[16],
                                     std::uint8_t &width) -> Result {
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
  if (port.isWorld) named_io_detail::shiftWorld(resultValues.data(), port.width, impl_->origin.data(), 1.0);
  std::copy_n(resultValues.data(), port.width, values);
  width = port.width;
  return Result::Ok;
}

auto SpawnableHost::fireInstanceSignal(const SpawnableDebugTarget &target,
                                       NameId name) -> Result {
  return fireInstanceSignal(target, name, nullptr, 0);
}

namespace spawnable_host_detail {
struct SignalValueOverride {
  const ProgramGameIoPort *port;
  const double *values;
};
} // namespace spawnable_host_detail

auto SpawnableHost::fireInstanceSignal(const SpawnableDebugTarget &target,
                                       NameId name, const double *values,
                                       std::size_t width, int spatialKind) -> Result {
  if (impl_->operationActive) {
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
  auto value = ProgramGameIoPort{};
  if (!impl_->findPort(*state, name, NamedIoKind::InputSignal, port, &value)) {
    return Result::NodeNotFound;
  }
  // #196: a valued signal needs exactly its value; a signal without one takes none.
  if (!value.signalValue) {
    if (values || width) return Result::InvalidValueType;
    return notifyEndRequestImpl(target.scope, port.nodeId);
  }
  if (!values || width != value.width) return Result::InvalidValueType;
  if (impl_->valuedSignalFirings >= impl_->signalValueLimit) {
    ++impl_->valuedSignalRejects;
    return Result::QueueRejected;
  }
  auto relative = std::array<double, 16>{};
  if (spatialKind >= 0) {
    if (!hostSpatialKind(static_cast<SpatialValueKind>(spatialKind))) return Result::InvalidArgument;
    const auto converted = convertCoordinates(impl_->coordinateBasis, static_cast<SpatialValueKind>(spatialKind),
                                              false, values, width, relative.data());
    if (converted != Result::Ok) return converted;
  } else {
    std::copy_n(values, width, relative.data());
  }
  for (auto lane = std::size_t{}; lane < width; ++lane) {
    if (!std::isfinite(relative[lane])) return Result::NonFinite;
  }
  // #144 stage 5: a World value is absolute; the child shares the root origin.
  if (value.isWorld) named_io_detail::shiftWorld(relative.data(), width, impl_->origin.data(), -1.0);
  auto captures = std::array<GeneratorCapture, 16>{};
  for (auto lane = std::size_t{}; lane < width; ++lane) {
    const auto row = width == 16 ? lane / 4 : 0;
    const auto *id = row ? value.additionalNodeIds[row - 1] : value.nodeId;
    std::memcpy(captures[lane].nodeId, id, 16);
    captures[lane].component = static_cast<std::uint8_t>(width == 16 ? lane % 4 : lane);
    captures[lane].value = relative[lane];
  }
  auto result = state->pool->setLive(target.scope.instanceId, captures.data(), width);
  // The value also goes straight into the node's evaluated value, so what the signal starts reads it now.
  auto context = spawnable_host_detail::SignalValueOverride{&value, relative.data()};
  if (result == Result::Ok) {
    result = state->pool->withInstance(target.scope.instanceId, [](void *pointer, Instance &instance) noexcept -> Result {
      const auto &write = *static_cast<const spawnable_host_detail::SignalValueOverride *>(pointer);
      const auto rows = write.port->width == 16 ? 4u : 1u;
      for (auto row = 0u; row < rows; ++row) {
        const auto *id = row ? write.port->additionalNodeIds[row - 1] : write.port->nodeId;
        auto handle = ValueHandle{};
        auto status = instance.bindValue(id, handle);
        if (status == Result::Ok) status = instance.overrideValue(handle, write.values + row * 4);
        if (status != Result::Ok) return status;
      }
      return Result::Ok;
    }, &context);
  }
  if (result == Result::Ok) ++impl_->valuedSignalFirings;
  return result == Result::Ok ? notifyEndRequestImpl(target.scope, port.nodeId) : result;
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
  // #144 stage 5: a 3x4 (width 12) or a 4x4 whose row 3 is (0, 0, 0, 1), absolute host coordinates in double.
  if (!values || (width != 12 && width != 16)) return Result::InvalidValueType;
  auto lanes = std::array<double, 16>{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
  std::copy_n(values, width, lanes.data());
  auto converted = std::array<double, 16>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Transform, false, lanes.data(), 16, converted.data());
  if (result != Result::Ok) return result;
  if (impl_->rootScope.forced) return Result::NotReady;
  // The Post Process falloffs use the owner even when no node reads the Owner Matrix (absolute, like the camera).
  impl_->ownerMatrix = converted;
  // The first owner before the start fixes the origin at its translation (decision 2: never rebased), for an
  // effect that reads Owner Matrix; any other effect keeps O at the world origin.
  if (!impl_->originFixed && impl_->readsOwner()) {
    impl_->origin = {converted[3], converted[7], converted[11]};
    const auto fixed = impl_->fixOrigin();
    if (fixed != Result::Ok) return fixed;
  }
  // #283: between fixed steps, owner-following draws move with the owner (updated again after the next advance).
  impl_->updateOwnerCorrection();
  return impl_->gameIo ? impl_->gameIo->setOwnerMatrix(converted.data(), 16) : Result::NotReady;
}

auto SpawnableHost::setOrigin(const double hostPosition[3]) -> Result {
  if (impl_->operationActive) return Result::Busy;
  if (!hostPosition) return Result::InvalidArgument;
  if (impl_->originFixed) return Result::Busy;
  // Only an effect that reads Owner Matrix has its unconnected placements tied to the world identity.
  if (!impl_->readsOwner()) return Result::NotReady;
  auto converted = std::array<double, 3>{};
  const auto result = convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, false, hostPosition, 3,
      converted.data());
  if (result != Result::Ok) return result;
  impl_->origin = converted;
  return impl_->fixOrigin();
}

auto SpawnableHost::origin(double effectOut[3]) const noexcept -> Result {
  if (!effectOut) return Result::InvalidArgument;
  std::copy_n(impl_->origin.data(), 3, effectOut);
  return Result::Ok;
}

auto SpawnableHost::hostOrigin(double hostOut[3]) const noexcept -> Result {
  if (!hostOut) return Result::InvalidArgument;
  return convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, true, impl_->origin.data(), 3, hostOut);
}

auto SpawnableHost::originFixed() const noexcept -> bool {
  return impl_->originFixed;
}

auto SpawnableHost::Impl::instanceMatrix(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                                         double effectOut[16]) -> Result {
  auto *const state = findTemplate(containerId);
  if (!state || !findInstance(*state, instanceId)) return Result::InvalidHandle;
  const auto first = state->data->instanceMatrixInput;
  if (first == kLbNoInstanceMatrix) {
    // Unconnected and unread: the identity, the effect's world origin (not relative to O).
    static constexpr double kLbIdentity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::copy_n(kLbIdentity, 16, effectOut);
    return Result::Ok;
  }
  auto matrix = std::array<double, 16>{};
  for (std::size_t row = 0; row < 4; ++row) {
    auto lanes = std::array<double, 4>{};
    auto width = std::uint8_t{};
    const auto& input = state->data->inputs[first + row];
    const auto result = readChild(*state, instanceId, input.templateNodeId.data(), lanes.data(), width);
    if (result != Result::Ok) return result;
    if (width != 4) return Result::InvalidBinary;
    std::copy(lanes.begin(), lanes.end(), matrix.begin() + static_cast<std::ptrdiff_t>(row * 4));
  }
  // Values inside the effect are relative to O (#144 stage 5): the translation column gets O back, in double.
  for (std::size_t axis = 0; axis < 3; ++axis) matrix[axis * 4 + 3] += origin[axis];
  std::copy(matrix.begin(), matrix.end(), effectOut);
  return Result::Ok;
}

auto SpawnableHost::instanceMatrix(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                                   double effectOut[16]) const -> Result {
  if (!containerId || !effectOut) return Result::InvalidArgument;
  return impl_->instanceMatrix(containerId, instanceId, effectOut);
}

auto SpawnableHost::instancePosition(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                                     double hostOut[3]) const -> Result {
  if (!hostOut) return Result::InvalidArgument;
  auto matrix = std::array<double, 16>{};
  const auto result = instanceMatrix(containerId, instanceId, matrix.data());
  if (result != Result::Ok) return result;
  const double effect[3]{matrix[3], matrix[7], matrix[11]};
  return convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, true, effect, 3, hostOut);
}

} // namespace liberafx
