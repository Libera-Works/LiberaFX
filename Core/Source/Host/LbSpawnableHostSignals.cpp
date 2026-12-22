// How a Signal of an owner's graph enters the instances of a Spawnable Group or Effect node in it (#369,
// docs/design/root-as-spawnable.md). A graph's spawns, its Signals to inner groups and its Signals to particles belong to
// the instance that runs, whoever started the Signal: the game, the owner's graph or another instance.
#include "LbSpawnableHostInternal.h"

namespace liberafx {
using namespace spawnable_host_detail;

// Instances without groups and particles of their own need nothing of the host: their Signal goes to the pool directly.
auto SpawnableHost::Impl::connectSignal(SignalInputCallbackContext &callback, TemplateState &target) noexcept -> void {
  callback.pool = target.pool.get();
  callback.ownerTag = &currentOwnerTag;
  if (target.ownsTemplates || !target.cpuCallbacks.empty()) {
    callback.deliver = deliverSignal;
    callback.host = this;
    callback.state = &target;
  }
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
  // enterSignal changes both for each instance; the owner's come back at the end.
  auto ownerContext = OwnerTagOperation(host.currentOwnerTag, ownerTag);
  auto cpuContext = CpuWorldOperation(host.activeCpuParticles, host.activeCpuParticles);
  auto target = SignalTarget{host, state};
  return context.pool->dispatchSignalOwned(context.nodeId.data(), effectTime, 10000, ownerTag, {enterSignal, &target});
}

auto SpawnableHost::Impl::enterSignal(void *context, GeneratorInstanceId id, Instance &) noexcept -> Result {
  auto &target = *static_cast<SignalTarget *>(context);
  auto instance = target.host.findInstance(target.state, id);
  if (!instance) {
    return Result::InvalidHandle;
  }
  target.host.currentOwnerTag = instance->scopeTag;
  target.host.activeCpuParticles = instance->cpuParticles.get();
  return Result::Ok;
}
} // namespace liberafx
