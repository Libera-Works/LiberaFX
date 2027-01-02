// How a Signal of an owner's graph enters the instances of a Spawnable Group or Effect node in it (#369,
// docs/design/root-as-spawnable.md). A graph's spawns, its Signals to inner groups and its Signals to particles belong to
// the instance that runs, whoever started the Signal: the game, the owner's graph or another instance.
#include "LbSpawnableHostInternal.h"

#include <cstring>

namespace liberafx {
using namespace spawnable_host_detail;

// Instances without groups and particles of their own need nothing of the host: their Signal goes to the pool directly.
auto SpawnableHost::Impl::connectSignal(SignalInputCallbackContext &callback, TemplateState &target) noexcept -> void {
  callback.pool = target.pool.get();
  callback.ownerTag = &currentOwnerTag;
  callback.host = this;
  callback.state = &target;
  callback.pauses = pauses.get();
  if (target.ownsTemplates || !target.cpuCallbacks.empty() || pauses) { // #515: enterSignal notes the change
    callback.deliver = deliverSignal;
  }
}

// The live inputs that read a Signal's value, found once for the host. Such a value is that of a port at the root or in
// the owner instance, an output Property of its particles (#402), or an input of the owner that is one itself; what the
// owner's graph works out from it within the call counts too. An input is left out when its own graph can only use a new
// value at the next evaluation (a node with a state reads it): the instance then has the value from its next step on.
auto SpawnableHost::Impl::findSignalValueInputs() -> Result {
  using Ids = std::vector<std::array<std::uint8_t, 16>>;
  static_assert(sizeof(Ids::value_type) == 16);
  const auto raw = [](const std::array<std::uint8_t, 16> *ids) {
    return reinterpret_cast<const std::uint8_t(*)[16]>(ids);
  };
  const auto portValues = [](const Program &program) {
    auto out = Ids{};
    for (auto index = std::size_t{}; index < program.gameIoPortCount(); ++index) {
      auto port = ProgramGameIoPort{};
      if (!program.gameIoPort(index, port) || !port.signalValue ||
          static_cast<NamedIoKind>(port.kind) != NamedIoKind::InputProperty) {
        continue;
      }
      for (auto row = 0; row < port.nodeCount; ++row) {
        std::memcpy(out.emplace_back().data(), row ? port.additionalNodeIds[row - 1] : port.nodeId, 16);
      }
    }
    return out;
  };
  auto rootValues = portValues(parentProgram);
  if (cpuParticles) {
    cpuParticles->signalValueNodes(rootValues);
  }
  for (auto depth = std::uint8_t{1}; depth <= 12; ++depth) { // an owner before the groups in it
    for (const auto &state : templates) {
      if (state->depth != depth || !state->data->liveInputs || state->data->liveInputs->empty()) {
        continue;
      }
      const auto &parent = state->data->parentContainerId;
      const auto *owner = parent ? findTemplate(parent->data()) : nullptr;
      const auto &program = owner ? owner->program : parentProgram;
      auto sources = owner ? portValues(program) : rootValues;
      if (owner) {
        if (owner->cpuDescriptorWorld) {
          owner->cpuDescriptorWorld->signalValueNodes(sources);
        }
        for (const auto &outer : owner->signalValueInputs) {
          sources.push_back(outer.targetNodeId);
        }
      }
      if (sources.empty()) {
        continue;
      }
      for (const auto &input : *state->data->liveInputs) {
        auto follows = false, unused = false;
        const auto read = program.followsInCall(raw(sources.data()), sources.size(), input.sourceNodeId.data(), follows);
        if (read != Result::Ok && read != Result::UnsupportedBinary) {
          return read;
        }
        if (follows && state->program.followsInCall(raw(&input.targetNodeId), 1, nullptr, unused) == Result::Ok) {
          state->signalValueInputs.push_back(input);
        }
      }
      state->signalValues.reserve(state->signalValueInputs.size() * 4);
    }
  }
  const auto connect = [](SignalInputCallbackContext &callback) {
    if (!static_cast<TemplateState *>(callback.state)->signalValueInputs.empty()) {
      callback.deliver = deliverSignal;
    }
  };
  for (auto &input : signalInputs) {
    connect(input.callback);
  }
  for (const auto &state : templates) {
    for (auto &callback : state->signalCallbacks) {
      connect(callback);
    }
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::readSignalValues(TemplateState &state, std::uint64_t ownerTag) -> Result {
  state.signalValues.clear();
  if (state.signalValueInputs.empty()) {
    return Result::Ok;
  }
  auto owner = static_cast<TemplateState *>(nullptr);
  auto instance = static_cast<InstanceInfo *>(nullptr);
  if (!findScope(ownerTag, owner, instance)) {
    return Result::InvalidHandle;
  }
  for (const auto &input : state.signalValueInputs) {
    double value[4]{};
    auto width = std::uint8_t{};
    // The owner's graph runs right now.
    auto result = owner ? owner->pool->valueInDispatch(instance->id, input.sourceNodeId.data(), value, width, sourcePort(input))
                        : readRoot(input.sourceNodeId.data(), value, width, sourcePort(input));
    if (result == Result::Ok) {
      result = appendCapture(state.signalValues, input, value, width);
    }
    if (result != Result::Ok) {
      return result;
    }
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::deliverSignal(const SignalInputCallbackContext &context, double effectTime,
                                        std::uint64_t ownerTag) noexcept -> Result {
  auto &host = *static_cast<Impl *>(context.host);
  auto &state = *static_cast<TemplateState *>(context.state);
  for (auto &instance : state.instances) { // #264: particles that wait for their group take their step first
    if (instance.ownerTag != ownerTag) {
      continue;
    }
    if (const auto flushed = host.flushCpuStep(instance); flushed != Result::Ok) {
      return flushed;
    }
  }
  if (const auto read = host.readSignalValues(state, ownerTag); read != Result::Ok) {
    return read;
  }
  // enterSignal changes both for each instance; the owner's come back at the end.
  auto ownerContext = OwnerTagOperation(host.currentOwnerTag, ownerTag);
  auto cpuContext = CpuWorldOperation(host.activeCpuParticles, host.activeCpuParticles);
  auto target = SignalTarget{host, state};
  return context.pool->dispatchSignalOwned(context.nodeId.data(), effectTime, 10000, ownerTag,
                                           {enterSignal, &target, state.signalValues.data(), state.signalValues.size()});
}

auto SpawnableHost::Impl::enterSignal(void *context, GeneratorInstanceId id) noexcept -> Result {
  auto &target = *static_cast<SignalTarget *>(context);
  auto instance = target.host.findInstance(target.state, id);
  if (!instance) {
    return Result::InvalidHandle;
  }
  if (target.host.pauses) target.host.pauses->noteChange(instance->scopeTag);
  target.host.currentOwnerTag = instance->scopeTag;
  target.host.activeCpuParticles = instance->cpuParticles.get();
  return Result::Ok;
}
} // namespace liberafx
