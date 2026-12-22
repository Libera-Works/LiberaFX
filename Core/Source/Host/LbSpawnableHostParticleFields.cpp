#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Fields/LbParticleField.h"

#include <algorithm>
#include <new>

// Particle Field (#120, docs/design/field-kinds.md §10.6): grids GPU particle systems gathered on the GPU (shader SDK
// module GpuFieldGather) and the engine read back asynchronously, 2-3 frames late. The next advance hands them to the
// Particle Field rows they belong to; the fixed-point sums of several instances simply add.
namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::setParticleFieldSource(std::uint32_t source, std::uint32_t field, const std::uint32_t *dims,
                                           const std::uint32_t *cells) -> Result {
  auto reservation = Impl::DirectReservation{impl_->executionReservation, impl_->options.cpuTopologyRequireCoordinator};
  if (!reservation.acquired) return Result::Busy;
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
} // namespace liberafx
