#pragma once

#include "LbTicks.h"
#include <cstdint>
#include <limits>

// #369 (docs/design/root-as-spawnable.md): the life of one scope. The effect's root and every instance of a Spawnable
// Group or Effect node have the same record, so what may happen in a scope is asked of the record, not of the place.
namespace liberafx::spawnable_host_detail {
struct ScopeRecord {
  double start = 0;                                      // effect time
  double life = std::numeric_limits<double>::infinity(); // infinite: no Life Time
  std::uint64_t ownerTag = 0;                            // the owner's scopeTag; 0 is the root
  std::uint64_t scopeTag = 0;
  bool ending = false;  // its Life Time is over, it was asked to end, or it is idle: nothing new is emitted
  bool endSent = false; // On Destroy of the root, Destroy (natural) of an instance: once
  // An instance that is over leaves its list, so only the root keeps these.
  bool finished = false;
  bool stopped = false; // Stop or Force: no end Signal
  bool forced = false;
  // Where the root's automatic end differs from an instance's until stage R4 of the design.
  bool waitsForChildren = true; // for every group it owns that still runs; the root only for one that can lead on
  bool waitsForGpu = false;     // for its GPU particles

  auto lifeEnd() const noexcept -> double {
    return life == std::numeric_limits<double>::infinity() ? life : ticks::add(start, life);
  }
  auto emitsAt(double now) const noexcept -> bool { return !ending && now < lifeEnd(); }
  auto ended() const noexcept -> bool { return finished || stopped; }
  auto takesSignals() const noexcept -> bool { return !ending && !ended(); }
  // Until when an instance emits, asked at effect time `now` (its CPU step: only while now < lifeEnd()).
  auto emitsUntil(double now) const noexcept -> double { return ending ? closedAt(lifeEnd(), now) : lifeEnd(); }
  static auto closedAt(double end, double now) noexcept -> double { return end <= now ? end : now; }
};

// What only the root has: its own clock (instances are timed by it) and the times of Finish and the automatic end.
struct RootScopeRecord final : ScopeRecord {
  RootScopeRecord() noexcept {
    waitsForChildren = false;
    waitsForGpu = true;
  }
  double age = 0;
  // Effect time at which the root stopped creating particles (Finish or the automatic end); +infinity while emitting.
  // Read by GPU adapters.
  double emissionEnd = std::numeric_limits<double>::infinity();
  // #290: from when on the root itself had nothing left to emit while it waited to end by itself; +infinity before.
  double idleSince = std::numeric_limits<double>::infinity();
  // #290: when Finish was called, the latest end it was given, and what Progress runs over (0: not known).
  double finishStart = 0;
  double finishRequestedAt = 0; // when the game called it; finishStart is earlier if the effect already ended by itself
  double deadline = std::numeric_limits<double>::infinity();
  double finishLength = 0;

  void closeEmission(double at) noexcept {
    if (ending && !(emissionEnd <= at)) emissionEnd = at;
  }
  auto timeOver() const noexcept -> bool { return ending && age >= deadline; }
  auto emitsUntilNow() const noexcept -> double { return ended() ? closedAt(emissionEnd, age) : emissionEnd; }
};
} // namespace liberafx::spawnable_host_detail
