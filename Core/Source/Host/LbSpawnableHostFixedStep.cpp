// #147 (docs/design/time-determinism.md, "Fixed step"): per-step values for engines that dispatch the GPU programs of a
// fixed-step effect once per step. #250: render interpolation between the last two steps.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbJson.h"

namespace liberafx {

using spawnable_host_detail::sameId;

void SpawnableHost::Impl::recordFixedStepValues(std::uint32_t step) {
  fixedStepTimes.push_back(rootScope.age);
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

auto SpawnableHost::watchFixedStepValue(const std::uint8_t nodeId[16]) -> Result {
  if (!nodeId) return Result::InvalidArgument;
  if (impl_->operationActive) return Result::Busy;
  auto node = std::array<std::uint8_t, 16>{};
  std::copy(nodeId, nodeId + 16, node.begin());
  for (const auto &watched : impl_->fixedStepWatches)
    if (watched == node) return Result::Ok;
  impl_->fixedStepWatches.push_back(node);
  return Result::Ok;
}

auto SpawnableHost::fixedStepTime(std::uint32_t step, double &time) const -> Result {
  if (step >= impl_->fixedStepTimes.size()) return Result::InvalidArgument;
  time = impl_->fixedStepTimes[step];
  return Result::Ok;
}

auto SpawnableHost::fixedStepValue(const SpawnableScope &scope, const std::uint8_t nodeId[16], std::uint32_t step,
    double out[4], std::uint8_t &width) const -> Result {
  if (!nodeId || !out) return Result::InvalidArgument;
  if (impl_->packageData.fixedStepRate == 0 || step >= impl_->fixedStepsLast) return Result::InvalidArgument;
  const auto root = scope.kind == SpawnableScopeKind::Effect;
  for (const auto &value : impl_->fixedStepValues) {
    if (value.step != step || !sameId(value.node.data(), nodeId)) continue;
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
    for (auto &instance : state->instances)
      if (instance.cpuParticles) (void)instance.cpuParticles->captureRenderPrevious();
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
auto SpawnableHost::Impl::loadOwnerDrawRows(const std::vector<std::uint8_t> &renderConfiguration, bool &draws) -> Result {
  if (renderConfiguration.empty()) return Result::Ok;
  auto root = json::Value{};
  if (!json::parse(std::string_view(reinterpret_cast<const char *>(renderConfiguration.data()), renderConfiguration.size()), root) ||
      !root.isObject())
    return Result::Ok; // the render configuration's own readers report a bad document
  draws = root.has("cpuParticles") && root["cpuParticles"].isArray() && root["cpuParticles"].size() != 0;
  if (!root.has("ownerDrawRows")) return Result::Ok;
  const auto &groups = root["ownerDrawRows"];
  if (!groups.isArray()) return Result::InvalidBinary;
  for (auto index = std::size_t{}; index < groups.size(); ++index) {
    const auto &rows = groups.at(index);
    if (!rows.isArray() || rows.size() != 4) return Result::InvalidBinary;
    auto group = std::array<std::array<std::uint8_t, 16>, 4>{};
    for (auto row = 0u; row < 4; ++row) {
      const auto text = rows.at(row).string();
      auto digit = 0u;
      for (const auto ch : text) {
        if (ch == '-') continue;
        auto nibble = 0u;
        if (ch >= '0' && ch <= '9') nibble = static_cast<unsigned>(ch - '0');
        else if (ch >= 'a' && ch <= 'f') nibble = static_cast<unsigned>(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') nibble = static_cast<unsigned>(ch - 'A' + 10);
        else return Result::InvalidBinary;
        if (digit >= 32) return Result::InvalidBinary;
        group[row][digit / 2] |= static_cast<std::uint8_t>(nibble << (digit % 2 == 0 ? 4 : 0));
        ++digit;
      }
      if (digit != 32) return Result::InvalidBinary;
    }
    ownerDrawRows.push_back(group);
  }
  return Result::Ok;
}

// #283: C = R_now x R_step^-1, R = the owner relative to the origin O (T(-O) x owner), so C applies to the
// origin-relative Draw Matrix rows. Off (identity, no work) unless the effect has owner-following draws, interpolates
// between fixed steps that have started, and the owner moved since the last step.
void SpawnableHost::Impl::updateOwnerCorrection() noexcept {
  ownerCorrectionActive = false;
  if (ownerDrawRows.empty() || !renderInterpolation || packageData.fixedStepRate == 0 || !fixedStarted) return;
  if (ownerMatrix == stepOwnerMatrix) return;
  auto present = ownerMatrix, step = stepOwnerMatrix;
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
