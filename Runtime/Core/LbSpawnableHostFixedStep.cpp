// #147 (docs/design/time-determinism.md, "Fixed step"): per-step values for engines that dispatch the GPU programs of a
// fixed-step effect once per step.
#include "LbSpawnableHostInternal.h"

namespace liberafx {

using spawnable_host_detail::sameId;

void SpawnableHost::Impl::recordFixedStepValues(std::uint32_t step) {
  fixedStepTimes.push_back(rootAge);
  if (fixedStepWatches.empty()) return;
  auto record = FixedStepValue{};
  record.step = step;
  for (const auto &node : fixedStepWatches) {
    record.node = node;
    record.container = {};
    record.instance = 0;
    if (rootInstance && !rootForced && readRoot(node.data(), record.values.data(), record.width) == Result::Ok) {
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
  return root ? rootValue(nodeId, out, width) : childValue(scope.containerId, scope.instanceId, nodeId, out, width);
}

} // namespace liberafx
