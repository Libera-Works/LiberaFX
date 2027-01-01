// #231 Stop rows of the Quality and LOD table (docs/design/quality-lod.md §8.1). The root render configuration lists
// the rows set to Stop (DrawStop in Editor/Assets/Package/Blocks.json); each is stopped at the quality tiers it is off at. Stop follows the
// host's tier only (one value per world, never a view's LOD band), and applies at advance boundaries, so the same tier
// sequence gives bit-identical results. A row is a group (its container), or a CPU or GPU system of a scope (no container: the root);
// a fluid is a GPU system too.
//   tiers: bit t = stopped at quality tier t (0 Low .. 4 Cinematic).
//   offAt: bit l - 1 = stopped at Feature Level l, whatever the tier.
//
// #391 (docs/design/target-renderers.md §12): the Feature Level comes from the renderer that the engine reports
// (setRenderer) and the package's list of renderers with their levels, 1 .. 3.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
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

inline constexpr std::uint8_t kLbEveryTier = 0x1f;

// The package's list of the engine's renderers.
auto rendererLevelList(const blocks::Block &draws, std::vector<RendererLevel> &out) -> Result
{
  out.clear();
  for (const auto &entry : draws.rows(draws.table<blocks::DrawScopeRecord>()[0].featureLevels)) {
    const auto id = draws.text(entry.renderer);
    if (id.empty() || id.size() > SpawnableHost::kLbMaxRendererId || entry.level < 1 || entry.level > 3) return Result::InvalidBinary;
    out.push_back({std::string(id), static_cast<std::uint8_t>(entry.level)});
  }
  return Result::Ok;
}

// The root's render configuration, or null.
auto rootDrawsOf(const SpawnablePackage &package, blocks::Block &block) -> const blocks::DrawScopeRecord *
{
  const auto &bytes = package.rootRenderConfiguration;
  auto message = std::string{};
  if (bytes.empty() || block.open(blocks::kLbDrawBlock, bytes.data(), bytes.size(), message) != blocks::BlockFault::None) return nullptr;
  return block.table<blocks::DrawScopeRecord>().data();
}

auto levelIn(const std::vector<RendererLevel> &levels, std::string_view renderer) noexcept -> std::uint8_t
{
  for (const auto &known : levels)
    if (known.id == renderer) return known.level;
  return 0;
}

} // namespace spawnable_host_quality_stops_detail
using namespace spawnable_host_quality_stops_detail;

