// Finish (#290, docs/design/game-api.md §6): the soft end of an effect, and the values Finish State nodes read.
// Stop (LbSpawnableHostApi.cpp) is another operation: at once, no Owner Destroy, no On Destroy. Neither calls the other.
#include "LbSpawnableHostInternal.h"
#include "LbTicks.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::finish(double seconds) -> Result {
  return finishImpl(seconds);
}

auto SpawnableHost::finishState() const noexcept -> EffectFinishState { return impl_->quality.finish; }

auto SpawnableHost::finishImpl(double seconds) -> Result {
  auto &host = *impl_;
  if (std::isnan(seconds)) {
    return Result::InvalidArgument;
  }
  if (host.operationActive) {
    return Result::Busy;
  }
  const auto operation = GraphOperation{host};
  if (host.rootScope.stopped) {
    return Result::Ok; // #290: already over, nothing to do
  }
  if (!host.started) {
    return Result::NotReady;
  }
  if (host.failure != Result::Ok) {
    return host.failure;
  }
  if (host.rootScope.finished) {
    return Result::Ok;
  }
  const auto timed = seconds >= 0 && std::isfinite(seconds);
  if (host.quality.finish.requested && !timed) {
    return Result::Ok;
  }
  auto result = host.beginFinish(host.rootScope.age, timed ? seconds : std::numeric_limits<double>::infinity(), true);
  if (result == Result::Ok) {
    result = host.notifyOwnerDestroy(host.rootScope.age);
  }
  if (result == Result::Ok) {
    result = host.finishIfQuiescent();
  }
  return host.recordOperationResult(result);
}

// Closes the root's emission and starts its finish clock (Finish and the automatic end). A second call keeps the
// clock; it can only bring the end nearer. requested: the game called Finish, also when the effect already ends by
// itself: from here no child of a GPU event is born, so only what lives now is waited for.
auto SpawnableHost::Impl::beginFinish(double at, double seconds, bool requested) -> Result {
  const auto first = !rootScope.ending;
  if (!rootScope.ending) {
    const auto result = lifecycle->requestNaturalEnd();
    if (result != Result::Ok) {
      return result;
    }
    rootScope.ending = true;
    rootScope.closeEmission(at);
    rootScope.finishStart = at;
  }
  const auto newlyRequested = requested && !quality.finish.requested;
  if (newlyRequested) {
    quality.finish.requested = true;
    rootScope.finishRequestedAt = at;
  }
  if (first || newlyRequested) {
    // How long the root's own particles can still live: Progress runs over it when no time is given. Instances of
    // Spawnable Groups are not counted, and neither are GPU particles without a known longest lifetime.
    const auto gpu = rootGpuLifetime();
    const auto length = std::max(gpu ? gpuEnd(*gpu, rootScope.emittedUntil()) - rootScope.finishStart : 0.0,
        cpuParticles ? at - rootScope.finishStart + cpuParticles->longestRemainingLife() : 0.0);
    rootScope.finishLength = first ? length : std::min(rootScope.finishLength, length);
  }
  if (std::isfinite(seconds)) {
    const auto deadline = ticks::add(at, ticks::snapDuration(seconds));
    const auto firstTime = !std::isfinite(rootScope.deadline);
    if (deadline < rootScope.deadline) {
      rootScope.deadline = deadline;
      const auto length = deadline - rootScope.finishStart;
      rootScope.finishLength = firstTime ? length : std::min(rootScope.finishLength, length);
    }
  }
  return publishFinishState(at);
}

void SpawnableHost::Impl::updateFinishState(double at) noexcept {
  if (!rootScope.ending) {
    return;
  }
  auto &state = quality.finish;
  state.active = true;
  state.time = std::max(0.0, at - rootScope.finishStart);
  state.progress = at >= rootScope.deadline ? 1.0 : rootScope.finishLength > 0 ? std::min(state.time / rootScope.finishLength, 1.0) : 0.0;
}

