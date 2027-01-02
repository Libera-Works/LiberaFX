#pragma once

#include "LbTicks.h"
#include "liberafx/engine/Host/LbGeneratorPool.h"

#include <algorithm>
#include <cstdint>
#include <vector>

// #515 (docs/design/effect-node.md, "Pause from the graph"): the running instances of groups whose Paused pin has a wire, and all
// that they own. A host without such a wire has no PausedGroups, and an instance of another group has no entry.
//
// The host keeps one clock. What stands still is the instance's own time: while it is held, its start moves on with the clock, so its
// age, its Delays and its Life Time stay where they are. What its graph and its particles read as effect time is the host's time less
// `standing`, so nothing in them learns of the pause.
namespace liberafx::spawnable_host_detail {
struct PausedGroups final {
  struct Step final {
    std::uint64_t standing = 0; // ticks, after the step
    std::uint64_t moved = 0;    // how much of it the step brought
  };
  struct Entry final {
    std::uint64_t scopeTag = 0, ownerTag = 0;
    GeneratorInstanceId id = 0;
    std::uint32_t group = 0;    // its template
    std::uint64_t standing = 0; // ticks that its effect time is behind the host's
    double realStanding = 0;    // the same of the real time, in seconds
    std::uint64_t picture = 0;  // ScopePause::picture
    std::uint64_t recorded = 0; // `standing` after the last recorded step
    std::vector<Step> steps;    // of the last advance: fixed steps, or those of an Effect Warmup
    bool held = false;          // its own Paused is on, or its owner is held
    bool changed = true;        // something of it may look different from the last frame
    bool jumped = false;        // what it gets from its owner changed while it stood: set by the release, read by what it owns
    bool birthsJumped = false;  // the same, until the next births of its GPU systems
    bool gpuRested = false;     // the same, until the next GPU frame
  };
  // Sorted by scopeTag. Tags only grow, so an owner comes before what it owns.
  std::vector<Entry> entries;
  std::vector<std::uint64_t> refreshed; // the owners whose values are those of this frame already (updatePauses)
  double realAt = 0;                    // the real time up to which the entries have stood
  std::uint64_t lastPicture = 0;

  void clear() noexcept {
    entries.clear();
    realAt = 0;
  }
  auto find(std::uint64_t scopeTag) noexcept -> Entry * {
    const auto at = std::lower_bound(entries.begin(), entries.end(), scopeTag,
                                     [](const Entry &entry, std::uint64_t tag) { return entry.scopeTag < tag; });
    return at != entries.end() && at->scopeTag == scopeTag ? &*at : nullptr;
  }
  auto held(std::uint64_t scopeTag) noexcept -> bool {
    const auto *const entry = find(scopeTag);
    return entry && entry->held;
  }
  // The effect time that a scope reads when the host's is `at`, and back.
  static auto contentTime(const Entry *entry, double at) noexcept -> double {
    if (!entry || entry->standing == 0) return at;
    const auto now = ticks::ticksFromGridSeconds(at);
    return ticks::secondsFromTicks(now - std::min(now, entry->standing));
  }
  auto contentTime(std::uint64_t scopeTag, double at) noexcept -> double { return contentTime(find(scopeTag), at); }
  auto hostTime(std::uint64_t scopeTag, double content) noexcept -> double {
    const auto *const entry = find(scopeTag);
    if (!entry || entry->standing == 0) return content;
    return ticks::secondsFromTicks(ticks::ticksFromGridSeconds(content) + entry->standing);
  }
  // A Signal or the game wrote into it.
  void noteChange(std::uint64_t scopeTag) noexcept {
    if (auto *const entry = find(scopeTag)) {
      entry->changed = true;
      entry->picture = 0;
    }
  }
  void noteChanges() noexcept {
    for (auto &entry : entries) {
      entry.changed = true;
      entry.picture = 0;
    }
  }
};
} // namespace liberafx::spawnable_host_detail