auto SpawnableHost::Impl::readQualityStops(const blocks::Block &draws, const SpawnablePackage &package, std::vector<QualityStop> &out)
    -> Result
{
  static_assert(static_cast<int>(blocks::DrawStopKind::Spawnable) == 0 && static_cast<int>(blocks::DrawStopKind::Gpu) == 2);
  for (const auto &item : draws.rows(draws.table<blocks::DrawScopeRecord>()[0].simulationStops)) {
    if (item.tiers > 31 || item.offAt > 7) return Result::InvalidBinary;
    auto stop = QualityStop{};
    stop.kind = static_cast<std::uint8_t>(item.kind);
    stop.tiers = static_cast<std::uint8_t>(item.tiers);
    stop.offAt = static_cast<std::uint8_t>(item.offAt);
    stop.root = item.container == blocks::Id{};
    stop.container = item.container;
    stop.system = item.system;
    if (stop.kind != 0 ? item.system == blocks::Id{} :
        stop.root || std::none_of(package.templates.begin(), package.templates.end(), [&](const auto &group) {
          return group.containerId == stop.container; })) return Result::InvalidBinary;
    out.push_back(stop);
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::readRendererLevels(const blocks::Block &draws, std::vector<RendererLevel> &out) -> Result
{
  return rendererLevelList(draws, out);
}

auto featureLevelOf(const SpawnablePackage &package, std::string_view renderer) -> std::uint8_t
{
  auto block = blocks::Block{};
  auto levels = std::vector<RendererLevel>{};
  if (renderer.empty() || !rootDrawsOf(package, block) || rendererLevelList(block, levels) != Result::Ok) return 0;
  return levelIn(levels, renderer);
}

auto checksRenderer(const SpawnablePackage &package, std::string_view renderer) -> bool
{
  auto block = blocks::Block{};
  const auto *root = renderer.empty() ? nullptr : rootDrawsOf(package, block);
  if (!root) return false;
  const auto list = block.rows(root->checkedRenderers);
  return std::any_of(list.begin(), list.end(), [&](const blocks::DrawCheckedRendererRecord &entry) { return block.text(entry.renderer) == renderer; });
}

auto systemsOffAt(const SpawnablePackage &package, std::string_view kind, std::uint8_t featureLevel)
    -> std::vector<std::array<std::uint8_t, 16>>
{
  auto off = std::vector<std::array<std::uint8_t, 16>>{};
  auto block = blocks::Block{};
  const auto *root = featureLevel == 0 ? nullptr : rootDrawsOf(package, block);
  if (!root) return off;
  const auto wanted = kind == "cpu" ? blocks::DrawStopKind::Cpu : blocks::DrawStopKind::Gpu;
  for (const auto &item : block.rows(root->simulationStops))
    if (item.kind == wanted && ((item.offAt >> (featureLevel - 1)) & 1u) != 0 && item.system != blocks::Id{}) off.push_back(item.system);
  return off;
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
  host.readRadialBlurs();
  return host.configureStops();
}

auto SpawnableHost::featureLevel() const noexcept -> std::uint8_t { return impl_->featureLevel; }

auto SpawnableHost::rendererWarning(bool proceduralRibbonsAreMeshes) const -> std::string
{
  const auto &host = *impl_;
  if (host.rendererLevels.empty() || host.featureLevel != 0)
  {
    // The plan has these readings for the engine's drawing too.
    auto payload = std::shared_ptr<const gpu_payload::ScopePayload>{};
    for (auto scope = std::size_t{}; host.plan && scope < host.plan->scopes(); ++scope)
      if (host.plan->gpu(scope, host.featureLevel, payload) == Result::Ok && payload)
        if (auto text = gpu_payload::ribbonMeshNotice(*payload, proceduralRibbonsAreMeshes); !text.empty()) return text;
    return {};
  }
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
  return impl_->gpuStopped(containerId, systemId);
}

auto SpawnableHost::Impl::gpuStopped(const std::uint8_t *containerId, const std::uint8_t *systemId) const noexcept -> bool
{
  if (!systemId) return false;
  if (currentBudget().state == BudgetState::Stopped) return true; // #233
  const auto tier = qualityStopTier();
  for (const auto &stop : qualityStops) {
    if (stop.kind != 2 || stop.root != (containerId == nullptr)) continue;
    if (containerId && std::memcmp(containerId, stop.container.data(), 16) != 0) continue;
    if (std::memcmp(systemId, stop.system.data(), 16) == 0) return ((stoppedTiersOf(stop) >> tier) & 1u) != 0;
  }
  return false;
}

// #233 (quality-lod.md §8.3): the effect's budget.
auto SpawnableHost::Impl::readBudget(const blocks::Block &draws, BudgetSettings &out) -> Result
{
  static_assert(static_cast<int>(blocks::DrawOverBudget::Never) == static_cast<int>(BudgetWhenOver::Never));
  out = {};
  const auto *budget = draws.row(draws.table<blocks::DrawScopeRecord>()[0].budget);
  if (!budget) return Result::Ok;
  out.group = std::string(draws.text(budget->group));
  if (out.group.size() > kLbMaxBudgetGroupName || budget->priority < -1000000 || budget->priority > 1000000) return Result::InvalidBinary;
  out.priority = budget->priority;
  out.whenOver = static_cast<BudgetWhenOver>(budget->whenOver);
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
