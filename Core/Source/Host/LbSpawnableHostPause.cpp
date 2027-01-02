// #515 (docs/design/effect-node.md, "Pause from the graph"): one placed effect, or one Spawnable Group, stands still while its Paused
// pin is on, as an effect does that the game pauses. Every part of a frame asks the pins first (updatePauses); the time of that part
// then passes what is held by (standStill).
#include "LbSpawnableHostInternal.h"

#include <algorithm>
#include <cmath>

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::Impl::pauseOf(const SpawnableScope &scope) noexcept -> PausedGroups::Entry * {
  if (!pauses || scope.kind != SpawnableScopeKind::Instance) return nullptr;
  const auto state = findTemplate(scope.containerId);
  const auto instance = state ? findInstance(*state, scope.instanceId) : nullptr;
  return instance ? pauses->find(instance->scopeTag) : nullptr;
}

// A new instance of a group with a wired Paused, or one whose owner has an entry. It starts also while it is held: then it stands.
void SpawnableHost::Impl::addPause(const TemplateState &state, const InstanceInfo &instance) {
  const auto *const above = pauses->find(instance.ownerTag);
  if (!above && !state.data->pausedBy) return;
  auto entry = PausedGroups::Entry{};
  entry.scopeTag = instance.scopeTag;
  entry.ownerTag = instance.ownerTag;
  entry.id = instance.id;
  entry.group = static_cast<std::uint32_t>(indexOf(state));
  if (above) {
    entry.standing = entry.recorded = above->standing;
    entry.realStanding = above->realStanding;
    entry.held = above->held;
  }
  pauses->entries.push_back(std::move(entry)); // the newest tag is the highest
}

// What the game gave since the last frame counts in this one, as when it pauses the effect itself. The pure nodes of the owner take
// it; nothing with a state runs, and no Signal.
auto SpawnableHost::Impl::refreshOwner(std::uint64_t ownerTag) -> Result {
  auto &done = pauses->refreshed;
  if (std::find(done.begin(), done.end(), ownerTag) != done.end()) return Result::Ok;
  done.push_back(ownerTag);
  const auto at = rootScope.age;
  if (!ownerTag) {
    const auto real = realTimeAt(at);
    const auto result = rootInstance->setTimeContext(at, frameDelta, real, real, realFrameDelta);
    return result == Result::Ok ? rootInstance->refreshTimeContext() : result;
  }
  auto state = static_cast<TemplateState *>(nullptr);
  auto instance = static_cast<InstanceInfo *>(nullptr);
  if (!findScope(ownerTag, state, instance) || !state || instance->frozen || pauses->held(ownerTag)) return Result::Ok;
  auto result = refreshOwner(instance->ownerTag);
  if (result == Result::Ok) result = applyCaptures(*state, instance->id, state->data->liveInputs, true, instance->ownerTag);
  if (result != Result::Ok) return result;
  auto frame = timesOf(*instance, at);
  return state->pool->withInstance(instance->id, [](void *context, Instance &graph) noexcept -> Result {
    const auto &now = *static_cast<const GeneratorPool::InstanceFrame *>(context);
    const auto status = graph.setTimeContext(now.effectTime, now.frameDelta, now.realEffectTime, now.realInstanceAge, now.realFrameDelta);
    return status == Result::Ok ? graph.refreshTimeContext() : status;
  }, &frame);
}

// Whether the owner's Paused value is on. An owner that is over holds nothing: what it left plays to its end, or it would never end.
auto SpawnableHost::Impl::readPaused(const TemplateState &state, std::uint64_t ownerTag, bool first, bool &on) -> Result {
  on = false;
  auto owner = static_cast<TemplateState *>(nullptr);
  auto instance = static_cast<InstanceInfo *>(nullptr);
  if (!findScope(ownerTag, owner, instance) || (owner ? instance->ending : rootScope.ending)) return Result::Ok;
  auto result = first ? refreshOwner(ownerTag) : Result::Ok;
  double values[4]{};
  auto width = std::uint8_t{};
  const auto &source = *state.data->pausedBy;
  if (result == Result::Ok) result = readOwner(ownerTag, nullptr, source.nodeId.data(), values, width, source.component);
  on = result == Result::Ok && width != 0 && values[0] != 0;
  return result;
}

// Whether what an instance gets from its owner is not what it had when it stopped.
auto SpawnableHost::Impl::livesDiffer(TemplateState &state, const InstanceInfo &instance, bool &differ) -> Result {
  differ = false;
  const auto &inputs = state.data->liveInputs;
  if (instance.frozen || !inputs || inputs->empty()) return Result::Ok;
  const auto result = readCaptures(*inputs, instance.ownerTag);
  if (result != Result::Ok) return result;
  differ = state.pool->liveDiffers(instance.id, captureScratch.data(), captureScratch.size());
  return Result::Ok;
}

// A start that waits for the end of one of its groups (a Delay of the Destroy route) is taken out of the queue while its scope is
// held, and comes back with what was left of its time.
auto SpawnableHost::Impl::holdRoutes(std::uint64_t ownerTag, bool hold) -> Result {
  for (auto &route : scheduledRoutes) {
    if (route.ownerTag != ownerTag || route.held == hold) continue;
    const auto result = hold ? lifecycle->cancelScheduled(route.token) : lifecycle->schedule(route.due, route.token);
    if (result != Result::Ok) return result;
    route.held = hold;
  }
  return Result::Ok;
}