// Between frames: what runs before the next one (Owner Destroy, On Destroy) already reads that the effect is finishing.
auto SpawnableHost::Impl::publishFinishState(double at) -> Result {
  updateFinishState(at);
  auto result = rootInstance->setHostQuality(quality);
  for (auto &state : templates) {
    for (const auto &instance : state->instances) {
      if (result != Result::Ok) {
        return result;
      }
      result = state->pool->setHostQuality(instance.id, quality);
    }
  }
  return result;
}

auto SpawnableHost::Impl::rootGpuLifetime() const noexcept -> GpuLifetime {
  const auto &data = packageData;
  return data.rootGpu ? GpuLifetime{{data.rootGpuLifetime, data.rootGpuLifetimeKnown, data.rootGpuFinishLifetime,
                                     data.rootGpuFinishLifetimeKnown}}
                      : std::nullopt;
}

// When the last GPU particle of a scope that emitted until emissionEnd is gone, as far as that is known. A scope that
// ends by itself still has the children of GPU events to come; after Finish none is born, so only the particles that
// live at the call count.
auto SpawnableHost::Impl::gpuEnd(const SpawnablePackageGpuLifetime &life, double emissionEnd) const noexcept -> double {
  const auto all = emissionEnd + life.seconds;
  if (!quality.finish.requested) {
    return all;
  }
  const auto living = std::max(rootScope.finishRequestedAt, emissionEnd) + life.finishSeconds;
  return life.known ? std::min(all, living) : living;
}

// Whether the scope of this tag is owned by `scope`, directly or through others. The root owns every instance.
auto SpawnableHost::Impl::isWithin(std::uint64_t scopeTag, const ScopeRecord &scope) noexcept -> bool {
  while (scope.scopeTag && scopeTag != scope.scopeTag) {
    auto state = static_cast<TemplateState *>(nullptr);
    auto instance = static_cast<InstanceInfo *>(nullptr);
    if (!scopeTag || !findScope(scopeTag, state, instance)) {
      return false;
    }
    scopeTag = instance->ownerTag;
  }
  return true;
}

// Whether a running instance inside the scope keeps it from ending by itself: one that emits without end, or one that
// can still start something through its Destroy or a Signal (a launch whose end starts the loop; until then the scope
// also takes Signals). A group with an Owner Destroy does not lead on: the scope's own end is what it listens to.
auto SpawnableHost::Impl::childrenKeep(const ScopeRecord &scope) noexcept -> bool {
  for (const auto &state : templates) {
    const auto listens = state->data->lifecycle && state->data->lifecycle->ownerDestroyNodeId;
    const auto leadsOn = state->leadsOn && !listens;
    if (!leadsOn && !state->data->dynamicEmissionKeepAlive) {
      continue;
    }
    for (const auto &item : state->instances) {
      if ((leadsOn || !item.ending) && item.trailEnd < 0 && isWithin(item.ownerTag, scope)) {
        return true;
      }
    }
  }
  if (pauses && holdsWithin(scope)) { // #515: it has not come to its end
    return true;
  }
  return std::any_of(scheduledRoutes.begin(), scheduledRoutes.end(),
                     [&](const auto &route) { return isWithin(route.ownerTag, scope); });
}

// GPU particles, which the CPU cannot count: they are waited for as long as they can live. Without a known bound only
// the time given to Finish keeps them.
auto SpawnableHost::Impl::waitsForGpu(const GpuLifetime &life, double emissionEnd) const noexcept -> bool {
  if (life && !life->finishKnown && std::isfinite(rootScope.deadline)) {
    return rootScope.age < rootScope.deadline;
  }
  return life && rootScope.age < gpuEnd(*life, emissionEnd);
}

