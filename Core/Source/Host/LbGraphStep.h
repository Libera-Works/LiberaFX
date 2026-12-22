#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <cstddef>

// #369: one evaluation of a scope's graph on the calling thread. The effect's root (EffectLifecycle) and an instance
// (GeneratorPool) take the same step; each keeps its own clock, queue and state around it.
namespace liberafx::graph_step {
inline auto runInline(void *, Job job, void *context) noexcept -> bool {
  job(context);
  return true;
}

// accepted: the instance took the update. One it refused did nothing and may be asked again.
inline auto update(Instance &instance, double time, bool &accepted) noexcept -> Result {
  const auto result = instance.updateAsync(time, runInline, nullptr);
  accepted = result == Result::Ok;
  return accepted ? instance.result() : result;
}
} // namespace liberafx::graph_step
