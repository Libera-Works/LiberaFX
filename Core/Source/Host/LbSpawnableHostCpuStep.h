#pragma once
// One step of a Spawnable instance's CPU particle world inside the host's instance loop (LbSpawnableHostExecution.cpp,
// LbSpawnableHostScope.cpp): what runCpuStep does with it under GeneratorPool::withInstance.
#include "LbSpawnableHostInternal.h"

namespace liberafx::spawnable_host_detail {
struct CpuStep final {
  CpuParticleWorld *world = nullptr;
  double time = 0;
  double frameDelta = 0;
  std::size_t instructionBudget = 0;
  bool emitting = false;
  bool prepare = false;
  bool deliverSignals = false;
  bool advance = true;
  const HostQualitySnapshot *quality = nullptr; // the host's own, as it is when the particles advance
  Result *journalFailure = nullptr;
};

auto runCpuStep(void *context, Instance &instance) noexcept -> Result;
} // namespace liberafx::spawnable_host_detail
