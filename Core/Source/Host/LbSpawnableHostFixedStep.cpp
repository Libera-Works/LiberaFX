// #147 (docs/design/time-determinism.md, "Fixed step"): per-step values for engines that dispatch the GPU programs of a
// fixed-step effect once per step. #250: render interpolation between the last two steps.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

namespace liberafx {

using spawnable_host_detail::sameId;

void SpawnableHost::Impl::clearFixedSteps() noexcept {
  fixedStepsLast = 0;
  fixedSteps.clear();
  fixedStepValues.clear();
  stepFieldCount = stepFieldWords = 0;
  if (!pauses) return;
  for (auto &entry : pauses->entries) { // #515
    entry.steps.clear();
    entry.recorded = entry.standing;
  }
}

void SpawnableHost::Impl::recordStepFields(std::uint32_t step) {
  const auto keep = [&](const std::array<std::uint8_t, 16> &container, GeneratorInstanceId instance, const CpuParticleWorld *world) {
    if (!world || world->gpuFieldData().empty()) return;
    const auto &words = world->gpuFieldData();
    for (auto index = stepFieldCount; index-- > 0;) {
      const auto &before = stepFields[index];
      if (before.instance != instance || before.container != container) continue;
      if (before.words == words) return;
      break;
    }
    if (stepFieldWords + words.size() > kLbStepFieldWords) return;
    if (stepFieldCount == stepFields.size()) stepFields.emplace_back();
    auto &kept = stepFields[stepFieldCount++];
    kept.container = container;
    kept.instance = instance;
    kept.step = step;
    kept.words.assign(words.begin(), words.end());
    stepFieldWords += words.size();
  };
  keep({}, 0, cpuParticles.get());
  for (const auto &state : templates)
    if (state)
      for (const auto &instance : state->instances) keep(state->data->containerId, instance.id, instance.cpuParticles.get());
}

void SpawnableHost::Impl::recordFixedStep(double delta) {
  const auto step = fixedStepsLast++;
  fixedSteps.push_back({rootScope.age, delta, wayShare, fixedStepValues.size()});
  if (pauses) recordPauses(step);
  if (fixedStepWatches.empty()) return;
  auto record = FixedStepValue{};
  record.step = step;
  for (const auto &node : fixedStepWatches) {
    record.node = node;
    record.container = {};
    record.instance = 0;
    if (rootInstance && !rootScope.forced && readRoot(node.data(), record.values.data(), record.width) == Result::Ok) {
      fixedStepValues.push_back(record);
      continue;
    }
    for (auto &state : templates) {
      for (const auto &instance : state->instances) {
        if (readChild(*state, instance.id, node.data(), record.values.data(), record.width) != Result::Ok) break;
        std::copy(state->data->containerId.begin(), state->data->containerId.end(), record.container.begin());
        record.instance = instance.id;
        fixedStepValues.push_back(record);
      }
    }
  }
}

auto SpawnableHost::gpuStep(const SpawnableScope &scope, std::uint32_t step, GpuStep &out) const -> Result {
  out = {};
  if (step >= impl_->fixedSteps.size()) return Result::InvalidArgument;
  auto ran = impl_->fixedSteps[step];
  auto stood = false;
  if (const auto *const pause = impl_->pauseOf(scope); pause && step < pause->steps.size()) { // #515
    // As the scope stands now: the time it stood since this step counts as passed before it, so that its age then is right.
    const auto &then = pause->steps[step];
    ran.time = ticks::secondsFromTicks(ticks::ticksFromGridSeconds(ran.time) + (pause->standing - then.standing));
    if (then.moved != 0) {
      const auto length = ticks::ticksFromGridSeconds(ran.delta);
      stood = length != 0 && length <= then.moved;
      ran.delta = ticks::secondsFromTicks(length - std::min(length, then.moved));
    }
  }
  out.time = ran.time;
  out.wayShare = ran.wayShare;
  out.fluids = !impl_->warmSteps || (step + 1 == impl_->fixedSteps.size() && !impl_->warmupGoesOn);
  auto start = 0.0;
  if (scope.kind == SpawnableScopeKind::Instance) {
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    // One that is over emits nothing; its particles live on.
    start = instance ? instance->start : -std::numeric_limits<double>::infinity();
  }
  if (ran.time < start || stood) return Result::Ok;
  out.runs = true;
  out.delta = std::min(ran.delta, ran.time - start);
  auto window = host::EmissionWindow{};
  const auto result = host::scopeEmissionWindow(*this, scope, ran.time - out.delta, start, ran.time, window);
  out.emissionOpen = window.open;
  out.emissionSeconds = window.seconds;
  return result;
}
auto SpawnableHost::fixedStepValue(const SpawnableScope &scope, const std::uint8_t nodeId[16], std::uint32_t step,
    double out[4], std::uint8_t &width) const -> Result {
  if (!nodeId || !out) return Result::InvalidArgument;
  if (step >= impl_->fixedStepsLast) return Result::InvalidArgument;
  const auto root = scope.kind == SpawnableScopeKind::Effect;
  const auto &steps = impl_->fixedSteps;
  const auto end = step + 1 < steps.size() ? steps[step + 1].firstValue : impl_->fixedStepValues.size();
  for (auto index = steps[step].firstValue; index < end; ++index) {
    const auto &value = impl_->fixedStepValues[index];
    if (!sameId(value.node.data(), nodeId)) continue;
    if (root ? value.instance != 0
             : value.instance != scope.instanceId || !sameId(value.container.data(), scope.containerId))
      continue;
    std::copy(value.values.begin(), value.values.end(), out);
    width = value.width;
    return Result::Ok;
  }
  // Not recorded: the value as the last step left it (never the #283 owner correction, which is for drawing).
  if (root) return impl_->rootScope.forced ? Result::NotReady : impl_->readRoot(nodeId, out, width);
  auto state = impl_->findTemplate(scope.containerId);
  if (!state || !impl_->findInstance(*state, scope.instanceId)) return Result::InvalidHandle;
  return impl_->readChild(*state, scope.instanceId, nodeId, out, width);
}

// #250: the alpha the CPU render readers mix by; 1 (the last step as it is) unless this fixed-step effect interpolates.
auto SpawnableHost::Impl::renderBlend() const noexcept -> double {
  if (!renderInterpolation || packageData.fixedStepRate == 0 || !fixedStarted) return 1;
  const auto stepTicks = ticks::kLbTicksPerSecond / packageData.fixedStepRate;
  return static_cast<double>(std::min(fixedPendingTicks, stepTicks - 1)) / static_cast<double>(stepTicks);
}

// Every CPU particle world of the host (root and live children). Out of memory drops the copy: those particles then
// draw their last step, and the simulation is untouched.
void SpawnableHost::Impl::captureRenderPrevious() noexcept {
  if (cpuParticles) (void)cpuParticles->captureRenderPrevious();
  for (auto &state : templates) {
    if (!state) continue;
    for (auto &instance : state->instances) {
      if (auto *const pause = pauses ? pauses->find(instance.scopeTag) : nullptr) { // #515: once, then both are the same
        if (!std::exchange(pause->changed, false)) continue;
      }
      if (instance.cpuParticles) (void)instance.cpuParticles->captureRenderPrevious();
    }
  }
}

void SpawnableHost::Impl::dropRenderPrevious() noexcept {
  if (cpuParticles) cpuParticles->dropRenderPrevious();
  for (auto &state : templates) {
    if (!state) continue;
    for (auto &instance : state->instances)
      if (instance.cpuParticles) instance.cpuParticles->dropRenderPrevious();
    for (auto &world : state->idleCpuWorlds)
      if (world) world->dropRenderPrevious();
  }
}

auto SpawnableHost::setRenderInterpolation(bool on) noexcept -> Result {
  if (impl_->operationActive) return Result::Busy;
  if (impl_->renderInterpolation == on) return Result::Ok;
  impl_->renderInterpolation = on;
  if (!on) impl_->dropRenderPrevious();
  impl_->updateOwnerCorrection();
  return Result::Ok;
}

auto SpawnableHost::renderInterpolation() const noexcept -> bool { return impl_->renderInterpolation; }

auto SpawnableHost::renderBlend() const noexcept -> double { return impl_->renderBlend(); }

// #283: every scope's "ownerDrawRows" (render configuration): groups of four Draw Matrix row node ids.
auto SpawnableHost::Impl::readScopeFacts(const blocks::Block &draws, RenderFacts &facts, ScopeFacts &scope) -> Result {
  const auto &root = draws.table<blocks::DrawScopeRecord>()[0];
  scope.draws = root.renderers.count != 0;
  loadGpuBirths(draws, scope.births);
  for (const auto &renderer : draws.rows(root.renderers)) scope.radialBlurs = scope.radialBlurs || renderer.kind == blocks::DrawKind::RadialBlur;
  const auto input = [&scope](const auto &node) {
    if (std::find(scope.gpuInputs.begin(), scope.gpuInputs.end(), node) == scope.gpuInputs.end()) scope.gpuInputs.push_back(node);
  };
  for (const auto &burst : draws.rows(root.burstTriggers)) {
    input(burst.countNodeId);
    input(burst.valueNodeId);
  }
  for (const auto &rate : draws.rows(root.spawnRates)) input(rate.sourceNodeId);
  for (const auto &matrix : draws.rows(root.emitterTransforms))
    for (const auto &row : matrix.rows) input(row);
  for (const auto &jump : draws.rows(root.discontinuity))
    for (const auto &row : jump.rows) input(row);
  for (const auto &group : draws.rows(root.ownerDrawRows)) facts.ownerDrawRows.push_back(group.rows);
  return Result::Ok;
}

// #283: C = R_now x R_step^-1, R = the owner relative to the origin O (T(-O) x owner), so C applies to the
// origin-relative Draw Matrix rows. Off (identity, no work) unless the effect has owner-following draws, interpolates
// between fixed steps that have started, and the owner moved since the last step.
void SpawnableHost::Impl::updateOwnerCorrection() noexcept {
  ownerCorrectionActive = false;
  if (ownerDrawRows.empty() || !renderInterpolation || packageData.fixedStepRate == 0 || !fixedStarted) return;
  auto present = ownerWay ? ownerWay->owner : ownerMatrix, step = stepOwnerMatrix; // #632: while the steps run, ownerMatrix is that of a step
  if (present == step) return;
  for (auto axis = 0u; axis < 3; ++axis) {
    present[axis * 4 + 3] -= origin[axis];
    step[axis * 4 + 3] -= origin[axis];
  }
  auto inverse = world_field::Matrix{};
  if (!world_field::invert(step, inverse)) return; // a degenerate owner: draw as the last step left it
  ownerCorrection = world_field::multiply(present, inverse);
  ownerCorrectionActive = true;
}

} // namespace liberafx