// At the beginning of a part of a frame, for that whole part. first: of the frame, when the game may have given new values.
auto SpawnableHost::Impl::updatePauses(bool first) -> Result {
  auto &list = *pauses;
  list.refreshed.clear();
  auto &entries = list.entries;
  entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto &entry) {
    const auto *const instance = findInstance(*templates[entry.group], entry.id);
    return !instance || instance->scopeTag != entry.scopeTag;
  }), entries.end());
  for (auto &entry : entries) { // owners come first
    auto &state = *templates[entry.group];
    auto &instance = *findInstance(state, entry.id);
    const auto *const above = list.find(entry.ownerTag);
    auto held = above && above->held;
    if (!held && state.data->pausedBy) {
      if (const auto result = readPaused(state, entry.ownerTag, first, held); result != Result::Ok) return result;
    }
    entry.jumped = false;
    if (entry.held && !held) {
      // Where its emitters went meanwhile is no way for births. If nothing of its owner changed, they are spread as always.
      entry.jumped = above && above->jumped;
      if (!entry.jumped) {
        if (const auto result = livesDiffer(state, instance, entry.jumped); result != Result::Ok) return result;
      }
      if (entry.jumped) {
        entry.birthsJumped = entry.gpuRested = true;
        if (instance.cpuParticles) instance.cpuParticles->noteEmitterRest();
      }
      if (const auto result = holdRoutes(entry.scopeTag, false); result != Result::Ok) return result;
    }
    entry.held = held;
    if (held) {
      if (const auto result = holdRoutes(entry.scopeTag, true); result != Result::Ok) return result;
    } else {
      entry.changed = true;
      entry.picture = 0;
    }
  }
  return Result::Ok;
}

// The clock goes on to `next`, and what is held stays at its own time: everything in it that is a time of the host moves on as well.
void SpawnableHost::Impl::standStill(double next) noexcept {
  const auto moved = ticks::elapsedSeconds(next, rootScope.age);
  standStillInRealTime(realTimeAt(next));
  for (auto &entry : pauses->entries) {
    if (!entry.held) continue;
    auto &state = *templates[entry.group];
    auto *const instance = findInstance(state, entry.id);
    if (!instance) continue;
    entry.standing += ticks::ticksFromGridSeconds(moved);
    instance->start = ticks::add(instance->start, moved);
    instance->fieldStart = ticks::add(instance->fieldStart, moved);
    if (std::isfinite(instance->idleSince)) instance->idleSince = ticks::add(instance->idleSince, moved);
    if (instance->trailEnd >= 0) instance->trailEnd = ticks::add(instance->trailEnd, moved); // #654: a Trail on its way out stands still too
    if (instance->signalDue > 0) instance->signalDue = ticks::add(instance->signalDue, moved);
    state.pool->moveStart(entry.id, moved);
  }
  for (auto &route : scheduledRoutes)
    if (route.held) route.due = ticks::add(route.due, moved);
}

// The real time goes on also where the effect time does not (a time scale of 0).
void SpawnableHost::Impl::standStillInRealTime(double real) noexcept {
  const auto moved = ticks::elapsedSeconds(real, pauses->realAt);
  pauses->realAt = real;
  if (!(moved > 0)) return;
  for (auto &entry : pauses->entries) {
    auto *const instance = entry.held ? findInstance(*templates[entry.group], entry.id) : nullptr;
    if (!instance) continue;
    entry.realStanding = ticks::add(entry.realStanding, moved);
    instance->realStart = ticks::add(instance->realStart, moved);
  }
}

auto SpawnableHost::Impl::holdsWithin(const ScopeRecord &scope) noexcept -> bool {
  return std::any_of(pauses->entries.begin(), pauses->entries.end(), [&](const auto &entry) {
    const auto *const instance = entry.held ? findInstance(*templates[entry.group], entry.id) : nullptr;
    return instance && instance->trailEnd < 0 && isWithin(entry.ownerTag, scope); // #654: nobody waits for a Trail
  });
}

// Before an advance: from here on, what changes changes for the next drawn frame. With render interpolation the picture also moves
// between two steps, so there captureRenderPrevious says when it has come to rest.
void SpawnableHost::Impl::beginPictures() noexcept {
  if (packageData.fixedStepRate != 0 && renderInterpolation) return;
  for (auto &entry : pauses->entries) entry.changed = false;
}

void SpawnableHost::Impl::endPictures() noexcept {
  for (auto &entry : pauses->entries) {
    if (!entry.held || entry.changed) entry.picture = 0;
    else if (entry.picture == 0) entry.picture = ++pauses->lastPicture;
  }
}

// The standing after each recorded step, for the GPU programs that run these steps later (gpuStep).
void SpawnableHost::Impl::recordPauses(std::uint32_t step) {
  for (auto &entry : pauses->entries) {
    entry.steps.resize(step, {entry.standing, 0}); // before its first one it had not begun
    entry.steps.push_back({entry.standing, entry.standing - entry.recorded});
    entry.recorded = entry.standing;
  }
}

auto SpawnableHost::scopePause(const SpawnableScope &scope) const noexcept -> ScopePause {
  const auto *const entry = impl_->pauseOf(scope);
  if (!entry) return {};
  const auto *const instance = impl_->findInstance(*impl_->templates[entry->group], entry->id);
  return {true, instance->start, entry->held && !entry->changed ? entry->picture : 0,
          ticks::secondsFromTicks(entry->standing - entry->recorded)};
}
} // namespace liberafx
