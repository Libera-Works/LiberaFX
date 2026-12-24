#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Fields/LbParticleField.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <new>

// Particle Field (#120, docs/design/field-kinds.md §10.6): grids GPU particle systems gathered on the GPU (shader SDK
// module GpuFieldGather) and the engine read back asynchronously, 2-3 frames late. The next advance hands them to the
// Particle Field rows they belong to; the fixed-point sums of several instances simply add.
namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::setParticleFieldSource(std::uint32_t source, std::uint32_t field, const std::uint32_t *dims,
                                           const std::uint32_t *cells) -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  auto found = std::find_if(host.particleFieldSources.begin(), host.particleFieldSources.end(),
                            [&](const auto &item) { return item->source == source; });
  if (!dims || !cells) {
    if (found != host.particleFieldSources.end()) host.particleFieldSources.erase(found);
    return Result::Ok;
  }
  auto total = std::size_t{1};
  for (auto axis = 0; axis < 3; ++axis) {
    if (dims[axis] < 1 || dims[axis] > particle_field::kLbMaxAxisCells) return Result::InvalidArgument;
    total *= dims[axis];
  }
  if (total > particle_field::kLbMaxCells || field >= 256) return Result::InvalidArgument;
  try {
    auto grid = std::make_shared<world_field::ParticleGrid>();
    grid->field = field;
    grid->dims = {dims[0], dims[1], dims[2]};
    grid->cells.assign(cells, cells + total * particle_field::kLbWordsPerCell);
    if (found == host.particleFieldSources.end()) {
      host.particleFieldSources.push_back(std::make_unique<Impl::ParticleFieldSource>());
      found = std::prev(host.particleFieldSources.end());
      (*found)->source = source;
    }
    // A binding of the last frame may still hold the previous grid: replace the pointer, never the data.
    (*found)->grid = std::move(grid);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

bool SpawnableHost::particleFieldSourceCollected(std::uint32_t source) const noexcept {
  for (const auto &item : impl_->particleFieldSources)
    if (item->source == source) return item->collected;
  return false;
}

auto SpawnableHost::setFieldSourceScope(FieldSourceKind kind, std::uint32_t source, const SpawnableScope &scope) -> Result {
  auto &host = *impl_;
  if (!validScope(scope)) return Result::InvalidArgument;
  if (host.operationActive) return Result::Busy;
  const auto of = [source](auto &sources) -> Impl::FieldSourceScope * {
    for (auto &item : sources)
      if (item->source == source) return &item->scope;
    return nullptr;
  };
  auto *const target = kind == FieldSourceKind::GpuPoints ? of(host.gpuFieldSources)
                       : kind == FieldSourceKind::Fluid   ? of(host.fluidFieldSources)
                                                          : of(host.particleFieldSources);
  if (!target) return Result::NotReady; // not registered yet
  auto effect = std::uint64_t{}, tag = std::uint64_t{};
  if (scope.kind == SpawnableScopeKind::Instance) {
    const auto state = host.findTemplate(scope.containerId);
    const auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
    if (!instance) return Result::InvalidHandle;
    effect = instance->fieldEffect;
    tag = instance->scopeTag;
  }
  *target = {effect, tag, true};
  return Result::Ok;
}

auto SpawnableHost::fieldOrigin(const SpawnableScope &scope, double out[3]) const noexcept -> Result {
  auto &host = *impl_;
  if (!out || !validScope(scope)) return Result::InvalidArgument;
  if (host.operationActive) return Result::Busy;
  std::fill_n(out, 3, 0.0);
  if (scope.kind == SpawnableScopeKind::Effect) return Result::Ok;
  const auto state = host.findTemplate(scope.containerId);
  const auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) return Result::InvalidHandle;
  if (instance->fieldEffect != 0)
    for (std::size_t axis = 0; axis < 3; ++axis) out[axis] = instance->fieldPlace[axis] - host.origin[axis];
  return Result::Ok;
}

void SpawnableHost::Impl::checkFieldSourceScope(const FieldSourceScope &scope) const noexcept {
  if (scope.known) return;
  static std::atomic<bool> said{false};
  if (said.load(std::memory_order_relaxed)) return;
  const auto placed = std::any_of(templates.begin(), templates.end(), [](const auto &state) { return state->data->ownFields; });
  if (placed && !said.exchange(true))
    std::fputs("LIBERA FX: a placed effect has World Fields of its own, but the engine registers its GPU Field sources without a "
               "scope, so they count for the parent effect. Call libera_spawnable_host_set_field_source_scope once after a "
               "source is registered.\n", stderr);
}
} // namespace liberafx
