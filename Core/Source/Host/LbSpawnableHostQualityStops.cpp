// #231 Stop rows of the Quality and LOD table (docs/design/quality-lod.md §8.1). The root render configuration lists
// the rows set to Stop ("simulationStops"); each is stopped at the quality tiers it is off at. Stop follows the
// host's tier only (one value per world, never a view's LOD band), and applies at advance boundaries, so the same tier
// sequence gives bit-identical results.
//
//   "simulationStops": [ { "kind": "spawnable", "container": "<uuid>", "tiers": 4 },
//                        { "kind": "cpu", "container": "<uuid>" (absent: the root), "system": "<uuid>", "tiers": 3 },
//                        { "kind": "gpu", "container": "<uuid>", "system": "<uuid>", "tiers": 1 },
//                        { "kind": "screen", "system": "<uuid>", "tiers": 1 } ]
//   A fluid is of the kind "gpu" too.
//   A Post Process Screen has nothing to stop: postProcessEntries leaves it out. It is always of the root.
//   tiers: bit t = stopped at quality tier t (0 Low .. 4 Cinematic).
//   "offAt" (absent: 0): bit l - 1 = stopped at Feature Level l, whatever the tier.
//
// #391 (docs/design/target-renderers.md §12): the Feature Level comes from the renderer that the engine reports
// (setRenderer) and the package's list "featureLevels": { "<renderer id>": 1 .. 3 }.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbJson.h"

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx {

namespace spawnable_host_quality_stops_detail {

inline constexpr std::size_t kLbMaxQualityStops = 4096;
inline constexpr std::size_t kLbMaxRendererLevels = 64;
inline constexpr std::uint8_t kLbEveryTier = 0x1f;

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

// The package's list of the engine's renderers.
auto readRendererLevels(const json::Value &root, std::vector<RendererLevel> &out) -> Result
{
  out.clear();
  if (!root.isObject() || !root.has("featureLevels")) return Result::Ok;
  const auto &list = root["featureLevels"];
  if (!list.isObject() || list.size() == 0 || list.size() > kLbMaxRendererLevels) return Result::InvalidBinary;
  for (const auto &[id, value] : list.members()) {
    const auto level = value.integer(0);
    if (id.empty() || id.size() > SpawnableHost::kLbMaxRendererId || level < 1 || level > 3) return Result::InvalidBinary;
    out.push_back({std::string(id), static_cast<std::uint8_t>(level)});
  }
  return Result::Ok;
}

auto levelIn(const std::vector<RendererLevel> &levels, std::string_view renderer) noexcept -> std::uint8_t
{
  for (const auto &known : levels)
    if (known.id == renderer) return known.level;
  return 0;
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
    stop.kind = kind == "spawnable" ? 0 : kind == "cpu" ? 1 : kind == "gpu" ? 2 : kind == "screen" ? 3 : 255;
    const auto tiers = item["tiers"].integer(-1);
    const auto offAt = item.has("offAt") ? item["offAt"].integer(-1) : 0;
    if (stop.kind == 255 || tiers < 0 || tiers > 31 || offAt < 0 || offAt > 7) return Result::InvalidBinary;
    stop.tiers = static_cast<std::uint8_t>(tiers);
    stop.offAt = static_cast<std::uint8_t>(offAt);
    stop.root = !item.has("container");
    if (!stop.root && !parseUuid(item["container"].string(), stop.container)) return Result::InvalidBinary;
    if (stop.kind == 0) {
      if (stop.root || !findTemplate(stop.container.data())) return Result::InvalidBinary;
    } else if ((stop.kind == 3 && !stop.root) || !parseUuid(item["system"].string(), stop.system)) {
      return Result::InvalidBinary;
    }
    qualityStops.push_back(stop);
  }
  return configureStops();
}

auto SpawnableHost::Impl::loadRendererLevels(const json::Value &root) -> Result
{
  return readRendererLevels(root, rendererLevels);
}

auto featureLevelOf(const SpawnablePackage &package, std::string_view renderer) -> std::uint8_t
{
  const auto &bytes = package.rootRenderConfiguration;
  const auto text = std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  auto levels = std::vector<RendererLevel>{};
  auto root = json::Value{};
  if (renderer.empty() || text.find("\"featureLevels\"") == std::string_view::npos || !json::parse(text, root) ||
      readRendererLevels(root, levels) != Result::Ok)
    return 0;
  return levelIn(levels, renderer);
}

auto checksRenderer(const SpawnablePackage &package, std::string_view renderer) -> bool
{
  const auto &bytes = package.rootRenderConfiguration;
  const auto text = std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  auto root = json::Value{};
  if (text.find("\"checkedRenderers\"") == std::string_view::npos || !json::parse(text, root)) return false;
  const auto &list = root["checkedRenderers"].items();
  return std::any_of(list.begin(), list.end(), [&](const json::Value &id) { return id.string() == renderer && !renderer.empty(); });
}

auto systemsOffAt(const SpawnablePackage &package, std::string_view kind, std::uint8_t featureLevel)
    -> std::vector<std::array<std::uint8_t, 16>>
{
  const auto &bytes = package.rootRenderConfiguration;
  const auto text = std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  auto off = std::vector<std::array<std::uint8_t, 16>>{};
  auto root = json::Value{};
  if (featureLevel == 0 || text.find("\"simulationStops\"") == std::string_view::npos || !json::parse(text, root)) return off;
  for (const auto &item : root["simulationStops"].items())
    if (auto id = std::array<std::uint8_t, 16>{}; item["kind"].string() == kind &&
        ((item["offAt"].integer() >> (featureLevel - 1)) & 1) != 0 && parseUuid(item["system"].string(), id))
      off.push_back(id);
  return off;
}

// A Screen is a pair of ports: its values, whose node id names it in simulationStops, and its control rows.
auto drawsScreen(const SpawnablePackage &package, std::uint8_t featureLevel) -> bool
{
  const auto off = systemsOffAt(package, "screen", featureLevel);
  auto values = true;
  for (const auto &port : package.gameIoPorts) {
    if (port.kind != static_cast<std::uint8_t>(NamedIoKind::PostProcess)) continue;
    if (values && std::find(off.begin(), off.end(), port.nodeId) == off.end()) return true;
    values = !values;
  }
  return false;
}

auto SpawnableHost::Impl::stoppedTiersOf(const QualityStop &stop) const noexcept -> std::uint8_t
{
  return featureLevel != 0 && ((stop.offAt >> (featureLevel - 1)) & 1u) != 0 ? kLbEveryTier : stop.tiers;
}

auto SpawnableHost::Impl::configureStops() noexcept -> Result
{
  if (qualityStops.empty()) return Result::Ok;
  for (const auto &stop : qualityStops)
    if (stop.kind == 0)
      if (auto *state = findTemplate(stop.container.data())) state->stoppedTiers = stoppedTiersOf(stop);
  if (cpuParticles) {
    if (const auto result = configureCpuStops(*cpuParticles, nullptr); result != Result::Ok) return result;
  }
  for (auto &state : templates) {
    const auto *container = state->data->containerId.data();
    // The prepared worlds, and with a change of renderer while playing those of the live instances.
    for (auto &world : state->idleCpuWorlds)
      if (world) {
        if (const auto result = configureCpuStops(*world, container); result != Result::Ok) return result;
      }
    for (auto &instance : state->instances)
      if (instance.cpuParticles) {
        if (const auto result = configureCpuStops(*instance.cpuParticles, container); result != Result::Ok) return result;
      }
  }
  return Result::Ok;
}

auto SpawnableHost::setRenderer(std::string_view id) -> Result
{
  if (id.empty() || id.size() > kLbMaxRendererId) return Result::InvalidArgument;
  auto &host = *impl_;
  if (host.renderer == id) return Result::Ok;
  host.renderer = std::string(id);
  const auto level = levelIn(host.rendererLevels, id);
  if (level == host.featureLevel) return Result::Ok;
  host.featureLevel = level;
  return host.configureStops();
}

auto SpawnableHost::featureLevel() const noexcept -> std::uint8_t { return impl_->featureLevel; }

auto SpawnableHost::rendererWarning() const -> std::string
{
  const auto &host = *impl_;
  if (host.rendererLevels.empty() || host.featureLevel != 0) return {};
  auto known = std::string{};
  for (const auto &entry : host.rendererLevels) known += (known.empty() ? "" : ", ") + entry.id;
  return (host.renderer.empty() ? std::string("No renderer was reported")
                                : "The renderer \"" + host.renderer + "\" is not in the effect's list") +
         ", so nothing is switched off for a Feature Level. The effect knows: " + known + ".";
}

auto SpawnableHost::Impl::configureCpuStops(CpuParticleWorld &world, const std::uint8_t *container) noexcept -> Result
{
  for (const auto &stop : qualityStops) {
    if (stop.kind != 1 || stop.root != (container == nullptr)) continue;
    if (container && std::memcmp(container, stop.container.data(), 16) != 0) continue;
    if (world.setQualityStops(stop.system.data(), stoppedTiersOf(stop)) != Result::Ok) return Result::InvalidBinary;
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
    if (std::memcmp(systemId, stop.system.data(), 16) == 0) return ((impl_->stoppedTiersOf(stop) >> tier) & 1u) != 0;
  }
  return false;
}

auto SpawnableHost::Impl::screenOff(const std::uint8_t node[16]) const noexcept -> bool
{
  for (const auto &stop : qualityStops)
    if (stop.kind == 3 && std::memcmp(node, stop.system.data(), 16) == 0) return ((stoppedTiersOf(stop) >> qualityStopTier()) & 1u) != 0;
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