// #654 (docs/design/shared-trail.md): an instance whose Destroy is out stays only to be drawn, as long as the longest Trail of
// its particles. For its owner, for the game and for its group it is gone from here on.
void SpawnableHost::Impl::beginTrail(TemplateState &state, InstanceInfo &instance) noexcept {
  auto *ownerState = static_cast<TemplateState *>(nullptr);
  auto *owner = static_cast<InstanceInfo *>(nullptr);
  if (instance.ownerTag && findScope(instance.ownerTag, ownerState, owner)) {
    --owner->children;
  }
  instance.trailEnd = ticks::add(rootScope.age, state.data->trailSeconds);
  tellGone(instance, instanceEnd);
  instance.sent = false;
}

// The engines let go of it only now: their Destroy waited for this.
auto SpawnableHost::Impl::endTrail(TemplateState &state, InstanceInfo &instance) -> Result {
  const auto result = state.pool->finalize(instance.id);
  if (result != Result::Ok) {
    return result;
  }
  instance.left = true;
  return appendEvent(SpawnableHostEventKind::Destroy, state.data->containerId.data(), instance.id, rootScope.age, instance.retirementSeed);
}

// A Trail never costs a spawn: when the group is at its limit, the oldest ones go at once.
auto SpawnableHost::Impl::makeRoom(TemplateState &state, std::size_t spawns) -> Result {
  if (!spawns || !trailsOf(state)) {
    return Result::Ok;
  }
  for (auto &instance : state.instances) {
    if (state.pool->activeCount() + spawns <= state.pool->limit(false)) {
      break;
    }
    if (instance.trailEnd < 0 || instance.left) {
      continue;
    }
    const auto result = endTrail(state, instance);
    if (result == Result::QueueRejected) {
      break; // the spawn finds the same full queue
    }
    if (result != Result::Ok) {
      return result;
    }
  }
  return Result::Ok;
}

// Asked when On Destroy is done: the effect's own Trails from then on, and those of its instances.
auto SpawnableHost::Impl::waitsForTrails() noexcept -> bool {
  if (packageData.rootTrailSeconds > 0 && rootScope.trailEnd < 0) {
    rootScope.trailEnd = ticks::add(rootScope.age, packageData.rootTrailSeconds);
  }
  return rootScope.age < rootScope.trailEnd ||
         std::any_of(templates.begin(), templates.end(), [](const auto &state) { return trailsOf(*state) != 0; });
}

// Ends every instance of every group in this call: a Stop event each, after what the event queue holds, and no Destroy.
// It cannot fail: neither a full queue nor a group whose particles still live keeps an instance.
void SpawnableHost::Impl::dropInstances(double at) noexcept {
  struct Drop final { Impl &host; TemplateState &state; double at; };
  for (auto &state : templates) {
    auto drop = Drop{*this, *state, at};
    (void)state->pool->dropAll([](void *context, GeneratorInstanceId id, std::uint64_t seed) noexcept {
      auto &item = *static_cast<Drop *>(context);
      if (!item.host.findInstance(item.state, id)) {
        return; // its Spawn was never announced
      }
      item.host.appendLastEvent(SpawnableHostEventKind::Stop, item.state.data->containerId.data(), id, item.at, seed);
    }, &drop);
    for (auto &instance : state->instances) {
      (void)recycleCpuWorld(*state, instance);
      tellGone(instance, GoneReason::Stopped);
    }
    state->instances.clear();
  }
}

// The time given to Finish is over: what is still left ends without a natural Destroy of its own. Instances leave as
// Stop events, so Signals they already sent still reach the game (a Force would take them back). That includes one
// whose Life Time is over and whose particles still live: its Destroy (natural) had not fired, and does not.
auto SpawnableHost::Impl::dropRemainingWork() -> Result {
  auto result = runCpuGroup();
  if (result == Result::Ok) {
    result = pump(rootScope.age);
  }
  if (result != Result::Ok || rootScope.forced) {
    return result;
  }
  dropInstances(rootScope.age);
  scheduledRoutes.clear();
  if (cpuParticles) {
    cpuParticles->clear();
  }
  return lifecycle->dropPending();
}
} // namespace liberafx
