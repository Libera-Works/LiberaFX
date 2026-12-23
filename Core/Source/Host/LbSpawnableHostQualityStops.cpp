// #231 Stop rows of the Quality and LOD table (docs/design/quality-lod.md §8.1). The root render configuration lists
// the rows set to Stop ("simulationStops"); each is stopped at the quality tiers it is off at. Stop follows the
// host's tier only (one value per world, never a view's LOD band), and applies at advance boundaries, so the same tier
// sequence gives bit-identical results.
//
//   "simulationStops": [ { "kind": "spawnable", "container": "<uuid>", "tiers": 4 },
//                        { "kind": "cpu", "container": "<uuid>" (absent: the root), "system": "<uuid>", "tiers": 3 },
//                        { "kind": "gpu", "container": "<uuid>", "system": "<uuid>", "tiers": 1 } ]
//   tiers: bit t = stopped at quality tier t (0 Low .. 4 Cinematic).
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbJson.h"

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace liberafx {

namespace spawnable_host_quality_stops_detail {

inline constexpr std::size_t kLbMaxQualityStops = 4096;

auto hexDigit(char value) noexcept -> int
{
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  return -1;
}

// "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" (or 32 digits) in big-endian byte order, as node ids are stored.
auto parseUuid(std::string_view text, std::array<std::uint8_t, 16> &out) noexcept -> bool
{
  auto nibbles = std::size_t{};
  for (const auto character : text) {
    if (character == '-') continue;
    const auto digit = hexDigit(character);
    if (digit < 0 || nibbles >= 32) return false;
    auto &byte = out[nibbles / 2];
    byte = static_cast<std::uint8_t>(nibbles % 2 == 0 ? digit << 4 : byte | digit);
    ++nibbles;
  }
  return nibbles == 32;
}

} // namespace spawnable_host_quality_stops_detail
using namespace spawnable_host_quality_stops_detail;

auto SpawnableHost::Impl::loadQualityStops(const json::Value &root) -> Result
{
  qualityStops.clear();
  if (!root.isObject() || !root.has("simulationStops")) return Result::Ok;
  const auto &list = root["simulationStops"];
  if (!list.isArray() || list.size() > kLbMaxQualityStops) return Result::InvalidBinary;
  for (auto index = std::size_t{}; index < list.size(); ++index) {
    const auto &item = list.at(index);
    if (!item.isObject()) return Result::InvalidBinary;
    auto stop = QualityStop{};
    const auto kind = item["kind"].string();
    stop.kind = kind == "spawnable" ? 0 : kind == "cpu" ? 1 : kind == "gpu" ? 2 : 255;
    const auto tiers = item["tiers"].integer(-1);
    if (stop.kind == 255 || tiers < 0 || tiers > 31) return Result::InvalidBinary;
    stop.tiers = static_cast<std::uint8_t>(tiers);
    stop.root = !item.has("container");
    if (!stop.root && !parseUuid(item["container"].string(), stop.container)) return Result::InvalidBinary;
    if (stop.kind == 0) {
      auto *state = stop.root ? nullptr : findTemplate(stop.container.data());
      if (!state) return Result::InvalidBinary;
      state->stoppedTiers = stop.tiers;
    } else if (!parseUuid(item["system"].string(), stop.system)) {
      return Result::InvalidBinary;
    }
    qualityStops.push_back(stop);
  }
  // Worlds made before the stops were read: the root's and the templates' prepared ones.
  if (cpuParticles) {
    if (const auto result = configureCpuStops(*cpuParticles, nullptr); result != Result::Ok) return result;
  }
  for (auto &state : templates)
    for (auto &world : state->idleCpuWorlds)
      if (world) {
        if (const auto result = configureCpuStops(*world, state->data->containerId.data()); result != Result::Ok)
          return result;
      }
  return Result::Ok;
}

auto SpawnableHost::Impl::configureCpuStops(CpuParticleWorld &world, const std::uint8_t *container) noexcept -> Result
{
  for (const auto &stop : qualityStops) {
    if (stop.kind != 1 || stop.root != (container == nullptr)) continue;
    if (container && std::memcmp(container, stop.container.data(), 16) != 0) continue;
    if (world.setQualityStops(stop.system.data(), stop.tiers) != Result::Ok) return Result::InvalidBinary;
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::qualityStopTier() const noexcept -> std::uint32_t
{
  if (quality.availability == HostQualityAvailability::Known)
    return std::min<std::uint32_t>(static_cast<std::uint32_t>(quality.tier), 4u);
  return packageDefaultTier ? static_cast<std::uint32_t>(*packageDefaultTier) : 2u;
}

auto SpawnableHost::Impl::applyQualityStops() -> Result
{
  // #233: a budget Stop stops every group and every CPU system of the root (instances end with their groups).
  const auto budgetStopped = currentBudget().state == BudgetState::Stopped;
  if (cpuParticles) cpuParticles->setBudgetStopped(budgetStopped);
  if (qualityStops.empty() && !budgetStopped && templates.empty()) return Result::Ok;
  const auto tier = qualityStopTier();
  const auto ending = InstanceEnd{*this, GoneReason::SwitchedOff};
  for (auto &state : templates) {
    const auto stopped = budgetStopped || ((state->stoppedTiers >> tier) & 1u) != 0;
    const auto starting = stopped && !state->qualityStopped;
    state->qualityStopped = stopped;
    if (!starting) continue;
    // Its running instances end now (with their own children): an ordinary forced stop, no Destroy.
    auto ids = std::vector<GeneratorInstanceId>{};
    ids.reserve(state->instances.size());
    for (const auto &instance : state->instances) ids.push_back(instance.id);
    for (const auto id : ids) {
      if (!findInstance(*state, id)) continue; // ended with an earlier one's subtree
      auto scope = SpawnableScope{};
      scope.kind = SpawnableScopeKind::Instance;
      std::memcpy(scope.containerId, state->data->containerId.data(), 16);
      scope.instanceId = id;
      if (const auto result = forceTerminate(scope); result != Result::Ok) return result;
    }
  }
  return Result::Ok;
}

auto SpawnableHost::gpuSystemStopped(const std::uint8_t *containerId, const std::uint8_t systemId[16]) const noexcept
    -> bool
{
  if (!systemId) return false;
  if (impl_->currentBudget().state == BudgetState::Stopped) return true; // #233
  const auto tier = impl_->qualityStopTier();
  for (const auto &stop : impl_->qualityStops) {
    if (stop.kind != 2 || stop.root != (containerId == nullptr)) continue;
    if (containerId && std::memcmp(containerId, stop.container.data(), 16) != 0) continue;
    if (std::memcmp(systemId, stop.system.data(), 16) == 0) return ((stop.tiers >> tier) & 1u) != 0;
  }
  return false;
}

// #233 (quality-lod.md §8.3): "budget": { "group": "Ambient", "priority": 0, "whenOver": "hide" | "stop" | "never" }.
auto SpawnableHost::Impl::loadBudget(const json::Value &root) -> Result
{
  budgetSettings = {};
  if (!root.isObject() || !root.has("budget")) return Result::Ok;
  const auto &budget = root["budget"];
  if (!budget.isObject()) return Result::InvalidBinary;
  if (budget.has("group")) {
    const auto &group = budget["group"];
    if (!group.isString() || group.string().size() > kLbMaxBudgetGroupName) return Result::InvalidBinary;
    budgetSettings.group = std::string(group.string());
  }
  if (budget.has("priority")) {
    const auto priority = budget["priority"].integer(INT64_MIN);
    if (priority < -1000000 || priority > 1000000) return Result::InvalidBinary;
    budgetSettings.priority = static_cast<std::int32_t>(priority);
  }
  if (budget.has("whenOver")) {
    const auto when = budget["whenOver"].string();
    if (when == "hide") budgetSettings.whenOver = BudgetWhenOver::Hide;
    else if (when == "stop") budgetSettings.whenOver = BudgetWhenOver::Stop;
    else if (when == "never") budgetSettings.whenOver = BudgetWhenOver::Never;
    else return Result::InvalidBinary;
  }
  return Result::Ok;
}

auto SpawnableHost::budgetSettings() const noexcept -> const BudgetSettings & { return impl_->budgetSettings; }

auto SpawnableHost::setBudgetPriority(std::int32_t priority, bool overridePriority) noexcept -> Result
{
  if (overridePriority && (priority < -1000000 || priority > 1000000)) return Result::InvalidArgument;
  impl_->budgetPriorityOverridden = overridePriority;
  impl_->budgetPriorityOverride = overridePriority ? priority : 0;
  return Result::Ok;
}

auto SpawnableHost::Impl::currentBudget() const noexcept -> BudgetReport
{
  auto report = budgetReport;
  if (budgetEpoch && budgetEpoch->load(std::memory_order_relaxed) != budgetEpochSeen) {
    report.state = BudgetState::Run;
    report.reason = BudgetReason::None;
  }
  return report;
}

auto SpawnableHost::budget() const noexcept -> BudgetReport
{
  auto report = impl_->currentBudget();
  report.priority = impl_->budgetPriorityOverridden ? impl_->budgetPriorityOverride : impl_->budgetSettings.priority;
  return report;
}

auto SpawnableHost::budgetHidden() const noexcept -> bool { return impl_->currentBudget().state != BudgetState::Run; }

auto SpawnableHost::applyBudget(const BudgetReport &report, BudgetEpoch epoch) noexcept -> void
{
  impl_->budgetReport = report;
  impl_->budgetEpochSeen = epoch ? epoch->load(std::memory_order_relaxed) : 0;
  impl_->budgetEpoch = std::move(epoch);
}

auto SpawnableHost::budgetCosts() const noexcept -> std::array<std::uint64_t, kLbBudgetCostCount>
{
  const auto &host = *impl_;
  auto costs = std::array<std::uint64_t, kLbBudgetCostCount>{1, 0, host.engineStatistics.gpuCapacity};
  if (host.cpuParticles) costs[1] += host.cpuParticles->liveParticles();
  for (const auto &state : host.templates)
    if (state)
      for (const auto &instance : state->instances)
        if (instance.cpuParticles) costs[1] += instance.cpuParticles->liveParticles();
  return costs;
}

void SpawnableHost::budgetPosition(double hostOut[3]) const noexcept {
  const auto &owner = impl_->ownerMatrix;
  const double effect[3] = {owner[3], owner[7], owner[11]};
  if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, true, effect, 3, hostOut) != Result::Ok)
    hostOut[0] = hostOut[1] = hostOut[2] = 0;
}

} // namespace liberafx
